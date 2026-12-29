// What both audio systems share of one run: the buffers, and the only code that
// decides what is played. The audio thread touches nothing but the preallocated
// buffers and the atomics.
#pragma once

#include "recorder.h"

#include <algorithm>
#include <atomic>
#include <cmath>

struct SweepRecorder::Run {
    static constexpr float kClipLevel = 0.999f;
    static constexpr int kClipSamples = 3;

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

    virtual ~Run() = default;
    // Starts both ends. Returns what went wrong, or nothing.
    virtual QString open() = 0;
    // A better reason for streamFailed, when there is one.
    virtual QString problem() const { return {}; }

    // Takes in what the microphone heard; sample(i) is its i-th value.
    template <typename Sample> void capture(int frames, Sample sample) {
        const int at = capturedCount.load(std::memory_order_relaxed);
        const int count = std::min(frames, recordingSize - at);
        float loudest = peak.load(std::memory_order_relaxed);
        for (int i = 0; i < count; ++i) {
            const float value = sample(i);
            const float level = std::abs(value);
            recorded[at + i] = value;
            loudest = std::max(loudest, level);
            clipRun = level >= kClipLevel ? clipRun + 1 : 0;
            if (clipRun >= kClipSamples) {
                // Stop the sound from here, without waiting for the window.
                clipped.store(true);
                silenced.store(true);
            }
        }
        peak.store(loudest, std::memory_order_relaxed);
        if (count > 0)
            capturedCount.store(at + count, std::memory_order_release);
    }

    // Hands the next frames to write(i, left, right).
    template <typename Write> void play(int frames, Write write) {
        const bool turns = request.channel == Channel::Turns;
        bool left = request.channel != Channel::Right;
        bool right = request.channel != Channel::Left;
        const bool begin = capturedCount.load(std::memory_order_acquire) >= lead;
        const bool quiet = silenced.load();
        int at = playedCount.load(std::memory_order_relaxed);
        for (int i = 0; i < frames; ++i) {
            float value = 0.0f;
            if (turns) {
                right = at >= request.rightFrom && at < request.rightTo;
                left = !right;
            }
            if (begin && !quiet && at < soundSize)
                value = std::clamp(sound[at++], -kLoudest, kLoudest);
            write(i, left ? value : 0.0f, right ? value : 0.0f);
        }
        playedCount.store(at, std::memory_order_release);
    }
};
