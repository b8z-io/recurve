// Both ends of a sweep through WASAPI. The output is opened in exclusive mode,
// which goes straight to the DAC: past Equalizer APO, the mixer and any sound
// effects. That also passes the Windows volume slider unless the DAC has a
// volume of its own, so the slider is applied here; a sweep must never be
// louder than what the listener has set.
#include "recorder_run.h"

#include "com.h"

#include <audioclient.h>
#include <avrt.h>
#include <endpointvolume.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>

#include <cstring>
#include <mutex>
#include <thread>

namespace {

constexpr REFERENCE_TIME kBuffer = 1000000; // 100 ms, in units of 100 ns
constexpr DWORD kNap = 5;                   // ms

struct Format {
    WAVEFORMATEXTENSIBLE wave{};
    int bytes = 0; // per sample
    bool isFloat = false;
};

Format makeFormat(int rate, int channels, int container, int valid, bool isFloat) {
    Format format;
    WAVEFORMATEX &wave = format.wave.Format;
    wave.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    wave.nChannels = WORD(channels);
    wave.nSamplesPerSec = DWORD(rate);
    wave.wBitsPerSample = WORD(container);
    wave.nBlockAlign = WORD(channels * container / 8);
    wave.nAvgBytesPerSec = wave.nSamplesPerSec * wave.nBlockAlign;
    wave.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    format.wave.Samples.wValidBitsPerSample = WORD(valid);
    format.wave.dwChannelMask = channels == 1 ? SPEAKER_FRONT_CENTER : SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    format.wave.SubFormat = isFloat ? KSDATAFORMAT_SUBTYPE_IEEE_FLOAT : KSDATAFORMAT_SUBTYPE_PCM;
    format.bytes = container / 8;
    format.isFloat = isFloat;
    return format;
}

void put(BYTE *at, float value, const Format &format) {
    if (format.isFloat) {
        std::memcpy(at, &value, 4);
        return;
    }
    // Left-justified, so 24 bits in 32 need nothing special.
    const auto whole = int32_t(std::lrint(double(value) * 2147483392.0));
    std::memcpy(at, reinterpret_cast<const BYTE *>(&whole) + 4 - format.bytes, size_t(format.bytes));
}

float take(const BYTE *at, const Format &format) {
    if (format.isFloat) {
        float value;
        std::memcpy(&value, at, 4);
        return value;
    }
    int32_t whole = 0;
    std::memcpy(reinterpret_cast<BYTE *>(&whole) + 4 - format.bytes, at, size_t(format.bytes));
    return float(whole / 2147483648.0);
}

QString explain(HRESULT error, bool output) {
    switch (error) {
    case AUDCLNT_E_DEVICE_IN_USE:
        return SweepRecorder::tr("Another program has the %1 to itself. Close it and try again.")
            .arg(output ? SweepRecorder::tr("output") : SweepRecorder::tr("microphone"));
    case AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED:
        return SweepRecorder::tr("Windows does not let programs use this output directly. In its sound properties, under "
                                 "Advanced, allow exclusive control.");
    case AUDCLNT_E_UNSUPPORTED_FORMAT:
        return output ? SweepRecorder::tr("This output cannot play 48 kHz stereo directly. Bluetooth outputs never can; "
                                          "use the DAC.")
                      : SweepRecorder::tr("This microphone cannot record at 48 kHz.");
    case E_ACCESSDENIED:
        return SweepRecorder::tr("Windows is blocking the microphone. In Settings, Privacy, Microphone, allow desktop apps.");
    default:
        return SweepRecorder::tr("Could not open the %1 (%2).")
            .arg(output ? SweepRecorder::tr("output") : SweepRecorder::tr("microphone"))
            .arg(quint32(error), 8, 16, QLatin1Char('0'));
    }
}

struct WasapiRun : SweepRecorder::Run {
    std::thread thread;
    std::atomic<bool> quit{false};
    mutable std::mutex guard;
    QString reason;

    ComPtr<IAudioClient> output, input;
    ComPtr<IAudioRenderClient> render;
    ComPtr<IAudioCaptureClient> captured;
    Format outputFormat, inputFormat;
    UINT32 outputFrames = 0;
    float volume = 1.0f;

    // For diagnosis: RECURVE_SWEEP_LOG prints how a run went.
    const bool logging = qEnvironmentVariableIsSet("RECURVE_SWEEP_LOG");
    bool sharedInput = qEnvironmentVariableIsSet("RECURVE_SHARED_MIC");
    int dry = 0, breaks = 0;
    double longestNap = 0.0;
    UINT32 fewestWaiting = 0xffffffff;

    ~WasapiRun() override {
        quit.store(true);
        if (thread.joinable())
            thread.join();
    }

    QString problem() const override {
        const std::lock_guard<std::mutex> lock(guard);
        return reason;
    }

    void giveUp(const QString &why) {
        {
            const std::lock_guard<std::mutex> lock(guard);
            reason = why;
        }
        silenced.store(true);
        streamFailed.store(true);
    }

    // Opening a USB device can take a while, so all of it is on the thread.
    QString open() override {
        thread = std::thread([this] {
            const ComScope com(COINIT_MULTITHREADED);
            const QString error = prepare();
            if (!error.isEmpty())
                giveUp(error);
            else
                run();
            render.Reset();
            captured.Reset();
            output.Reset();
            input.Reset();
        });
        return {};
    }

    HRESULT client(IMMDeviceEnumerator *devices, const QString &id, ComPtr<IMMDevice> &device,
                   ComPtr<IAudioClient> &result) {
        const HRESULT found = devices->GetDevice(id.toStdWString().c_str(), &device);
        if (FAILED(found))
            return found;
        return device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                reinterpret_cast<void **>(result.ReleaseAndGetAddressOf()));
    }

    // Exclusive, in the first of these formats the device takes.
    HRESULT direct(IMMDevice *device, ComPtr<IAudioClient> &audio, const QVector<int> &channels, Format *chosen) {
        struct Kind { int container, valid; bool isFloat; };
        for (const int count : channels) {
            for (const Kind kind : {Kind{32, 32, false}, Kind{32, 24, false}, Kind{24, 24, false}, Kind{16, 16, false},
                                    Kind{32, 32, true}}) {
                Format format = makeFormat(request.rate, count, kind.container, kind.valid, kind.isFloat);
                const auto *wave = reinterpret_cast<const WAVEFORMATEX *>(&format.wave);
                const HRESULT fits = audio->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, wave, nullptr);
                if (fits == AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED || fits == AUDCLNT_E_DEVICE_IN_USE || fits == E_ACCESSDENIED)
                    return fits;
                if (fits != S_OK)
                    continue;
                REFERENCE_TIME usual = 0, least = 0;
                audio->GetDevicePeriod(&usual, &least);
                HRESULT opened = audio->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, 0, kBuffer, usual, wave, nullptr);
                if (opened == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
                    // It says what would be aligned; ask for that, afresh.
                    UINT32 frames = 0;
                    audio->GetBufferSize(&frames);
                    const auto aligned = REFERENCE_TIME(1e7 * frames / request.rate + 0.5);
                    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                                reinterpret_cast<void **>(audio.ReleaseAndGetAddressOf()))))
                        return opened;
                    opened = audio->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, 0, aligned, usual, wave, nullptr);
                }
                if (SUCCEEDED(opened)) {
                    *chosen = format;
                    return opened;
                }
                if (opened == AUDCLNT_E_DEVICE_IN_USE || opened == E_ACCESSDENIED)
                    return opened;
                // A client that failed to initialise cannot be asked again.
                if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                            reinterpret_cast<void **>(audio.ReleaseAndGetAddressOf()))))
                    return opened;
            }
        }
        return AUDCLNT_E_UNSUPPORTED_FORMAT;
    }

    QString prepare() {
        ComPtr<IMMDeviceEnumerator> devices;
        ComPtr<IMMDevice> speaker, microphone;
        HRESULT error = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices));
        if (FAILED(error))
            return explain(error, true);

        // The microphone first: nothing is played without it.
        error = client(devices.Get(), request.source, microphone, input);
        if (FAILED(error))
            return explain(error, false);
        error = sharedInput ? AUDCLNT_E_UNSUPPORTED_FORMAT : direct(microphone.Get(), input, {2, 1}, &inputFormat);
        if (FAILED(error) && error != E_ACCESSDENIED && error != AUDCLNT_E_DEVICE_IN_USE) {
            // Not directly, then through Windows, with its voice effects off.
            error = client(devices.Get(), request.source, microphone, input);
            if (FAILED(error))
                return explain(error, false);
            ComPtr<IAudioClient2> raw;
            if (SUCCEEDED(input.As(&raw))) {
                AudioClientProperties properties{};
                properties.cbSize = sizeof(properties);
                properties.eCategory = AudioCategory_Other;
                properties.Options = AUDCLNT_STREAMOPTIONS_RAW;
                raw->SetClientProperties(&properties);
            }
            inputFormat = makeFormat(request.rate, 2, 32, 32, true);
            error = input->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                      AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                      kBuffer * 5, 0, reinterpret_cast<const WAVEFORMATEX *>(&inputFormat.wave), nullptr);
        }
        if (FAILED(error))
            return explain(error, false);
        error = input->GetService(IID_PPV_ARGS(&captured));
        if (FAILED(error))
            return explain(error, false);

        error = client(devices.Get(), request.sink, speaker, output);
        if (FAILED(error))
            return explain(error, true);
        ComPtr<IAudioEndpointVolume> slider;
        DWORD hardware = 0;
        if (SUCCEEDED(speaker->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                                        reinterpret_cast<void **>(slider.GetAddressOf())))) {
            BOOL muted = FALSE;
            if (SUCCEEDED(slider->GetMute(&muted)) && muted)
                return SweepRecorder::tr("The output is muted.");
            slider->QueryHardwareSupport(&hardware);
            float db = 0.0f;
            if (!(hardware & ENDPOINT_HARDWARE_SUPPORT_VOLUME) && SUCCEEDED(slider->GetMasterVolumeLevel(&db)))
                volume = std::min(1.0f, std::pow(10.0f, db / 20.0f));
        }
        error = direct(speaker.Get(), output, {2}, &outputFormat);
        if (FAILED(error))
            return explain(error, true);
        error = output->GetBufferSize(&outputFrames);
        if (SUCCEEDED(error))
            error = output->GetService(IID_PPV_ARGS(&render));
        if (FAILED(error))
            return explain(error, true);
        return {};
    }

    HRESULT fill() {
        UINT32 waiting = 0;
        HRESULT error = output->GetCurrentPadding(&waiting);
        if (FAILED(error))
            return error;
        const int before = playedCount.load();
        if (waiting == 0 && before > 0 && before < soundSize)
            ++dry; // ran dry mid-sweep
        if (before > 0 && before < soundSize)
            fewestWaiting = std::min(fewestWaiting, waiting);
        const UINT32 room = outputFrames - waiting;
        BYTE *data = nullptr;
        if (room == 0)
            return S_OK;
        error = render->GetBuffer(room, &data);
        if (FAILED(error))
            return error;
        play(int(room), [&](int i, float left, float right) {
            BYTE *frame = data + size_t(i) * outputFormat.wave.Format.nBlockAlign;
            put(frame, left * volume, outputFormat);
            put(frame + outputFormat.bytes, right * volume, outputFormat);
        });
        return render->ReleaseBuffer(room, 0);
    }

    HRESULT drain() {
        UINT32 next = 0;
        HRESULT error = captured->GetNextPacketSize(&next);
        while (SUCCEEDED(error) && next > 0) {
            BYTE *data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            error = captured->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
            if (FAILED(error))
                return error;
            // The first packet is always marked as a break.
            if ((flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) && capturedCount.load() > 0)
                ++breaks;
            const bool silent = flags & AUDCLNT_BUFFERFLAGS_SILENT;
            const int stride = inputFormat.wave.Format.nBlockAlign;
            // One capsule: its first channel.
            capture(int(frames), [&](int i) { return silent ? 0.0f : take(data + size_t(i) * size_t(stride), inputFormat); });
            captured->ReleaseBuffer(frames);
            error = captured->GetNextPacketSize(&next);
        }
        return error;
    }

    void run() {
        DWORD task = 0;
        const HANDLE priority = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
        HRESULT error = fill();
        if (SUCCEEDED(error))
            error = input->Start();
        if (SUCCEEDED(error))
            error = output->Start();
        QElapsedTimer round;
        while (SUCCEEDED(error) && !quit.load() && !silenced.load() && capturedCount.load() < recordingSize) {
            round.start();
            Sleep(kNap);
            longestNap = std::max(longestNap, round.nsecsElapsed() / 1e6);
            error = drain();
            if (SUCCEEDED(error))
                error = fill();
            if ((dry > 0 || breaks > 0) && !logging)
                break;
        }
        // Stop, not drain: this is silent at once.
        output->Stop();
        output->Reset();
        input->Stop();
        if (priority)
            AvRevertMmThreadCharacteristics(priority);
        if (FAILED(error))
            giveUp(SweepRecorder::tr("Stopped: the output or the microphone is not available."));
        if (logging) {
            UINT32 inputFrames = 0;
            input->GetBufferSize(&inputFrames);
            qInfo("sweep: out %d bit%s %u frames, in %d bit %d ch%s %u frames; ran dry %d, breaks %d, longest nap %.1f ms, "
                  "least waiting %u",
                  outputFormat.bytes * 8, outputFormat.isFloat ? " float" : "", outputFrames, inputFormat.bytes * 8,
                  inputFormat.wave.Format.nChannels, sharedInput ? " shared" : "", inputFrames, dry, breaks, longestNap,
                  fewestWaiting);
        } else if (SUCCEEDED(error) && (dry > 0 || breaks > 0))
            giveUp(SweepRecorder::tr("The sound broke up during the sweep. Close other programs and try again."));
    }
};

} // namespace

std::unique_ptr<SweepRecorder::Run> SweepRecorder::makeRun() { return std::make_unique<WasapiRun>(); }
