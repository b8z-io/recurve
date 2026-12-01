// Biquad coefficients and magnitude response, matching the filters PipeWire
// runs (spa/plugins/audioconvert/biquad.c, the RBJ cookbook).
#pragma once

#include "band.h"

#include <QVector>

struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
};

// freq in hertz, q > 0, gainDb in decibels.
Biquad makeBiquad(BandType type, double sampleRate, double freq, double q, double gainDb);

double biquadMagnitudeDb(const Biquad &biquad, double sampleRate, double freq);

// The band alone, without the preamp or any other band.
double bandMagnitudeDb(const Band &band, double sampleRate, double freq);

// Sum of every enabled band plus the preamp, for the drawn curve.
double responseDb(const QVector<Band> &bands, double preamp, double bypassed,
                  double sampleRate, double freq);
