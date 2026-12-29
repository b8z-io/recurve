#include "timing.h"

#include "correction.h"
#include "sweep.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

namespace {

using Complex = std::complex<double>;
constexpr double kPi = 3.14159265358979323846;

constexpr double kTurnSeconds = 0.7;
constexpr double kTurnGap = 0.35;
constexpr double kTurnFromHz = 400.0;
constexpr double kTurnToHz = 18000.0;
// Speakers further apart than this are not worth guessing about.
constexpr double kMostGapMs = 12.0;

// The window follows the note: this many cycles either side of the direct
// sound, so that the room has less say the higher it goes.
constexpr double kCycles = 5.0;
constexpr double kLongestWindow = 0.12; // seconds

constexpr double kMostShiftMs = 12.0;
constexpr double kMostShiftCycles = 0.9;

size_t powerOfTwo(size_t least) {
    size_t size = 1;
    while (size < least)
        size <<= 1;
    return size;
}

double smoothStep(double from, double to, double value) {
    const double t = std::clamp((value - from) / (to - from), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// Value of a responseGrid() curve anywhere; the ends hold.
double onGrid(const QVector<double> &values, double freq) {
    const double at = std::clamp(24.0 * std::log2(std::max(freq, 1.0) / 20.0), 0.0, double(values.size() - 1));
    const int i = std::min(int(at), int(values.size()) - 2);
    return values[i] + (values[i + 1] - values[i]) * (at - i);
}

// The sound between two frequencies as an envelope: magnitude is loudness.
std::vector<Complex> analytic(const QVector<float> &x, int rate, double low, double high) {
    const size_t size = powerOfTwo(size_t(x.size()) + 1024);
    std::vector<Complex> spectrum(size);
    for (qsizetype i = 0; i < x.size(); ++i)
        spectrum[size_t(i)] = x[i];
    transform(spectrum, false);
    for (size_t i = 0; i < size; ++i) {
        const double freq = double(i) * rate / double(size);
        double keep = 0.0;
        if (i > 0 && i < size / 2)
            keep = smoothStep(low / 1.4, low, freq) * (1.0 - smoothStep(high, high * 1.4, freq));
        spectrum[i] *= 2.0 * keep;
    }
    transform(spectrum, true);
    spectrum.resize(size_t(x.size()));
    return spectrum;
}

// Where the envelope first comes near its loudest within [from, to).
double firstPeak(const std::vector<Complex> &envelope, int from, int to, double share) {
    from = std::max(from, 1);
    to = std::min(to, int(envelope.size()) - 1);
    double loudest = 0.0;
    for (int i = from; i < to; ++i)
        loudest = std::max(loudest, std::abs(envelope[size_t(i)]));
    for (int i = from; i < to; ++i) {
        const double here = std::abs(envelope[size_t(i)]);
        const double before = std::abs(envelope[size_t(i - 1)]), after = std::abs(envelope[size_t(i + 1)]);
        if (here >= share * loudest && here >= before && here > after) {
            const double bend = before - 2.0 * here + after;
            return i + (bend < 0.0 ? 0.5 * (before - after) / bend : 0.0);
        }
    }
    return (from + to) / 2.0;
}

// The spectrum at each point of the grid, seen through a window as long as a
// few cycles, with time counted from `zero`.
QVector<Complex> earlySpectrum(const QVector<float> &impulse, int rate, double zero) {
    QVector<Complex> out;
    for (const double freq : responseGrid()) {
        const double half = std::min(kCycles / freq, kLongestWindow) * rate;
        const int from = std::max(0, int(std::ceil(zero - half)));
        const int to = std::min(int(impulse.size()) - 1, int(std::floor(zero + half)));
        const double turn = -2.0 * kPi * freq / rate;
        Complex sum = 0.0;
        Complex spin = std::polar(1.0, turn * (from - zero));
        const Complex step = std::polar(1.0, turn);
        for (int i = from; i <= to; ++i, spin *= step) {
            const double window = 0.5 + 0.5 * std::cos(kPi * (i - zero) / half);
            sum += double(impulse[i]) * window * spin;
        }
        out.append(sum);
    }
    return out;
}

// The phase that goes with a level curve when nothing is late.
QVector<double> minimumPhase(const QVector<Complex> &spectrum, int rate) {
    constexpr size_t kSize = 32768;
    QVector<double> logs;
    for (const Complex &value : spectrum)
        logs.append(std::log(std::max(std::abs(value), 1e-12)));
    std::vector<Complex> cepstrum(kSize);
    for (size_t i = 0; i <= kSize / 2; ++i) {
        cepstrum[i] = onGrid(logs, double(i) * rate / kSize);
        if (i > 0 && i < kSize / 2)
            cepstrum[kSize - i] = cepstrum[i];
    }
    transform(cepstrum, true);
    for (size_t i = 1; i < kSize / 2; ++i)
        cepstrum[i] *= 2.0;
    for (size_t i = kSize / 2 + 1; i < kSize; ++i)
        cepstrum[i] = 0.0;
    transform(cepstrum, false);
    QVector<double> phase;
    for (const double freq : responseGrid()) {
        const double at = std::min(freq * kSize / rate, kSize / 2.0 - 1.0);
        const size_t i = size_t(at);
        phase.append(cepstrum[i].imag() + (cepstrum[i + 1].imag() - cepstrum[i].imag()) * (at - double(i)));
    }
    return phase;
}

QJsonArray numbers(const QVector<double> &values) {
    QJsonArray array;
    for (const double value : values)
        array.append(std::round(value * 1000.0) / 1000.0);
    return array;
}

} // namespace

QJsonObject timingToJson(const Timing &timing) {
    QJsonObject object{{"leftDelay", timing.leftDelayMs},
                       {"rightDelay", timing.rightDelayMs},
                       {"leftTrim", timing.leftTrimDb},
                       {"rightTrim", timing.rightTrimDb}};
    if (timing.phase()) {
        object.insert("left", numbers(timing.left));
        object.insert("right", numbers(timing.right));
    }
    return object;
}

Timing timingFromJson(const QJsonObject &object) {
    Timing timing;
    timing.leftDelayMs = std::clamp(object.value("leftDelay").toDouble(), 0.0, 50.0);
    timing.rightDelayMs = std::clamp(object.value("rightDelay").toDouble(), 0.0, 50.0);
    timing.leftTrimDb = std::clamp(object.value("leftTrim").toDouble(), -24.0, 0.0);
    timing.rightTrimDb = std::clamp(object.value("rightTrim").toDouble(), -24.0, 0.0);
    const auto curve = [&](const char *name) {
        QVector<double> values;
        for (const auto &value : object.value(QLatin1String(name)).toArray())
            values.append(std::clamp(value.toDouble(), -kMostShiftMs, kMostShiftMs));
        return values.size() == responseGrid().size() ? values : QVector<double>();
    };
    timing.left = curve("left");
    timing.right = curve("right");
    if (!timing.phase())
        timing.left = timing.right = {};
    return timing;
}

QByteArray phaseName(const Timing &timing) {
    if (!timing.phase())
        return {};
    const QJsonObject what = timingToJson({0, 0, 0, 0, timing.left, timing.right});
    return "recurve-phase-" + QCryptographicHash::hash(QJsonDocument(what).toJson(QJsonDocument::Compact),
                                                       QCryptographicHash::Sha1).toHex().left(10);
}

QByteArray phaseFileName(const QByteArray &name, int rate, bool right) {
    return name + "-" + QByteArray::number(rate) + (right ? "-right.wav" : "-left.wav");
}

QByteArray wavFile(const QVector<float> &samples, int rate) {
    QByteArray wav = "RIFF";
    const auto little = [&](quint32 value, int bytes) {
        for (int i = 0; i < bytes; ++i)
            wav.append(char(value >> (8 * i)));
    };
    const quint32 bytes = quint32(samples.size()) * 4;
    little(36 + bytes, 4);
    wav += "WAVEfmt ";
    little(16, 4);
    little(3, 2); // float
    little(1, 2);
    little(quint32(rate), 4);
    little(quint32(rate) * 4, 4);
    little(4, 2);
    little(32, 2);
    wav += "data";
    little(bytes, 4);
    wav.append(reinterpret_cast<const char *>(samples.constData()), qsizetype(bytes));
    return wav;
}

QVector<float> phaseFilter(const QVector<double> &laterMs, int rate) {
    const int length = int(std::lround(rate * 8192.0 / 48000.0));
    const int centre = int(std::lround(kPhaseLatencyMs * rate / 1000.0));
    const size_t size = powerOfTwo(size_t(length) * 4);
    const double binHz = double(rate) / double(size);

    // Phase is lateness added up over frequency, from the top down so that the
    // treble stays where it is.
    std::vector<double> phase(size / 2 + 1, 0.0);
    for (size_t i = size / 2; i-- > 0;) {
        const double freq = (double(i) + 0.5) * binHz;
        const double ms = laterMs.isEmpty() || freq > 20000.0 ? 0.0 : onGrid(laterMs, freq);
        phase[i] = phase[i + 1] + 2.0 * kPi * ms / 1000.0 * binHz;
    }
    // A real filter can only be in or out of phase at 0 Hz. Get there below 20.
    const size_t low = size_t(std::ceil(20.0 / binHz));
    const double rest = std::round(phase[low] / kPi) * kPi;
    for (size_t i = 0; i < low; ++i)
        phase[i] = rest + (phase[low] - rest) * double(i) / double(low);

    std::vector<Complex> spectrum(size);
    for (size_t i = 0; i <= size / 2; ++i) {
        const Complex value = std::polar(1.0, phase[i] - 2.0 * kPi * double(i) * centre / double(size));
        spectrum[i] = i == size / 2 ? Complex(value.real()) : value;
        if (i > 0 && i < size / 2)
            spectrum[size - i] = std::conj(value);
    }
    transform(spectrum, true);
    QVector<float> filter(length);
    const int fadeIn = centre / 3, fadeOut = length / 3;
    for (int i = 0; i < length; ++i) {
        double window = 1.0;
        if (i < fadeIn)
            window = 0.5 - 0.5 * std::cos(kPi * i / fadeIn);
        else if (i >= length - fadeOut)
            window = 0.5 - 0.5 * std::cos(kPi * (length - 1 - i) / fadeOut);
        filter[i] = float(spectrum[size_t(i)].real() * window);
    }
    return filter;
}

double firstArrival(const QVector<float> &impulse, int rate) {
    // Half as loud as the loudest, so that a reflection cannot pose as it.
    return firstPeak(analytic(impulse, rate, 2000.0, 10000.0), 0, std::min(int(impulse.size()), kKeptBefore + rate / 20), 0.5);
}

Lateness lateness(const QVector<QVector<float>> &impulses, int rate) {
    const QVector<double> grid = responseGrid();
    QVector<Complex> together(grid.size());
    for (const QVector<float> &impulse : impulses) {
        const QVector<Complex> spectrum = earlySpectrum(impulse, rate, firstArrival(impulse, rate));
        const QVector<double> expected = minimumPhase(spectrum, rate);
        QVector<Complex> extra;
        for (int i = 0; i < grid.size(); ++i)
            extra.append(std::polar(1.0, std::arg(spectrum[i]) - expected[i]));
        // What is left of a plain delay, from the midrange up.
        double sum = 0.0, count = 0.0;
        for (int i = 1; i < grid.size(); ++i) {
            if (grid[i] < 1500.0 || grid[i] > 8000.0)
                continue;
            sum += -std::arg(extra[i] * std::conj(extra[i - 1])) / (2.0 * kPi * (grid[i] - grid[i - 1]));
            ++count;
        }
        const double delay = sum / count;
        // And a common angle, so that positions can be compared.
        Complex mean = 0.0;
        for (int i = 0; i < grid.size(); ++i) {
            extra[i] *= std::polar(1.0, 2.0 * kPi * grid[i] * delay);
            if (grid[i] >= 1500.0 && grid[i] <= 8000.0)
                mean += extra[i];
        }
        const Complex turn = std::abs(mean) > 0.0 ? std::conj(mean) / std::abs(mean) : Complex(1.0);
        for (int i = 0; i < grid.size(); ++i)
            together[i] += extra[i] * turn / double(impulses.size());
    }

    Lateness result;
    for (int i = 0; i < grid.size(); ++i) {
        // Smoothed over a third of an octave.
        Complex turned = 0.0;
        double alike = 0.0, weights = 0.0;
        for (int k = std::max(1, i - 6); k <= std::min(int(grid.size()) - 1, i + 6); ++k) {
            const double weight = 1.0 + std::cos(kPi * (k - i) / 7.0);
            turned += weight * together[k] * std::conj(together[k - 1]);
            alike += weight * std::abs(together[k]);
            weights += weight;
        }
        const double cycles = -std::arg(turned) / (2.0 * kPi);
        result.ms.append(1000.0 * cycles / (grid[i] * (1.0 - std::pow(2.0, -1.0 / 24.0))));
        result.steady.append(alike / weights);
    }
    return result;
}

QVector<double> undoLateness(const Lateness &lateness, double lowestHz) {
    const QVector<double> grid = responseGrid();
    QVector<double> later;
    const double low = std::max(lowestHz, 35.0);
    for (int i = 0; i < grid.size(); ++i) {
        const double freq = grid[i];
        const double most = std::min(kMostShiftMs, kMostShiftCycles * 1000.0 / freq);
        // Far too late is a cancellation, not a delay; there is nothing to undo.
        const double believable = 1.0 - smoothStep(1.3 * most, 2.2 * most, std::abs(lateness.ms[i]));
        const double trust = believable * smoothStep(0.65, 0.9, lateness.steady[i]) * smoothStep(low * 0.8, low * 1.3, freq)
                             * (1.0 - smoothStep(3000.0, 6000.0, freq));
        later.append(-trust * std::clamp(lateness.ms[i], -most, most));
    }
    // Sudden changes ring; round them off.
    QVector<double> smooth;
    for (int i = 0; i < later.size(); ++i) {
        double sum = 0.0, weights = 0.0;
        for (int k = std::max(0, i - 6); k <= std::min(int(later.size()) - 1, i + 6); ++k) {
            const double weight = 1.0 + std::cos(kPi * (k - i) / 7.0);
            sum += weight * later[k];
            weights += weight;
        }
        smooth.append(sum / weights);
    }
    return smooth;
}

double spread(const Lateness &lateness) {
    const QVector<double> grid = responseGrid();
    double sum = 0.0;
    int count = 0;
    for (int i = 0; i < grid.size(); ++i) {
        if (grid[i] < 60.0 || grid[i] > 3000.0)
            continue;
        const double cycles = std::clamp(lateness.ms[i] * grid[i] / 1000.0, -3.0, 3.0);
        sum += cycles * cycles;
        ++count;
    }
    return std::sqrt(sum / count);
}

QVector<float> convolved(const QVector<float> &sound, const QVector<float> &filter) {
    const size_t length = size_t(sound.size() + filter.size() - 1), size = powerOfTwo(length);
    std::vector<Complex> a(size), b(size);
    for (qsizetype i = 0; i < sound.size(); ++i)
        a[size_t(i)] = sound[i];
    for (qsizetype i = 0; i < filter.size(); ++i)
        b[size_t(i)] = filter[i];
    transform(a, false);
    transform(b, false);
    for (size_t i = 0; i < size; ++i)
        a[i] *= b[i];
    transform(a, true);
    QVector<float> out(qsizetype(length), 0.0f);
    for (size_t i = 0; i < length; ++i)
        out[qsizetype(i)] = float(a[i].real());
    return out;
}

namespace {

SweepSpec turnSpec(int rate, double levelDb) { return {rate, kTurnFromHz, kTurnToHz, kTurnSeconds, levelDb}; }
int turnStep(int rate) { return int((kTurnSeconds + kTurnGap) * rate); }

} // namespace

Turns makeTurns(int rate, double levelDb) {
    const QVector<float> chirp = makeSweep(turnSpec(rate, levelDb));
    const int step = turnStep(rate);
    Turns turns;
    turns.sound.fill(0.0f, 2 * step + chirp.size());
    for (const int start : {0, step, 2 * step})
        std::copy(chirp.begin(), chirp.end(), turns.sound.begin() + start);
    // Changing over in the silence.
    turns.rightFrom = step - int(kTurnGap * rate / 2);
    turns.rightTo = 2 * step - int(kTurnGap * rate / 2);
    return turns;
}

Gap analyseTurns(const QVector<float> &recording, int lead, int rate) {
    Gap gap;
    const QVector<float> chirp = makeSweep(turnSpec(rate, 0.0));
    const int step = turnStep(rate);
    if (recording.size() < lead + 2 * step + chirp.size())
        return gap;
    const size_t size = powerOfTwo(size_t(recording.size() + chirp.size()));
    std::vector<Complex> played(size), heard(size);
    for (qsizetype i = 0; i < chirp.size(); ++i)
        played[size_t(i)] = chirp[i];
    for (qsizetype i = lead; i < recording.size(); ++i)
        heard[size_t(i - lead)] = recording[i];
    transform(played, false);
    transform(heard, false);
    double strongest = 0.0;
    for (const Complex &value : played)
        strongest = std::max(strongest, std::norm(value));
    for (size_t i = 0; i < size; ++i) {
        const double freq = double(std::min(i, size - i)) * rate / double(size);
        const double keep = smoothStep(700.0, 1200.0, freq) * (1.0 - smoothStep(9000.0, 13000.0, freq));
        // One-sided, for an envelope.
        heard[i] *= i < size / 2 ? 2.0 * keep * std::conj(played[i]) / (std::norm(played[i]) + strongest * 1e-6) : 0.0;
    }
    transform(heard, true);

    const int room = rate / 50;
    const int search = std::min(int(0.5 * rate), step / 2);
    const double first = firstPeak(heard, 1, search, 0.5);
    const double second = firstPeak(heard, int(first) + step - room, int(first) + step + room, 0.5);
    const double third = firstPeak(heard, int(first) + 2 * step - room, int(first) + 2 * step + room, 0.5);

    // Compares two direct sounds whole, which is finer than comparing peaks.
    const int around = rate / 1000;
    const auto shift = [&](double from, double to, double *sign, double *likeness) {
        const int a = int(std::lround(from)), b = int(std::lround(to));
        double best = 0.0, energyA = 0.0, energyB = 0.0;
        int at = 0;
        std::vector<double> match;
        const int most = rate / 4000;
        for (int lag = -most; lag <= most; ++lag) {
            double sum = 0.0;
            for (int i = -around / 2; i <= around; ++i) {
                const int x = a + i, y = b + i + lag;
                if (x >= 0 && y >= 0 && size_t(y) < size)
                    sum += heard[size_t(x)].real() * heard[size_t(y)].real();
            }
            match.push_back(sum);
            if (std::abs(sum) > std::abs(best)) {
                best = sum;
                at = lag;
            }
        }
        for (int i = -around / 2; i <= around; ++i) {
            if (a + i < 0 || size_t(b + i + at) >= size)
                continue;
            energyA += std::norm(heard[size_t(a + i)].real());
            energyB += std::norm(heard[size_t(b + i + at)].real());
        }
        *sign = best < 0.0 ? -1.0 : 1.0;
        *likeness = std::abs(best) / std::sqrt(std::max(energyA * energyB, 1e-30));
        double fine = 0.0;
        const size_t i = size_t(at + most);
        if (i > 0 && i + 1 < match.size()) {
            const double before = std::abs(match[i - 1]), here = std::abs(best), after = std::abs(match[i + 1]);
            const double bend = before - 2.0 * here + after;
            fine = bend < 0.0 ? 0.5 * (before - after) / bend : 0.0;
        }
        return double(b - a) + at + fine;
    };
    double sign = 1.0, same = 1.0, likeness = 0.0, likeItself = 0.0;
    const double leftToRight = shift(first, second, &sign, &likeness) - step;
    const double drift = shift(first, third, &same, &likeItself) - 2.0 * step;
    // The same speaker twice has to look the same, and clocks are never off by
    // more than a few hundred in a million.
    gap.driftPpm = 1e6 * drift / (2.0 * step);
    gap.rightLaterMs = 1000.0 * (leftToRight - drift / 2.0) / rate;
    gap.inverted = sign < 0.0 && likeness > 0.6;
    gap.ok = same > 0.0 && likeItself > 0.7 && std::abs(gap.driftPpm) < 600.0 && std::abs(gap.rightLaterMs) < kMostGapMs;
    return gap;
}

QVector<Echo> echoes(const QVector<float> &impulse, int rate, int most) {
    const std::vector<Complex> envelope = analytic(impulse, rate, 1000.0, 6000.0);
    const double start = firstArrival(impulse, rate);
    double direct = 0.0;
    for (int i = std::max(0, int(start) - rate / 4000); i <= int(start) + rate / 2500 && i < int(envelope.size()); ++i)
        direct = std::max(direct, std::abs(envelope[size_t(i)]));
    QVector<Echo> found;
    const int apart = rate / 2000;
    for (int i = int(start) + rate / 1700; i < int(start) + rate / 40 && i + apart < int(envelope.size()); ++i) {
        const double here = std::abs(envelope[size_t(i)]);
        bool highest = true;
        for (int k = -apart; k <= apart && highest; ++k)
            highest = std::abs(envelope[size_t(i + k)]) <= here;
        const double db = 20.0 * std::log10(std::max(here, 1e-12) / std::max(direct, 1e-12));
        if (highest && db > -18.0)
            found.append({1000.0 * (i - start) / rate, db});
    }
    std::sort(found.begin(), found.end(), [](const Echo &a, const Echo &b) { return a.db > b.db; });
    found = found.mid(0, most);
    std::sort(found.begin(), found.end(), [](const Echo &a, const Echo &b) { return a.ms < b.ms; });
    return found;
}
