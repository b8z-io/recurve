// Both ends of a sweep as PipeWire streams aimed at named nodes.
#include "recorder_run.h"

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

namespace {

struct PipewireRun : SweepRecorder::Run {
    pw_thread_loop *loop = nullptr;
    pw_context *context = nullptr;
    pw_core *core = nullptr;
    pw_stream *playback = nullptr;
    pw_stream *capturing = nullptr;
    spa_hook playbackHook{};
    spa_hook captureHook{};

    ~PipewireRun() override {
        if (loop)
            pw_thread_loop_stop(loop);
        if (playback)
            pw_stream_destroy(playback);
        if (capturing)
            pw_stream_destroy(capturing);
        if (core)
            pw_core_disconnect(core);
        if (context)
            pw_context_destroy(context);
        if (loop)
            pw_thread_loop_destroy(loop);
    }

    QString open() override;

    static void onCapture(void *data);
    static void onPlayback(void *data);
    static void onState(void *data, pw_stream_state old, pw_stream_state state, const char *error);
};

void PipewireRun::onCapture(void *data) {
    auto *run = static_cast<PipewireRun *>(data);
    pw_buffer *buffer = pw_stream_dequeue_buffer(run->capturing);
    if (!buffer)
        return;
    const spa_data &chunk = buffer->buffer->datas[0];
    if (chunk.data) {
        const auto *samples = reinterpret_cast<const float *>(static_cast<const char *>(chunk.data)
                                                              + chunk.chunk->offset);
        run->capture(int(chunk.chunk->size / sizeof(float)), [samples](int i) { return samples[i]; });
    }
    pw_stream_queue_buffer(run->capturing, buffer);
}

void PipewireRun::onPlayback(void *data) {
    auto *run = static_cast<PipewireRun *>(data);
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
        run->play(frames, [out](int i, float left, float right) {
            out[2 * i] = left;
            out[2 * i + 1] = right;
        });
        chunk.chunk->offset = 0;
        chunk.chunk->stride = stride;
        chunk.chunk->size = uint32_t(frames * stride);
    }
    pw_stream_queue_buffer(run->playback, buffer);
}

void PipewireRun::onState(void *data, pw_stream_state old, pw_stream_state state, const char *) {
    auto *run = static_cast<PipewireRun *>(data);
    // Either end going away mid-run ends it; so does never finding its device.
    if (state == PW_STREAM_STATE_ERROR
        || (old == PW_STREAM_STATE_STREAMING && state != PW_STREAM_STATE_STREAMING)) {
        run->silenced.store(true);
        run->streamFailed.store(true);
    }
}

QString PipewireRun::open() {
    pw_init(nullptr, nullptr);
    static const pw_stream_events captureEvents = [] {
        pw_stream_events events{};
        events.version = PW_VERSION_STREAM_EVENTS;
        events.state_changed = onState;
        events.process = onCapture;
        return events;
    }();
    static const pw_stream_events playbackEvents = [] {
        pw_stream_events events{};
        events.version = PW_VERSION_STREAM_EVENTS;
        events.state_changed = onState;
        events.process = onPlayback;
        return events;
    }();

    loop = pw_thread_loop_new("recurve-sweep", nullptr);
    context = loop ? pw_context_new(pw_thread_loop_get_loop(loop), nullptr, 0) : nullptr;
    core = context ? pw_context_connect(context, nullptr, 0) : nullptr;
    if (!core)
        return SweepRecorder::tr("PipeWire is not reachable.");

    const auto connectStream = [&](bool playing) {
        const QByteArray target = (playing ? request.sink : request.source).toUtf8();
        const QByteArray rate = QByteArray::number(request.rate);
        pw_properties *properties = pw_properties_new(
            PW_KEY_MEDIA_TYPE, "Audio",
            PW_KEY_MEDIA_CATEGORY, playing ? "Playback" : "Capture",
            PW_KEY_MEDIA_ROLE, "Production",
            PW_KEY_NODE_NAME, playing ? "recurve.sweep" : "recurve.mic",
            PW_KEY_NODE_DESCRIPTION, playing ? "Recurve sweep" : "Recurve measurement",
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
        if (!playing)
            // A measurement microphone is one capsule; take its first channel
            // as it is rather than a mix.
            pw_properties_set(properties, PW_KEY_STREAM_DONT_REMIX, "true");

        pw_stream *stream = pw_stream_new(core, playing ? "Recurve sweep" : "Recurve measurement",
                                          properties);
        if (!stream)
            return false;
        (playing ? playback : capturing) = stream;
        pw_stream_add_listener(stream, playing ? &playbackHook : &captureHook,
                               playing ? &playbackEvents : &captureEvents, this);

        uint8_t storage[1024];
        spa_pod_builder builder = SPA_POD_BUILDER_INIT(storage, sizeof(storage));
        spa_audio_info_raw info{};
        info.format = SPA_AUDIO_FORMAT_F32;
        info.rate = uint32_t(request.rate);
        info.channels = playing ? 2 : 1;
        info.position[0] = SPA_AUDIO_CHANNEL_FL;
        info.position[1] = SPA_AUDIO_CHANNEL_FR;
        const spa_pod *format = spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info);
        const auto flags = pw_stream_flags(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS
                                           | PW_STREAM_FLAG_RT_PROCESS);
        return pw_stream_connect(stream, playing ? PW_DIRECTION_OUTPUT : PW_DIRECTION_INPUT,
                                 PW_ID_ANY, flags, &format, 1) >= 0;
    };

    if (!connectStream(false) || !connectStream(true) || pw_thread_loop_start(loop) < 0)
        return SweepRecorder::tr("Could not open the output and the microphone.");
    return {};
}

} // namespace

std::unique_ptr<SweepRecorder::Run> SweepRecorder::makeRun() { return std::make_unique<PipewireRun>(); }
