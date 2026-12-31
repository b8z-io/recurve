// A speaker in a room, worked out rather than recorded: a late woofer, a harsh
// tweeter, a few echoes and two notes that ring.
#pragma once

#include "dsp.h"
#include "sweep.h"
#include "timing.h"

#include <cmath>
#include <random>

struct PretendRoom {
    bool echoes = true;
    int position = 0;
    double lateHz = 90.0; // the speaker's own delay in the bass
    int lateTimes = 1;    // more for a slow subwoofer

    SweepResult measure(double louder = 1.0) const {
        constexpr int rate = 48000;
        QVector<double> x(131072, 0.0);
        std::mt19937 random(7 + position);
        std::uniform_real_distribution<double> vary(0.85, 1.15);
        x[4800] = 0.1 * louder;
        if (echoes) {
            for (const auto &[ms, size] : {std::pair{2.5, 0.35}, {5.3, 0.4}, {8.4, 0.3}, {12.7, -0.25}, {17.0, 0.2}, {23.0, 0.15}})
                x[4800 + int(ms * (position ? vary(random) : 1.0) * rate / 1000)] += 0.1 * louder * size;
        }
        const auto run = [&](const Biquad &b) {
            double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
            for (double &value : x) {
                const double y = b.b0 * value + b.b1 * x1 + b.b2 * x2 - b.a1 * y1 - b.a2 * y2;
                x2 = x1;
                x1 = value;
                y2 = y1;
                y1 = y;
                value = y;
            }
        };
        QVector<double> late(lateTimes, lateHz);
        late << 2200.0;
        for (const double freq : std::as_const(late)) { // all-pass: only time
            const double w = 2 * M_PI * freq / rate, a = std::sin(w) / 1.4, k = std::cos(w);
            run({(1 - a) / (1 + a), -2 * k / (1 + a), 1.0, -2 * k / (1 + a), (1 - a) / (1 + a)});
        }
        run(makeBiquad(BandType::Peaking, rate, 3200, 1.6, 5)); // harsh
        if (echoes) {
            run(makeBiquad(BandType::Peaking, rate, 67, 7, 11));
            run(makeBiquad(BandType::Peaking, rate, 142, 6, 6));
        }
        // The bottom end of the speaker.
        run(makeBiquad(BandType::LowShelf, rate, 28, kShelfQ, -18));
        SweepResult sweep;
        sweep.ok = true;
        sweep.impulse.resize(x.size());
        for (int i = 0; i < x.size(); ++i)
            sweep.impulse[i] = float(x[i]);
        sweep.peakIndex = 4800;
        sweep.noiseOffset = 52800;
        return sweep;
    }
};
