// Listens to what Recurve sends to the speakers: its own output, after the
// filters. Never to anything else, and never to a microphone.
#include "analyser.h"

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

namespace {

struct PipewireTap : Analyser::Tap {
    pw_thread_loop *loop = nullptr;
    pw_context *context = nullptr;
    pw_core *core = nullptr;
    pw_stream *stream = nullptr;
    spa_hook hook{};

    ~PipewireTap() override {
        if (loop)
            pw_thread_loop_stop(loop);
        if (stream)
            pw_stream_destroy(stream);
        if (core)
            pw_core_disconnect(core);
        if (context)
            pw_context_destroy(context);
        if (loop)
            pw_thread_loop_destroy(loop);
    }

    void open() override {
        if (!connectStream())
            failed.store(true);
    }

    bool connectStream();
    static void onProcess(void *data);
    static void onState(void *data, pw_stream_state old, pw_stream_state state, const char *error);
};

void PipewireTap::onProcess(void *data) {
    auto *tap = static_cast<PipewireTap *>(data);
    pw_buffer *buffer = pw_stream_dequeue_buffer(tap->stream);
    if (!buffer)
        return;
    const spa_data &chunk = buffer->buffer->datas[0];
    if (chunk.data) {
        const auto *samples = reinterpret_cast<const float *>(static_cast<const char *>(chunk.data)
                                                              + chunk.chunk->offset);
        const int frames = int(chunk.chunk->size / (2 * sizeof(float)));
        for (int i = 0; i < frames; ++i)
            tap->hear(samples[2 * i], samples[2 * i + 1]);
    }
    pw_stream_queue_buffer(tap->stream, buffer);
}

void PipewireTap::onState(void *data, pw_stream_state old, pw_stream_state state, const char *) {
    if (state == PW_STREAM_STATE_ERROR || (state == PW_STREAM_STATE_UNCONNECTED && old != state))
        static_cast<PipewireTap *>(data)->failed.store(true);
}

bool PipewireTap::connectStream() {
    pw_init(nullptr, nullptr);
    static const pw_stream_events events = [] {
        pw_stream_events e{};
        e.version = PW_VERSION_STREAM_EVENTS;
        e.state_changed = onState;
        e.process = onProcess;
        return e;
    }();
    loop = pw_thread_loop_new("recurve-tap", nullptr);
    context = loop ? pw_context_new(pw_thread_loop_get_loop(loop), nullptr, 0) : nullptr;
    core = context ? pw_context_connect(context, nullptr, 0) : nullptr;
    if (!core)
        return false;
    stream = pw_stream_new(core, "Recurve analyser", pw_properties_new(
        PW_KEY_MEDIA_TYPE, "Audio",
        PW_KEY_MEDIA_CATEGORY, "Monitor",
        PW_KEY_MEDIA_ROLE, "DSP",
        PW_KEY_NODE_NAME, "recurve.analyser",
        PW_KEY_NODE_DESCRIPTION, "Recurve analyser",
        PW_KEY_TARGET_OBJECT, "recurve.out",
        // Without its target it must hear nothing, not the default microphone.
        "node.dont-fallback", "true",
        "node.dont-move", "true",
        "state.restore-props", "false",
        "state.restore-target", "false",
        // Shown as a meter, not as something recording, and it does not keep
        // the sound card awake.
        PW_KEY_STREAM_MONITOR, "true",
        PW_KEY_NODE_PASSIVE, "true",
        nullptr));
    if (!stream)
        return false;
    pw_stream_add_listener(stream, &hook, &events, this);

    uint8_t storage[1024];
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(storage, sizeof(storage));
    spa_audio_info_raw info{};
    info.format = SPA_AUDIO_FORMAT_F32;
    info.rate = 48000;
    info.channels = 2;
    info.position[0] = SPA_AUDIO_CHANNEL_FL;
    info.position[1] = SPA_AUDIO_CHANNEL_FR;
    const spa_pod *format = spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info);
    const auto flags = pw_stream_flags(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS
                                       | PW_STREAM_FLAG_RT_PROCESS);
    return pw_stream_connect(stream, PW_DIRECTION_INPUT, PW_ID_ANY, flags, &format, 1) >= 0
        && pw_thread_loop_start(loop) >= 0;
}

} // namespace

std::unique_ptr<Analyser::Tap> Analyser::makeTap() { return std::make_unique<PipewireTap>(); }
