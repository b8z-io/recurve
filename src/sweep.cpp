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
// The direct sound arrives within this; later "peaks" are noise.
constexpr double kLatestArrival = 0.5;
constexpr double kNoiseOffsetSeconds = 1.1;
// Below this the sweep is not usefully above the room's own noise.
constexpr double kMinClearDb = 10.0;

double toDb(double value) { return 20.0 * std::log10(std::max(value, 1e-10)); }

double rms(const float *begin, const float *end) {
    double sum = 0.0;
    for (const float *p = begin; p != end; ++p)
        sum += double(*p) * *p;
    return begin == end ? 0.0 : std::sqrt(sum / double(end - begin));
}

// A computer that is too busy, or a bad cable, can lose a stretch of sound or
// slip in a silence. The notes before it then arrive out of step with those
// after. Compares when each octave arrives. A room makes low notes ring and so
// peak late, and where the direct sound cancels, an echo is the loudest. So this
// is a reason to ask, not to refuse. Empty when all is in step.
QString outOfStep(const SweepResult &result, int rate) {
    struct Octave { double centre, earlyMs, lateMs; };
    constexpr Octave octaves[] = {{63, 8, 60},  {125, 5, 25}, {250, 4, 10}, {500, 4, 8},
                                  {1000, 4, 6}, {2000, 4, 4}, {4000, 4, 4}, {8000, 4, 4}, {14000, 4, 4}};
    // Less clear than this, and the loudest moment may be noise.
    constexpr double clearEnough = 15.0;

    // From well before the direct sound: that is where the other notes land
    // when the loudest came after the gap.
    const QVector<double> heard = impulsePower(result, rate, -kBeforePeak / 2);
    const QVector<double> noise = impulsePower(result, rate, result.noiseOffset);
    const size_t size = size_t(result.impulse.size());
    std::vector<Complex> spectrum(size);
    for (size_t i = 0; i < size; ++i)
        spectrum[i] = result.impulse[qsizetype(i)];
    transform(spectrum, false);

    std::vector<std::pair<double, Octave>> arrivals; // ms, low notes first
    for (const Octave &octave : octaves) {
        double signalSum = 0.0, noiseSum = 0.0;
        const int to = std::min(int(octave.centre * M_SQRT2 * kPowerSize / rate), int(heard.size()) - 1);
        for (int i = int(octave.centre * M_SQRT1_2 * kPowerSize / rate); i <= to; ++i) {
            signalSum += heard[i];
            noiseSum += noise[i];
        }
        if (0.5 * (toDb(signalSum) - toDb(noiseSum)) < clearEnough)
            continue;

        // Positive frequencies only, which gives the envelope.
        std::vector<Complex> band(size);
        for (size_t i = 1; i < size / 2; ++i) {
            const double distance = std::log2(double(i) * rate / double(size) / octave.centre) / 0.6;
            if (std::abs(distance) < 1.0)
                band[i] = spectrum[i] * (0.5 + 0.5 * std::cos(M_PI * distance));
        }
        transform(band, true);
        const auto loudest = std::max_element(band.begin(), band.end(), [](const Complex &a, const Complex &b) {
            return std::norm(a) < std::norm(b);
        });
        arrivals.push_back({1000.0 * double(loudest - band.begin()) / rate, octave});
    }
    double worst = 0.0, late = 0.0, centre = 0.0;
    for (size_t low = 0; low < arrivals.size(); ++low) {
        for (size_t high = low + 1; high < arrivals.size(); ++high) {
            // Only the high ones arrive sharply enough to compare with.
            if (arrivals[high].second.centre < 2000)
                continue;
            const Octave &octave = arrivals[low].second;
            const double behind = arrivals[low].first - arrivals[high].first;
            const double excess = std::max(behind - octave.lateMs, -behind - octave.earlyMs);
            if (excess > worst) {
                worst = excess;
                late = behind;
                centre = octave.centre;
            }
        }
    }
    if (worst <= 0.0)
        return {};
    return (late > 0 ? QCoreApplication::translate("Sweep", "notes near %1 Hz came %2 ms late.")
                     : QCoreApplication::translate("Sweep", "notes near %1 Hz came %2 ms early."))
        .arg(qRound(centre))
        .arg(qRound(std::abs(late)));
}

} // namespace

double slippedMs(const QVector<float> &impulse, int rate) {
    constexpr double kMost = 0.7; // drivers a hand's breadth apart in depth, and to spare
    constexpr size_t kSize = 16384;
    qsizetype loudest = 0;
    for (qsizetype i = 0; i < impulse.size(); ++i)
        loudest = std::abs(impulse[i]) > std::abs(impulse[loudest]) ? i : loudest;
    if (impulse.isEmpty() || impulse[loudest] == 0.0f)
        return 0.0;
    const qsizetype from = std::max<qsizetype>(0, loudest - rate / 50);
    std::vector<Complex> spectrum(kSize);
    for (size_t i = 0; i < size_t(rate / 12) && from + qsizetype(i) < impulse.size(); ++i)
        spectrum[i] = impulse[from + qsizetype(i)];
    transform(spectrum, false);

    // The loudness of a half-octave over time, evened a little.
    const int span = rate / 12;
    const auto envelope = [&](double centre) {
        std::vector<Complex> band(kSize);
        for (size_t i = 1; i < kSize / 2; ++i) {
            const double distance = std::log2(double(i) * rate / double(kSize) / centre) / 0.5;
            if (std::abs(distance) < 1.0)
                band[i] = spectrum[i] * (0.5 + 0.5 * std::cos(M_PI * distance));
        }
        transform(band, true);
        std::vector<double> loud;
        for (int i = 0; i < span; ++i)
            loud.push_back(std::abs(band[size_t(i)]));
        return loud;
    };
    // Every note hears the same echoes in the same order. How far one band has
    // to be moved to lie on another is therefore the clock's doing.
    const int most = rate / 125;
    const auto behind = [&](const std::vector<double> &low, const std::vector<double> &high) {
        double best = -1.0;
        int at = 0;
        for (int lag = -most; lag <= most; lag += 2) {
            double sum = 0.0;
            for (int i = most; i < span - most; ++i)
                sum += high[size_t(i)] * low[size_t(i + lag)];
            if (sum > best) {
                best = sum;
                at = lag;
            }
        }
        return 1000.0 * at / rate;
    };
    std::vector<double> late;
    const std::vector<double> treble[] = {envelope(8000.0), envelope(11314.0)};
    for (const double centre : {1414.0, 2000.0, 2828.0}) {
        const std::vector<double> low = envelope(centre);
        for (const std::vector<double> &high : treble)
            late.push_back(behind(low, high));
    }
    std::sort(late.begin(), late.end());
    const double typical = 0.5 * (late[2] + late[3]);
    return std::abs(typical) > kMost ? typical : 0.0;
}

// In-place radix-2 transform; size must be a power of two.
void transform(std::vector<std::complex<double>> &x, bool inverse) {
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

    size_t size = 1;
    while (size < size_t(recording.size() + sweep.size()))
        size <<= 1;
    std::vector<Complex> played(size), recorded(size);
    for (int i = 0; i < sweep.size(); ++i)
        played[size_t(i)] = sweep[i];
    for (int i = lead; i < recording.size(); ++i)
        recorded[size_t(i - lead)] = recording[i];
    transform(played, false);
    transform(recorded, false);

    // Divide the recording by the sweep. Outside the sweep's range there is
    // nothing to divide by, and the floor keeps that from blowing up noise.
    double strongest = 0.0;
    for (const Complex &value : played)
        strongest = std::max(strongest, std::norm(value));
    const double floor = strongest * 1e-7;
    for (size_t i = 0; i < size; ++i)
        recorded[i] *= std::conj(played[i]) / (std::norm(played[i]) + floor);
    transform(recorded, true);

    // Harmonic distortion lands before the direct sound and wraps to the far
    // end, out of the way of this search.
    size_t peak = 0;
    for (size_t i = 0; i < std::min(size / 2, size_t(kLatestArrival * spec.rate)); ++i) {
        if (std::abs(recorded[i].real()) > std::abs(recorded[peak].real()))
            peak = i;
    }
    result.impulse.resize(kImpulseLength);
    for (int i = 0; i < kImpulseLength; ++i)
        result.impulse[i] = float(recorded[(peak + size - kBeforePeak + size_t(i)) % size].real());
    result.peakIndex = kBeforePeak;
    const int tail = recording.size() - lead - sweep.size() - int(peak);
    result.noiseOffset = std::clamp(tail - int(kWindowSeconds * spec.rate), 0,
                                    int(kNoiseOffsetSeconds * spec.rate));

    const QVector<double> heard = impulsePower(result, spec.rate);
    const QVector<double> noise = impulsePower(result, spec.rate, result.noiseOffset);
    std::vector<double> clear;
    for (double freq = 100.0; freq <= 10000.0; freq *= std::pow(2.0, 1.0 / 3.0)) {
        const int from = int(freq * std::pow(2.0, -1.0 / 6.0) * kPowerSize / spec.rate);
        const int to = int(freq * std::pow(2.0, 1.0 / 6.0) * kPowerSize / spec.rate);
        double signalSum = 0.0, noiseSum = 0.0;
        for (int i = from; i <= to; ++i) {
            signalSum += heard[i];
            noiseSum += noise[i];
        }
        clear.push_back(0.5 * (toDb(signalSum) - toDb(noiseSum)));
    }
    std::nth_element(clear.begin(), clear.begin() + clear.size() / 2, clear.end());
    result.clearDb = clear[clear.size() / 2];
    if (result.clearDb < kMinClearDb) {
        result.impulse.clear();
        result.error = tr("The sweep is barely louder than the room. Turn it up, or quieten the room.");
        return result;
    }
    result.doubt = outOfStep(result, spec.rate);
    if (const double slip = slippedMs(result.impulse, spec.rate); slip != 0.0) {
        result.slipped = true;
        result.doubt = tr("the recording slipped: treble and midrange came %1 ms apart.").arg(std::abs(slip), 0, 'f', 1);
    }
    result.ok = true;
    return result;
}

QVector<double> impulsePower(const SweepResult &result, int rate, int offset) {
    const int before = rate / 200; // the 5 ms that lead up to the direct sound
    const int length = int(kWindowSeconds * rate);
    const int fade = length / 4;
    const int start = result.peakIndex - before + offset;
    std::vector<Complex> x(kPowerSize);
    for (int i = 0; i < length && start + i < result.impulse.size(); ++i) {
        const int left = length - i;
        const double gain = left < fade ? 0.5 - 0.5 * std::cos(M_PI * left / fade) : 1.0;
        x[size_t(i)] = gain * result.impulse[start + i];
    }
    transform(x, false);
    QVector<double> power(kPowerSize / 2);
    for (int i = 0; i < power.size(); ++i)
        power[i] = std::norm(x[size_t(i)]);
    return power;
}

double impulseMagnitudeDb(const QVector<float> &impulse, int rate, double freq) {
    Complex sum = 0.0;
    for (int n = 0; n < impulse.size(); ++n)
        sum += double(impulse[n]) * std::polar(1.0, -2.0 * M_PI * freq * n / rate);
    return toDb(std::abs(sum));
}

namespace {

// Power from `from` to the end, faded in and out so that the edges add nothing.
std::vector<double> powerFrom(const QVector<float> &impulse, int from, int fadeIn) {
    std::vector<Complex> x(kPowerSize);
    from = std::clamp(from, 0, int(impulse.size()));
    const int length = std::min(int(impulse.size()) - from, kPowerSize);
    const int fadeOut = std::max(length / 4, 1);
    for (int i = 0; i < length; ++i) {
        double window = 1.0;
        if (i < fadeIn)
            window = 0.5 - 0.5 * std::cos(M_PI * i / fadeIn);
        if (length - 1 - i < fadeOut)
            window *= 0.5 - 0.5 * std::cos(M_PI * (length - 1 - i) / fadeOut);
        x[size_t(i)] = window * impulse[from + i];
    }
    transform(x, false);
    std::vector<double> power(kPowerSize / 2 + 1);
    for (size_t i = 0; i < power.size(); ++i)
        power[i] = std::norm(x[i]);
    return power;
}

} // namespace

FineSpectrum fineSpectrum(const QVector<float> &impulse, int peakIndex, int rate) {
    const std::vector<double> power = powerFrom(impulse, peakIndex - rate / 200, rate / 1000);
    const auto db = [&](double at) {
        const size_t i = std::min(size_t(at), power.size() - 2);
        const double value = power[i] + (power[i + 1] - power[i]) * (at - double(i));
        return 0.5 * toDb(std::max(value, 1e-20));
    };
    FineSpectrum fine;
    for (int n = 0; 20.0 * std::pow(2.0, n / 96.0) <= 20000.0; ++n) {
        const double at = 20.0 * std::pow(2.0, n / 96.0) * kPowerSize / rate, half = at * (std::pow(2.0, 1.0 / 192.0) - 1.0);
        double low = db(at), high = low;
        for (int i = int(std::ceil(at - half)); i <= int(at + half) && size_t(i) < power.size(); ++i) {
            low = std::min(low, db(i));
            high = std::max(high, db(i));
        }
        fine.low.append(low);
        fine.high.append(high);
    }
    return fine;
}

QVector<QVector<double>> decaySlices(const QVector<float> &impulse, int peakIndex, int rate) {
    QVector<QVector<double>> slices;
    for (int slice = 0; slice < kDecaySlices; ++slice) {
        const std::vector<double> power = powerFrom(impulse, peakIndex - rate / 200 + slice * kDecayStepMs * rate / 1000,
                                                    rate / (slice == 0 ? 1000 : 100));
        QVector<double> points;
        for (int n = 0; n < kDecayPoints; ++n) {
            const double at = 20.0 * std::pow(2.0, n / 24.0) * kPowerSize / rate, half = at * (std::pow(2.0, 1.0 / 24.0) - 1.0);
            double sum = 0.0;
            int count = 0;
            for (int i = int(at - half); i <= int(at + half) + 1; ++i, ++count)
                sum += power[size_t(i)];
            points.append(0.5 * toDb(std::max(sum / count, 1e-20)));
        }
        slices.append(points);
    }
    return slices;
}
