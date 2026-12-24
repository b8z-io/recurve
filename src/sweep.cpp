#include "sweep.h"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

namespace {

using Complex = std::complex<double>;

constexpr double kFadeIn = 0.05;
constexpr double kFadeOut = 0.01;
constexpr int kImpulseLength = 131072;
constexpr int kBeforePeak = 4800;
// Below this the sweep is not usefully above the room's own noise.
constexpr double kMinSnrDb = 10.0;

double toDb(double value) { return 20.0 * std::log10(std::max(value, 1e-10)); }

double rms(const float *begin, const float *end) {
    double sum = 0.0;
    for (const float *p = begin; p != end; ++p)
        sum += double(*p) * *p;
    return begin == end ? 0.0 : std::sqrt(sum / double(end - begin));
}

// In-place radix-2 transform; size must be a power of two.
void fft(std::vector<Complex> &x, bool inverse) {
    const size_t n = x.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(x[i], x[j]);
    }
    std::vector<Complex> twiddle(n / 2);
    for (size_t i = 0; i < n / 2; ++i)
        twiddle[i] = std::polar(1.0, (inverse ? 2.0 : -2.0) * M_PI * double(i) / double(n));
    for (size_t length = 2; length <= n; length <<= 1) {
        const size_t step = n / length;
        for (size_t start = 0; start < n; start += length) {
            for (size_t k = 0; k < length / 2; ++k) {
                const Complex even = x[start + k];
                const Complex odd = x[start + k + length / 2] * twiddle[k * step];
                x[start + k] = even + odd;
                x[start + k + length / 2] = even - odd;
            }
        }
    }
    if (inverse) {
        for (Complex &value : x)
            value /= double(n);
    }
}

} // namespace

QVector<float> makeSweep(const SweepSpec &spec) {
    const int count = int(spec.seconds * spec.rate);
    const double ratio = std::log(spec.endHz / spec.startHz);
    const double amplitude = std::pow(10.0, spec.levelDb / 20.0);
    const int fadeIn = int(kFadeIn * spec.rate);
    const int fadeOut = int(kFadeOut * spec.rate);

    QVector<float> sweep(count);
    for (int i = 0; i < count; ++i) {
        const double t = double(i) / spec.rate;
        const double phase = 2.0 * M_PI * spec.startHz * spec.seconds / ratio
                             * (std::exp(t * ratio / spec.seconds) - 1.0);
        double gain = amplitude;
        if (i < fadeIn)
            gain *= 0.5 - 0.5 * std::cos(M_PI * i / fadeIn);
        if (count - 1 - i < fadeOut)
            gain *= 0.5 - 0.5 * std::cos(M_PI * (count - 1 - i) / fadeOut);
        sweep[i] = float(gain * std::sin(phase));
    }
    return sweep;
}

SweepResult analyseSweep(const QVector<float> &recording, int lead, const SweepSpec &spec) {
    const auto tr = [](const char *text) { return QCoreApplication::translate("Sweep", text); };
    SweepResult result;
    const QVector<float> sweep = makeSweep(spec);
    if (lead < 0 || recording.size() < lead + sweep.size()) {
        result.error = tr("The recording is shorter than the sweep.");
        return result;
    }

    const float *data = recording.constData();
    for (float value : recording)
        result.peakDb = std::max(result.peakDb, toDb(std::abs(value)));
    result.noiseDb = toDb(rms(data, data + lead));
    result.signalDb = toDb(rms(data + lead, data + lead + sweep.size()));
    if (result.peakDb < -100.0) {
        result.error = tr("The microphone recorded silence. Is it muted or unplugged?");
        return result;
    }
    if (result.snrDb() < kMinSnrDb) {
        result.error = tr("The sweep is barely louder than the room. Turn it up, or quieten the room.");
        return result;
    }

    size_t size = 1;
    while (size < size_t(recording.size() + sweep.size()))
        size <<= 1;
    std::vector<Complex> played(size), recorded(size);
    for (int i = 0; i < sweep.size(); ++i)
        played[size_t(i)] = sweep[i];
    for (int i = lead; i < recording.size(); ++i)
        recorded[size_t(i - lead)] = recording[i];
    fft(played, false);
    fft(recorded, false);

    // Divide the recording by the sweep. Outside the sweep's range there is
    // nothing to divide by, and the floor keeps that from blowing up noise.
    double strongest = 0.0;
    for (const Complex &value : played)
        strongest = std::max(strongest, std::norm(value));
    const double floor = strongest * 1e-7;
    for (size_t i = 0; i < size; ++i)
        recorded[i] *= std::conj(played[i]) / (std::norm(played[i]) + floor);
    fft(recorded, true);

    // Harmonic distortion lands before the direct sound and wraps to the far
    // end, so the biggest peak in the first half is the direct sound.
    size_t peak = 0;
    for (size_t i = 0; i < size / 2; ++i) {
        if (std::abs(recorded[i].real()) > std::abs(recorded[peak].real()))
            peak = i;
    }
    result.impulse.resize(kImpulseLength);
    for (int i = 0; i < kImpulseLength; ++i)
        result.impulse[i] = float(recorded[(peak + size - kBeforePeak + size_t(i)) % size].real());
    result.peakIndex = kBeforePeak;
    result.ok = true;
    return result;
}

double impulseMagnitudeDb(const QVector<float> &impulse, int rate, double freq) {
    Complex sum = 0.0;
    for (int n = 0; n < impulse.size(); ++n)
        sum += double(impulse[n]) * std::polar(1.0, -2.0 * M_PI * freq * n / rate);
    return toDb(std::abs(sum));
}
