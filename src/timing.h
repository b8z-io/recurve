// Time, where the bands take care of tone: how late each part of the sound
// arrives, and a filter that lines it up without changing any level.
#pragma once

#include <QJsonObject>
#include <QMetaType>
#include <QVector>

// What is played on top of the bands. Delays and trims are plain; `left` and
// `right` say how many milliseconds later each point of responseGrid() should
// come, relative to the treble. Usually negative: bass arrives late.
struct Timing {
    double leftDelayMs = 0.0, rightDelayMs = 0.0;
    double leftTrimDb = 0.0, rightTrimDb = 0.0;
    QVector<double> left, right;

    bool phase() const { return !left.isEmpty() && left.size() == right.size(); }
    bool none() const {
        return !phase() && leftDelayMs == 0.0 && rightDelayMs == 0.0 && leftTrimDb == 0.0 && rightTrimDb == 0.0;
    }
    bool operator==(const Timing &o) const {
        return leftDelayMs == o.leftDelayMs && rightDelayMs == o.rightDelayMs && leftTrimDb == o.leftTrimDb
               && rightTrimDb == o.rightTrimDb && left == o.left && right == o.right;
    }
};
Q_DECLARE_METATYPE(Timing)

QJsonObject timingToJson(const Timing &timing);
Timing timingFromJson(const QJsonObject &object); // none() when it is not one

// Everything passing through the filter comes this much later, or more when the
// bass is later than usual: all else has to wait for it. The same for both sides.
inline constexpr double kPhaseLatencyMs = 20.0;
double phaseLatencyMs(const Timing &timing);
// The filter itself, for one speaker at one sampling rate. Flat in level.
QVector<float> phaseFilter(const QVector<double> &laterMs, int rate, double latencyMs = kPhaseLatencyMs);

// The filters of a correction as files, for an engine that reads them itself.
// Made for every rate it may run at, and named after what is in them.
inline constexpr int kPhaseRates[] = {44100, 48000, 88200, 96000, 176400, 192000};
QByteArray phaseName(const Timing &timing); // empty without a phase filter
QByteArray phaseFileName(const QByteArray &name, int rate, bool right);
// 32-bit float WAV, one channel.
QByteArray wavFile(const QVector<float> &samples, int rate);

// Impulse responses as kept: the direct sound this many samples in.
inline constexpr int kKeptBefore = 960;
// Once lined up, the bass starts before the rest, and needs more than that.
inline constexpr int kKeptEarly = 1440;
inline constexpr int kKeptLength = 18240; // 380 ms at 48 kHz

// How late each point of responseGrid() arrives beyond what its level explains,
// from one or more microphone positions.
struct Lateness {
    QVector<double> ms;
    // 0 to 1: how alike the positions are. What comes from the speaker is the
    // same everywhere; what comes from the room is not.
    QVector<double> steady;
};
Lateness lateness(const QVector<QVector<float>> &impulses, int rate);

// The bass note that is latest, as far as the positions agree on it.
struct LateBass {
    double freq = 0.0, ms = 0.0;
};
LateBass latestBass(const Lateness &lateness);

// What a filter should add to undo it, as far as that is safe: only what all
// positions share, only where the speaker plays, and never by much.
QVector<double> undoLateness(const Lateness &lateness, double lowestHz);

// One number for a whole curve: typical lateness from 40 Hz to 3 kHz, in
// cycles, so that bass and treble count alike.
double spread(const Lateness &lateness);

QVector<float> convolved(const QVector<float> &sound, const QVector<float> &filter);

// Left, right and left again in one recording. The second left shows how far
// the DAC's and the microphone's clocks drift apart.
struct Turns {
    QVector<float> sound;
    int rightFrom = 0, rightTo = 0; // samples; the rest is the left speaker
};
Turns makeTurns(int rate, double levelDb);
struct Gap {
    bool ok = false;
    double rightLaterMs = 0.0;
    double driftPpm = 0.0;
    bool inverted = false; // one speaker pushes while the other pulls
};
Gap analyseTurns(const QVector<float> &recording, int lead, int rate);

// The first arrival in a kept impulse response, in samples.
double firstArrival(const QVector<float> &impulse, int rate);
struct Echo {
    double ms = 0.0, db = 0.0;
};
// The strongest early reflections, from 1 to 6 kHz, relative to the direct sound.
QVector<Echo> echoes(const QVector<float> &impulse, int rate, int most = 5);
