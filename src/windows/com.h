// Small helpers for Windows' COM interfaces.
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <wrl/client.h>

template <typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;

// COM for the current thread, for as long as this lives. Qt has already
// started it on the main thread; that is fine.
struct ComScope {
    explicit ComScope(DWORD model = COINIT_APARTMENTTHREADED) : result(CoInitializeEx(nullptr, model)) {}
    ~ComScope() {
        if (SUCCEEDED(result))
            CoUninitialize();
    }
    ComScope(const ComScope &) = delete;
    ComScope &operator=(const ComScope &) = delete;
    HRESULT result;
};
