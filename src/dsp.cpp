#include "dsp.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr double kPi = 3.14159265358979323846;

double gainToA(double gainDb) { return std::pow(10.0, gainDb / 40.0); }

Biquad identity() { return Biquad{}; }

} // namespace

Biquad makeBiquad(BandType type, double sampleRate, double freq, double q, double gainDb) {
    if (sampleRate <= 0 || freq <= 0 || freq >= sampleRate / 2.0 || q <= 0)
        return identity();

    const double w0 = 2.0 * kPi * freq / sampleRate;
    const double alpha = std::sin(w0) / (2.0 * q);
    const double k = std::cos(w0);
    const double A = gainToA(gainDb);
    const double k2 = 2.0 * std::sqrt(A) * alpha;

    double b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;

    switch (type) {
    case BandType::Peaking:
        b0 = 1.0 + alpha * A;
        b1 = -2.0 * k;
        b2 = 1.0 - alpha * A;
        a0 = 1.0 + alpha / A;
        a1 = -2.0 * k;
        a2 = 1.0 - alpha / A;
        break;
    case BandType::LowShelf: {
        const double ap1 = A + 1.0, am1 = A - 1.0;
        b0 = A * (ap1 - am1 * k + k2);
        b1 = 2.0 * A * (am1 - ap1 * k);
        b2 = A * (ap1 - am1 * k - k2);
        a0 = ap1 + am1 * k + k2;
        a1 = -2.0 * (am1 + ap1 * k);
        a2 = ap1 + am1 * k - k2;
        break;
    }
    case BandType::HighShelf: {
        const double ap1 = A + 1.0, am1 = A - 1.0;
        b0 = A * (ap1 + am1 * k + k2);
        b1 = -2.0 * A * (am1 + ap1 * k);
        b2 = A * (ap1 + am1 * k - k2);
        a0 = ap1 - am1 * k + k2;
        a1 = 2.0 * (am1 - ap1 * k);
        a2 = ap1 - am1 * k - k2;
        break;
    }
    }

    Biquad biquad;
    biquad.b0 = b0 / a0;
    biquad.b1 = b1 / a0;
    biquad.b2 = b2 / a0;
    biquad.a1 = a1 / a0;
    biquad.a2 = a2 / a0;
    return biquad;
}

double biquadMagnitudeDb(const Biquad &biquad, double sampleRate, double freq) {
    if (sampleRate <= 0 || freq <= 0 || freq >= sampleRate / 2.0)
        return 0.0;

    const double w = 2.0 * kPi * freq / sampleRate;
    const double c1 = std::cos(w), s1 = std::sin(w);
    const double c2 = std::cos(2.0 * w), s2 = std::sin(2.0 * w);

    const double numRe = biquad.b0 + biquad.b1 * c1 + biquad.b2 * c2;
    const double numIm = -(biquad.b1 * s1 + biquad.b2 * s2);
    const double denRe = 1.0 + biquad.a1 * c1 + biquad.a2 * c2;
    const double denIm = -(biquad.a1 * s1 + biquad.a2 * s2);

    const double num = std::hypot(numRe, numIm);
    const double den = std::hypot(denRe, denIm);
    if (den <= 0.0)
        return 0.0;
    return 20.0 * std::log10(std::max(num / den, 1e-9));
}

double bandMagnitudeDb(const Band &band, double sampleRate, double freq) {
    if (band.flat())
        return 0.0;
    return biquadMagnitudeDb(makeBiquad(band.type, sampleRate, band.freq, band.q, band.gain), sampleRate, freq);
}

double responseDb(const QVector<Band> &bands, double preamp, double bypassed, double sampleRate, double freq) {
    double total = bypassed ? 0.0 : preamp;
    if (bypassed)
        return total;
    for (const auto &band : bands)
        total += bandMagnitudeDb(band, sampleRate, freq);
    return total;
}
