#include "recorder.h"

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace {

constexpr int kCheckInterval = 40;
constexpr int kConnectTimeout = 4000;
// How long past its own length a run may take before it counts as stuck.
constexpr int kStallTimeout = 4000;
constexpr float kClipLevel = 0.999f;
constexpr int kClipSamples = 3;

} // namespace

// Shared with PipeWire's audio thread, which only touches the preallocated
// buffers and the atomics.
struct SweepRecorder::Run {
    pw_thread_loop *loop = nullptr;
    pw_context *context = nullptr;
    pw_core *core = nullptr;
    pw_stream *playback = nullptr;
    pw_stream *capture = nullptr;
    spa_hook playbackHook{};
    spa_hook captureHook{};

    Request request;
    int lead = 0;
    QVector<float> recording;
    float *recorded = nullptr;
    const float *sound = nullptr;
    int soundSize = 0;
    int recordingSize = 0;

    std::atomic<int> capturedCount{0};
    std::atomic<int> playedCount{0};
    std::atomic<float> peak{0.0f};
    std::atomic<bool> clipped{false};
    std::atomic<bool> streamFailed{false};
    std::atomic<bool> silenced{false};
    int clipRun = 0;
    QElapsedTimer clock;

    ~Run() {
        if (loop)
            pw_thread_loop_stop(loop);
        if (playback)
            pw_stream_destroy(playback);
        if (capture)
            pw_stream_destroy(capture);
        if (core)
            pw_core_disconnect(core);
        if (context)
            pw_context_destroy(context);
        if (loop)
            pw_thread_loop_destroy(loop);
    }

    static void onCapture(void *data);
    static void onPlayback(void *data);
    static void onState(void *data, pw_stream_state old, pw_stream_state state, const char *error);
};

void SweepRecorder::Run::onCapture(void *data) {
    auto *run = static_cast<Run *>(data);
    pw_buffer *buffer = pw_stream_dequeue_buffer(run->capture);
    if (!buffer)
        return;
    const spa_data &chunk = buffer->buffer->datas[0];
    if (chunk.data) {
        const auto *samples = reinterpret_cast<const float *>(static_cast<const char *>(chunk.data)
                                                              + chunk.chunk->offset);
        int at = run->capturedCount.load(std::memory_order_relaxed);
        const int count = std::min(int(chunk.chunk->size / sizeof(float)), run->recordingSize - at);
        float peak = run->peak.load(std::memory_order_relaxed);
        for (int i = 0; i < count; ++i) {
            const float value = samples[i];
            const float level = std::abs(value);
            run->recorded[at + i] = value;
            peak = std::max(peak, level);
            run->clipRun = level >= kClipLevel ? run->clipRun + 1 : 0;
            if (run->clipRun >= kClipSamples) {
                // Stop the sound from here, without waiting for the window.
                run->clipped.store(true);
                run->silenced.store(true);
            }
        }
        run->peak.store(peak, std::memory_order_relaxed);
        if (count > 0)
            run->capturedCount.store(at + count, std::memory_order_release);
    }
    pw_stream_queue_buffer(run->capture, buffer);
}

void SweepRecorder::Run::onPlayback(void *data) {
    auto *run = static_cast<Run *>(data);
    pw_buffer *buffer = pw_stream_dequeue_buffer(run->playback);
    if (!buffer)
        return;
    spa_data &chunk = buffer->buffer->datas[0];
    if (chunk.data) {
        constexpr int stride = 2 * sizeof(float);
        int frames = int(chunk.maxsize / stride);
        if (buffer->requested)
            frames = std::min(frames, int(buffer->requested));
        auto *out = static_cast<float *>(chunk.data);
        const bool left = run->request.channel != Channel::Right;
        const bool right = run->request.channel != Channel::Left;
        const bool begin = run->capturedCount.load(std::memory_order_acquire) >= run->lead;
        const bool silenced = run->silenced.load();
        int at = run->playedCount.load(std::memory_order_relaxed);
        for (int i = 0; i < frames; ++i) {
            float value = 0.0f;
            if (begin && !silenced && at < run->soundSize)
                value = std::clamp(run->sound[at++], -kLoudest, kLoudest);
            out[2 * i] = left ? value : 0.0f;
            out[2 * i + 1] = right ? value : 0.0f;
        }
        run->playedCount.store(at, std::memory_order_release);
        chunk.chunk->offset = 0;
        chunk.chunk->stride = stride;
        chunk.chunk->size = uint32_t(frames * stride);
    }
    pw_stream_queue_buffer(run->playback, buffer);
}

void SweepRecorder::Run::onState(void *data, pw_stream_state old, pw_stream_state state, const char *) {
    auto *run = static_cast<Run *>(data);
    // Either end going away mid-run ends it; so does never finding its device.
    if (state == PW_STREAM_STATE_ERROR
        || (old == PW_STREAM_STATE_STREAMING && state != PW_STREAM_STATE_STREAMING)) {
        run->silenced.store(true);
        run->streamFailed.store(true);
    }
}

SweepRecorder::SweepRecorder(QObject *parent) : QObject(parent) {
    m_check.setInterval(kCheckInterval);
    connect(&m_check, &QTimer::timeout, this, &SweepRecorder::check);
}

SweepRecorder::~SweepRecorder() = default;

bool SweepRecorder::start(const Request &request) {
    if (m_run)
        return false;
    if (request.sink.isEmpty() || request.source.isEmpty() || request.sound.isEmpty()) {
        emit failed(tr("Choose an output and a microphone first."));
        return false;
    }

    pw_init(nullptr, nullptr);
    m_run = std::make_unique<Run>();
    Run *run = m_run.get();
    run->request = request;
    run->lead = int(kLeadSeconds * request.rate);
    run->recording.fill(0.0f, run->lead + request.sound.size() + int(kTailSeconds * request.rate));
    run->recorded = run->recording.data();
    run->recordingSize = run->recording.size();
    run->sound = run->request.sound.constData();
    run->soundSize = run->request.sound.size();

    static const pw_stream_events captureEvents = [] {
        pw_stream_events events{};
        events.version = PW_VERSION_STREAM_EVENTS;
        events.state_changed = Run::onState;
        events.process = Run::onCapture;
        return events;
    }();
    static const pw_stream_events playbackEvents = [] {
        pw_stream_events events{};
        events.version = PW_VERSION_STREAM_EVENTS;
        events.state_changed = Run::onState;
        events.process = Run::onPlayback;
        return events;
    }();

    run->loop = pw_thread_loop_new("recurve-sweep", nullptr);
    run->context = run->loop ? pw_context_new(pw_thread_loop_get_loop(run->loop), nullptr, 0) : nullptr;
    run->core = run->context ? pw_context_connect(run->context, nullptr, 0) : nullptr;
    if (!run->core) {
        fail(tr("PipeWire is not reachable."));
        return false;
    }

    const auto connectStream = [&](bool playback) {
        const QByteArray target = (playback ? request.sink : request.source).toUtf8();
        const QByteArray rate = QByteArray::number(request.rate);
        pw_properties *properties = pw_properties_new(
            PW_KEY_MEDIA_TYPE, "Audio",
            PW_KEY_MEDIA_CATEGORY, playback ? "Playback" : "Capture",
            PW_KEY_MEDIA_ROLE, "Production",
            PW_KEY_NODE_NAME, playback ? "recurve.sweep" : "recurve.mic",
            PW_KEY_NODE_DESCRIPTION, playback ? "Recurve sweep" : "Recurve measurement",
            PW_KEY_TARGET_OBJECT, target.constData(),
            // Never let a sweep land on another output because the chosen one
            // is missing, and never carry over a volume from an earlier run.
            "node.dont-fallback", "true",
            "node.dont-move", "true",
            PW_KEY_NODE_DONT_RECONNECT, "true",
            "state.restore-props", "false",
            "state.restore-target", "false",
            // One driver for both ends, so the DAC's and the microphone's
            // clocks cannot drift apart during the sweep.
            PW_KEY_NODE_GROUP, "recurve.measure",
            PW_KEY_NODE_FORCE_RATE, rate.constData(),
            nullptr);
        if (!playback)
            // A measurement microphone is one capsule; take its first channel
            // as it is rather than a mix.
            pw_properties_set(properties, PW_KEY_STREAM_DONT_REMIX, "true");

        pw_stream *stream = pw_stream_new(run->core, playback ? "Recurve sweep" : "Recurve measurement",
                                          properties);
        if (!stream)
            return false;
        (playback ? run->playback : run->capture) = stream;
        pw_stream_add_listener(stream, playback ? &run->playbackHook : &run->captureHook,
                               playback ? &playbackEvents : &captureEvents, run);

        uint8_t storage[1024];
        spa_pod_builder builder = SPA_POD_BUILDER_INIT(storage, sizeof(storage));
        spa_audio_info_raw info{};
        info.format = SPA_AUDIO_FORMAT_F32;
        info.rate = uint32_t(request.rate);
        info.channels = playback ? 2 : 1;
        info.position[0] = SPA_AUDIO_CHANNEL_FL;
        info.position[1] = SPA_AUDIO_CHANNEL_FR;
        const spa_pod *format = spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info);
        const auto flags = pw_stream_flags(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS
                                           | PW_STREAM_FLAG_RT_PROCESS);
        return pw_stream_connect(stream, playback ? PW_DIRECTION_OUTPUT : PW_DIRECTION_INPUT,
                                 PW_ID_ANY, flags, &format, 1) >= 0;
    };

    if (!connectStream(false) || !connectStream(true) || pw_thread_loop_start(run->loop) < 0) {
        fail(tr("Could not open the output and the microphone."));
        return false;
    }
    run->clock.start();
    m_check.start();
    return true;
}

void SweepRecorder::cancel() {
    m_check.stop();
    m_run.reset();
}

void SweepRecorder::fail(const QString &message) {
    cancel();
    emit failed(message);
}

void SweepRecorder::check() {
    Run *run = m_run.get();
    if (!run)
        return;
    if (run->clipped.load()) {
        fail(tr("Stopped: the microphone is overloading. Turn the volume down."));
        return;
    }
    if (run->streamFailed.load()) {
        fail(tr("Stopped: the output or the microphone is not available."));
        return;
    }

    const int captured = run->capturedCount.load(std::memory_order_acquire);
    const qint64 elapsed = run->clock.elapsed();
    if (captured == 0 && elapsed > kConnectTimeout) {
        fail(tr("The output or the microphone did not start. Is it connected?"));
        return;
    }
    if (elapsed > kConnectTimeout + kStallTimeout + qint64(run->recordingSize) * 1000 / run->request.rate) {
        fail(tr("The measurement stalled."));
        return;
    }

    const float peak = run->peak.exchange(0.0f);
    emit progressed(double(captured) / run->recordingSize, 20.0 * std::log10(std::max(peak, 1e-10f)));
    // A slot may have cancelled the run.
    if (m_run.get() != run || captured < run->recordingSize)
        return;

    if (run->playedCount.load(std::memory_order_acquire) < run->soundSize) {
        fail(tr("The output did not start in time."));
        return;
    }
    const QVector<float> recording = run->recording;
    const int lead = run->lead;
    cancel();
    emit finished(recording, lead);
}
