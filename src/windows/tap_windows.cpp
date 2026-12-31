// Listens to what Windows plays on the default output, through WASAPI's
// loopback. That never opens a microphone.
#include "analyser.h"

#include "com.h"

#include <audioclient.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>

#include <string>
#include <thread>

namespace {

struct WasapiTap : Analyser::Tap {
    std::thread thread;
    std::atomic<bool> quit{false};

    ~WasapiTap() override {
        quit.store(true);
        if (thread.joinable())
            thread.join();
    }

    void open() override {
        thread = std::thread([this] {
            const ComScope com(COINIT_MULTITHREADED);
            listen();
            if (!quit.load())
                failed.store(true);
        });
    }

    static std::wstring current(IMMDeviceEnumerator *devices, ComPtr<IMMDevice> *device) {
        LPWSTR id = nullptr;
        if (FAILED(devices->GetDefaultAudioEndpoint(eRender, eConsole, device->ReleaseAndGetAddressOf()))
            || FAILED((*device)->GetId(&id)))
            return {};
        const std::wstring text(id);
        CoTaskMemFree(id);
        return text;
    }

    // Until told to stop, or until the output is gone or another is chosen.
    void listen() {
        ComPtr<IMMDeviceEnumerator> devices;
        ComPtr<IMMDevice> device;
        ComPtr<IAudioClient> audio;
        ComPtr<IAudioCaptureClient> captured;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))))
            return;
        const std::wstring id = current(devices.Get(), &device);
        if (id.empty()
            || FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                       reinterpret_cast<void **>(audio.GetAddressOf()))))
            return;
        WAVEFORMATEX *mix = nullptr;
        if (FAILED(audio->GetMixFormat(&mix)))
            return;
        const int channels = mix->nChannels;
        rate.store(int(mix->nSamplesPerSec));
        // Windows mixes in float; anything else is not worth guessing at.
        const bool usable = mix->wBitsPerSample == 32
            && (mix->wFormatTag == WAVE_FORMAT_IEEE_FLOAT
                || (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE
                    && IsEqualGUID(reinterpret_cast<const WAVEFORMATEXTENSIBLE *>(mix)->SubFormat,
                                   KSDATAFORMAT_SUBTYPE_IEEE_FLOAT)));
        const HRESULT opened = usable ? audio->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK,
                                                          2000000, 0, mix, nullptr) // 200 ms
                                      : E_FAIL;
        CoTaskMemFree(mix);
        if (FAILED(opened) || FAILED(audio->GetService(IID_PPV_ARGS(&captured))) || FAILED(audio->Start()))
            return;
        for (int turn = 1; !quit.load(); ++turn) {
            Sleep(10);
            UINT32 next = 0;
            HRESULT error = captured->GetNextPacketSize(&next);
            while (SUCCEEDED(error) && next > 0) {
                BYTE *data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                error = captured->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
                if (FAILED(error))
                    break;
                const bool silent = flags & AUDCLNT_BUFFERFLAGS_SILENT;
                const auto *samples = reinterpret_cast<const float *>(data);
                for (UINT32 i = 0; i < frames; ++i) {
                    const float *frame = samples + size_t(i) * size_t(channels);
                    hear(silent ? 0.0f : frame[0], silent ? 0.0f : frame[channels > 1 ? 1 : 0]);
                }
                captured->ReleaseBuffer(frames);
                error = captured->GetNextPacketSize(&next);
            }
            if (FAILED(error))
                break;
            ComPtr<IMMDevice> other;
            if (turn % 200 == 0 && current(devices.Get(), &other) != id)
                break;
        }
        audio->Stop();
    }
};

} // namespace

std::unique_ptr<Analyser::Tap> Analyser::makeTap() { return std::make_unique<WasapiTap>(); }
