#include "correction.h"

#include "dsp.h"
#include "rewapi.h"

#include <QCoreApplication>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

namespace {

constexpr int kPerOctave = 24;
constexpr double kLowHz = 20.0;
constexpr double kHighHz = 20000.0;
// Points nearer the noise than this say nothing about the room.
constexpr double kTrustedDb = 10.0;
// The target is laid through the measured curve over this range.
constexpr double kLevelFromHz = 300.0;
constexpr double kLevelToHz = 3000.0;
// Where a speaker has fallen this far, boosting only strains it.
constexpr double kRolledOffDb = 10.0;
// Dips are filled by no more than this, on top of what the target itself asks.
constexpr double kMostFillDb = 3.0;
constexpr double kMinQ = 0.5;
constexpr double kMaxCutQ = 8.0;
constexpr double kMaxBoostQ = 3.0;
constexpr double kWorthwhileDb = 0.5;
// Correcting the speaker itself: gently, and only what a third of an octave
// shows. Bass and speaker hand over between these two.
constexpr double kSpeakerToHz = 15000.0;
constexpr double kSpeakerOnlyHz = 500.0;
constexpr double kSpeakerBoostDb = 3.0;
constexpr double kSpeakerCutDb = 7.0;
constexpr double kSpeakerMaxQ = 3.0;
constexpr int kBandsWithSpeaker = 14;
constexpr double kSoftenHz = 3200.0;
constexpr double kSoftenQ = 0.8;

QString tr(const char *text) { return QCoreApplication::translate("Correction", text); }

double octaves(double from, double to) { return std::log2(to / from); }

// Median of db over `width` octaves around each point, so that one deep, narrow
// dip does not drag its surroundings down.
QVector<double> smoothed(const Response &response, double width) {
    QVector<double> out(response.size());
    for (int i = 0; i < response.size(); ++i) {
        QVector<double> near;
        for (const ResponsePoint &point : response) {
            if (std::abs(octaves(response[i].freq, point.freq)) <= width / 2)
                near.append(point.db);
        }
        std::nth_element(near.begin(), near.begin() + near.size() / 2, near.end());
        out[i] = near[near.size() / 2];
    }
    return out;
}

struct Goal {
    double freq;
    double db;     // what the bands should add here
    double weight; // 0 where the measurement cannot be trusted
};

double errorOf(const QVector<Goal> &goals, const QVector<Band> &bands, int rate) {
    double sum = 0.0;
    for (const Goal &goal : goals) {
        const double miss = responseDb(bands, 0.0, false, rate, goal.freq) - goal.db;
        sum += goal.weight * miss * miss;
    }
    return sum;
}

struct Limits {
    double fromHz, toHz, boostDb, cutDb;
    bool speaker = false;
};

// Narrow cuts only hold where the wavelength is long. Higher up they fit one
// position of the microphone and miss a head that moves.
double narrowestCut(double freq, bool speaker) {
    // A speaker's own resonances are the same wherever the head is.
    if (speaker && freq > kSpeakerOnlyHz)
        return kSpeakerMaxQ;
    return freq <= 100.0 ? kMaxCutQ : kMaxCutQ * std::pow(100.0 / freq, 0.6);
}

void keepWithin(Band &band, const Limits &limits) {
    band.freq = std::clamp(band.freq, limits.fromHz, limits.toHz);
    band.gain = std::clamp(band.gain, -limits.cutDb, limits.boostDb);
    band.q = std::clamp(band.q, kMinQ, band.gain > 0 ? kMaxBoostQ : narrowestCut(band.freq, limits.speaker));
}

// Coordinate search: nudge one number at a time, keep what helps, and take
// smaller steps once nothing does.
void refine(QVector<Band> &bands, const QVector<Goal> &goals, const Limits &limits, int rate, int rounds) {
    // What each band does at each goal, so that only the one that moves has to be
    // worked out again.
    QVector<QVector<double>> parts;
    QVector<double> total(goals.size(), 0.0), part(goals.size());
    const auto shape = [&](const Band &band, QVector<double> &out) {
        const Biquad biquad = makeBiquad(band.type, rate, band.freq, band.q, band.gain);
        for (int i = 0; i < goals.size(); ++i)
            out[i] = band.flat() ? 0.0 : biquadMagnitudeDb(biquad, rate, goals[i].freq);
    };
    for (const Band &band : std::as_const(bands)) {
        shape(band, part);
        parts.append(part);
        for (int i = 0; i < goals.size(); ++i)
            total[i] += part[i];
    }
    double best = errorOf(goals, bands, rate);
    double step = 1.0;
    for (int round = 0; round < rounds && step > 0.02; ++round) {
        const double before = best;
        for (int n = 0; n < bands.size(); ++n) {
            Band &band = bands[n];
            for (int which = 0; which < 3; ++which) {
                for (double sign : {1.0, -1.0}) {
                    const Band old = band;
                    if (which == 0)
                        band.freq *= std::pow(2.0, sign * step / 6.0);
                    else if (which == 1)
                        band.gain += sign * step;
                    else
                        band.q *= std::pow(2.0, sign * step / 2.0);
                    keepWithin(band, limits);
                    if (band == old)
                        continue;
                    shape(band, part);
                    double error = 0.0;
                    for (int i = 0; i < goals.size(); ++i) {
                        const double miss = total[i] - parts[n][i] + part[i] - goals[i].db;
                        error += goals[i].weight * miss * miss;
                    }
                    if (error < best) {
                        best = error;
                        for (int i = 0; i < goals.size(); ++i)
                            total[i] += part[i] - parts[n][i];
                        parts[n] = part;
                        break;
                    }
                    band = old;
                }
            }
        }
        if (before - best < 0.01 * before)
            step /= 2.0;
    }
}

} // namespace

double MicCalibration::at(double freq) const {
    if (points.isEmpty())
        return 0.0;
    if (freq <= points.first().freq)
        return points.first().db;
    for (int i = 1; i < points.size(); ++i) {
        if (freq <= points[i].freq) {
            const Point &a = points[i - 1], &b = points[i];
            return a.db + (b.db - a.db) * octaves(a.freq, freq) / octaves(a.freq, b.freq);
        }
    }
    return points.last().db;
}

MicCalibration parseMicCalibration(const QString &text) {
    static const QRegularExpression serial(R"(SERNO:?\s*([\w-]+))", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression separators(R"([\s,;]+)");
    MicCalibration calibration;
    calibration.serial = serial.match(text).captured(1);
    for (const QString &line : text.split('\n')) {
        const QStringList fields = line.trimmed().split(separators, Qt::SkipEmptyParts);
        if (fields.size() < 2)
            continue;
        bool isFreq = false, isDb = false;
        const double freq = fields[0].toDouble(&isFreq);
        const double db = fields[1].toDouble(&isDb);
        if (!isFreq || !isDb)
            continue; // a heading
        // Some files begin with the sensitivity, as a frequency and a level.
        if (calibration.points.size() == 1 && freq < calibration.points.first().freq)
            calibration.points.clear();
        if (!(freq > 0.0) || !std::isfinite(freq) || !(std::abs(db) <= 60.0)
            || (!calibration.points.isEmpty() && freq <= calibration.points.last().freq)) {
            calibration.points.clear();
            calibration.error = tr("This is not a microphone calibration file.");
            return calibration;
        }
        calibration.points.append({freq, db});
    }
    if (calibration.points.size() < 5) {
        calibration.points.clear();
        calibration.error = tr("This is not a microphone calibration file.");
        return calibration;
    }
    calibration.ok = true;
    return calibration;
}

QVector<double> responseGrid() {
    QVector<double> grid;
    const int count = int(octaves(kLowHz, kHighHz) * kPerOctave);
    for (int i = 0; i <= count; ++i)
        grid.append(kLowHz * std::pow(2.0, double(i) / kPerOctave));
    return grid;
}

Response measuredResponse(const SweepResult &sweep, int rate, const MicCalibration &calibration) {
    const QVector<double> power = impulsePower(sweep, rate);
    const QVector<double> noise = impulsePower(sweep, rate, sweep.noiseOffset);
    const double binHz = double(rate) / kPowerSize;

    // Mean over a band whose edges fall between bins.
    const auto mean = [&](const QVector<double> &values, double from, double to) {
        const double a = from / binHz, b = to / binHz;
        double sum = 0.0;
        for (int i = int(a + 0.5); i <= int(b + 0.5) && i < values.size(); ++i)
            sum += values[i] * std::max(0.0, std::min(b, i + 0.5) - std::max(a, i - 0.5));
        return sum / (b - a);
    };

    Response response;
    for (double freq : responseGrid()) {
        const double along = std::clamp(octaves(100.0, freq) / octaves(100.0, 10000.0), 0.0, 1.0);
        const double width = 1.0 / 12.0 + along * (1.0 / 3.0 - 1.0 / 12.0);
        const double from = freq * std::pow(2.0, -width / 2), to = freq * std::pow(2.0, width / 2);
        const double heard = 10.0 * std::log10(std::max(mean(power, from, to), 1e-20));
        const double floor = 10.0 * std::log10(std::max(mean(noise, from, to), 1e-20));
        response.append({freq, heard - calibration.at(freq), heard - floor});
    }
    return response;
}

Response speakerResponse(const QVector<float> &impulse, double arrival, int rate) {
    constexpr int kSize = 16384;
    const int from = std::max(0, int(arrival) - rate / 1000), to = int(arrival) + 6 * rate / 1000;
    const int fade = 3 * rate / 1000;
    std::vector<std::complex<double>> spectrum(kSize);
    for (int i = from; i < to && i < impulse.size(); ++i) {
        const int left = to - i;
        spectrum[size_t(i - from)] = impulse[i] * (left < fade ? 0.5 - 0.5 * std::cos(M_PI * left / fade) : 1.0);
    }
    transform(spectrum, false);
    Response response;
    for (const double freq : responseGrid()) {
        double sum = 0.0;
        int count = 0;
        const int a = int(freq * std::pow(2.0, -1.0 / 6.0) * kSize / rate);
        const int b = std::min(int(freq * std::pow(2.0, 1.0 / 6.0) * kSize / rate) + 1, kSize / 2);
        for (int i = a; i <= b; ++i, ++count)
            sum += std::norm(spectrum[size_t(i)]);
        response.append({freq, 10.0 * std::log10(std::max(sum / count, 1e-20)), freq < kSpeakerFromHz ? 0.0 : 60.0});
    }
    return response;
}

Response averageResponses(const QVector<Response> &responses) {
    if (responses.isEmpty())
        return {};
    Response average = responses.first();
    for (int i = 0; i < average.size(); ++i) {
        double power = 0.0;
        double noise = 0.0;
        for (const Response &response : responses) {
            if (response.size() != average.size())
                return {};
            power += std::pow(10.0, response[i].db / 10.0);
            noise += std::pow(10.0, (response[i].db - response[i].clearDb) / 10.0);
        }
        average[i].db = 10.0 * std::log10(power / responses.size());
        average[i].clearDb = 10.0 * std::log10(power / noise);
    }
    return average;
}

double targetDb(const Target &target, double freq) {
    if (target.shape == Target::Shape::Flat)
        return 0.0;
    // The listening-room preference curve, close enough to draw: a bass shelf
    // around 105 Hz and a slope of about a decibel an octave from 1 kHz up.
    Band bass;
    bass.enabled = true;
    bass.type = BandType::LowShelf;
    bass.freq = 105.0;
    bass.q = kShelfQ;
    bass.gain = target.bassDb;
    const double slope = target.shape == Target::Shape::Warm ? 0.5 : 1.0;
    return bandMagnitudeDb(bass, 48000.0, freq) - slope * std::max(0.0, octaves(1000.0, freq));
}

bool roomLevel(const Response &measured, const Target &target, double *levelDb) {
    double sum = 0.0;
    int count = 0;
    for (const ResponsePoint &point : measured) {
        if (point.freq >= kLevelFromHz && point.freq <= kLevelToHz && point.clearDb >= kTrustedDb) {
            sum += point.db - targetDb(target, point.freq);
            ++count;
        }
    }
    if (count < kPerOctave)
        return false;
    *levelDb = sum / count;
    return true;
}

Correction correctRoom(const Response &measured, const CorrectionSettings &settings, int rate) {
    Correction result;
    if (!roomLevel(measured, settings.target, &result.levelDb)) {
        result.error = tr("The measurement is too noisy to correct. Turn the sweep up and try again.");
        return result;
    }

    // Where the speakers give up: going down from the midrange, the first place
    // the octave around it is far below the level.
    const QVector<double> octave = smoothed(measured, 1.0);
    result.lowestHz = kLowHz;
    for (int i = measured.size() - 1; i >= 0; --i) {
        if (measured[i].freq < kLevelFromHz && octave[i] < result.levelDb - kRolledOffDb) {
            result.lowestHz = measured[i].freq;
            break;
        }
    }

    // Nor is anything boosted that was never heard above the noise.
    for (int i = 0; i < measured.size() - 1 && measured[i].freq < 100.0; ++i) {
        if (measured[i].clearDb >= kTrustedDb)
            break;
        result.lowestHz = std::max(result.lowestHz, measured[i + 1].freq);
    }

    const bool speaker = settings.speaker.size() == measured.size();
    const double highest = speaker ? kSpeakerToHz : std::clamp(settings.highestHz, 100.0, kHighHz);
    // What a flat speaker would need, around its own middle.
    QVector<double> flat(measured.size(), 0.0);
    if (speaker) {
        double middle = 0.0;
        int counted = 0;
        for (const ResponsePoint &point : settings.speaker) {
            if (point.freq >= 500.0 && point.freq <= 5000.0) {
                middle += point.db;
                ++counted;
            }
        }
        middle /= counted;
        for (int i = 0; i < measured.size(); ++i)
            flat[i] = std::clamp(middle - settings.speaker[i].db, -kSpeakerCutDb,
                                 measured[i].freq > 10000.0 ? 1.5 : kSpeakerBoostDb);
    }
    QVector<Goal> goals;
    int trusted = 0, inRange = 0;
    for (int i = 0; i < measured.size(); ++i) {
        const ResponsePoint &point = measured[i];
        // Past the range the bands should do nothing; two octaves of that is
        // enough to hold their skirts down.
        if (point.freq > highest * 4)
            break;
        Goal goal{point.freq, 0.0, 1.0};
        if (point.freq <= highest) {
            const double shape = targetDb(settings.target, point.freq);
            const double wanted = result.levelDb + shape;
            goal.db = wanted - point.db;
            // A dip that its surroundings do not share is a cancellation. It
            // swallows whatever is put into it, so fill only the broad part.
            if (goal.db > 0.0)
                goal.db = std::clamp(wanted - octave[i], 0.0, goal.db);
            goal.db = std::min(goal.db, std::max(shape, 0.0) + kMostFillDb);
            goal.db = std::clamp(goal.db, -settings.maxCutDb, settings.maxBoostDb);
            if (speaker && point.freq > kSpeakerFromHz) {
                const double share = std::clamp(octaves(kSpeakerFromHz, point.freq)
                                                    / octaves(kSpeakerFromHz, kSpeakerOnlyHz), 0.0, 1.0);
                goal.db += share * (flat[i] - goal.db);
            }
            if (point.freq >= result.lowestHz && point.freq <= kSpeakerOnlyHz)
                ++inRange;
            if (point.freq < result.lowestHz)
                // Hold it still, but only loosely: noise may not steer the fit.
                goal = {point.freq, point.clearDb < kTrustedDb ? 0.0 : std::min(goal.db, 0.0), 0.3};
            else if (point.clearDb < kTrustedDb && (!speaker || point.freq < kSpeakerOnlyHz))
                goal.weight = 0.0;
            else if (point.freq <= kSpeakerOnlyHz)
                ++trusted;
            goal.db *= std::clamp(settings.strength, 0.0, 1.0);
        }
        goals.append(goal);
    }
    if (result.lowestHz > 80.0 || trusted * 3 < inRange * 2) {
        result.error = tr("The bass is lost in the room's noise. Turn the sweep up and try again.");
        return result;
    }

    const Limits limits{kLowHz, highest, settings.maxBoostDb, settings.maxCutDb, speaker};
    const int most = std::min(speaker ? kBandsWithSpeaker : settings.maxBands,
                              kMaxBands - (settings.trebleDb > 0.0 ? 1 : 0) - (settings.softenDb > 0.0 ? 1 : 0));
    QVector<Band> bands;
    double error = errorOf(goals, bands, rate);
    QVector<int> tried; // starting points that led nowhere
    while (bands.size() < most) {
        // Start the next band on the widest, tallest thing still wrong.
        QVector<double> miss(goals.size());
        for (int i = 0; i < goals.size(); ++i)
            miss[i] = goals[i].weight * (goals[i].db - responseDb(bands, 0.0, false, rate, goals[i].freq));
        int worst = -1, wide = 1;
        double largest = 0.0;
        for (int i = 0; i < goals.size() && goals[i].freq <= highest; ++i) {
            if (std::any_of(tried.begin(), tried.end(), [&](int at) { return std::abs(at - i) <= 3; }))
                continue;
            int from = i, to = i;
            while (from > 0 && miss[from - 1] * miss[i] > 0 && std::abs(miss[from - 1]) > std::abs(miss[i]) / 2)
                --from;
            while (to + 1 < miss.size() && miss[to + 1] * miss[i] > 0
                   && std::abs(miss[to + 1]) > std::abs(miss[i]) / 2)
                ++to;
            const double size = std::abs(miss[i]) * std::sqrt(double(to - from + 1));
            if (std::abs(miss[i]) > kWorthwhileDb && size > largest) {
                largest = size;
                worst = i;
                wide = to - from + 1;
            }
        }
        if (worst < 0)
            break;
        const double width = double(wide) / kPerOctave;
        Band band;
        band.enabled = true;
        band.freq = goals[worst].freq;
        band.gain = miss[worst];
        band.q = std::pow(2.0, width / 2) / (std::pow(2.0, width) - 1.0);
        keepWithin(band, limits);

        QVector<Band> next = bands;
        next.append(band);
        refine(next, goals, limits, rate, 12);
        const double improved = errorOf(goals, next, rate);
        if (improved > error * 0.97) {
            tried.append(worst);
            continue;
        }
        bands = next;
        error = improved;
    }
    refine(bands, goals, limits, rate, 60);

    bands.removeIf([](const Band &band) { return std::abs(band.gain) < kWorthwhileDb; });
    for (Band &band : bands) {
        band.freq = std::round(band.freq * 10.0) / 10.0;
        band.gain = std::round(band.gain * 10.0) / 10.0;
        band.q = std::round(band.q * 100.0) / 100.0;
    }
    std::sort(bands.begin(), bands.end(), [](const Band &a, const Band &b) { return a.freq < b.freq; });
    // The search can leave two bands on the same spot; one does the same.
    for (int i = 0; i + 1 < bands.size();) {
        Band &a = bands[i];
        const Band &b = bands[i + 1];
        const double gain = a.gain + b.gain;
        if (a.gain * b.gain > 0 && b.freq / a.freq < 1.02 && std::max(a.q, b.q) / std::min(a.q, b.q) < 1.15
            && gain <= settings.maxBoostDb && gain >= -settings.maxCutDb) {
            a.gain = gain;
            bands.removeAt(i + 1);
        } else {
            ++i;
        }
    }
    if (settings.softenDb > 0.0)
        bands.append({true, BandType::Peaking, kSoftenHz, -std::min(settings.softenDb, 6.0), kSoftenQ});
    if (settings.trebleDb > 0.0) {
        Band treble;
        treble.enabled = true;
        treble.type = BandType::HighShelf;
        treble.freq = settings.trebleHz;
        treble.q = kShelfQ;
        treble.gain = std::min(settings.trebleDb, settings.maxBoostDb);
        bands.append(treble);
    }
    result.bands = bands;
    result.preamp = safePreamp(bands, rate);
    result.ok = true;
    return result;
}
