// From measured sweeps to parametric bands: microphone calibration, the room's
// smoothed curve, the target it should follow, and the bands that get it there.
#pragma once

#include "band.h"
#include "sweep.h"

#include <QString>
#include <QVector>

struct MicCalibration {
    bool ok = false;
    QString error;
    QString serial;
    struct Point {
        double freq = 0.0;
        double db = 0.0; // what the microphone adds here
    };
    QVector<Point> points;

    double at(double freq) const; // 0 without a calibration
};

// miniDSP's UMIK files, Dayton's .omn, .omm and .txt files, and any other list of
// frequency and level. A third column, the phase, is ignored.
MicCalibration parseMicCalibration(const QString &text);

struct ResponsePoint {
    double freq = 0.0;
    double db = 0.0;
    double clearDb = 0.0; // above the noise
};
using Response = QVector<ResponsePoint>;

// 20 Hz to 20 kHz, 24 points an octave. Smoothed over a twelfth of an octave in
// the bass, widening to a third in the treble.
Response measuredResponse(const SweepResult &sweep, int rate, const MicCalibration &calibration);

// One speaker with the microphone close to it: only the first few milliseconds,
// before the room answers. Says nothing below kSpeakerFromHz.
inline constexpr double kSpeakerFromHz = 300.0;
Response speakerResponse(const QVector<float> &impulse, double arrival, int rate);

// The frequencies every Response is sampled at.
QVector<double> responseGrid();

// Several positions, or left and right, as one curve. Averages power, of the
// sweeps and of the noise.
Response averageResponses(const QVector<Response> &responses);

struct Target {
    enum class Shape { Flat, Warm, Harman };
    Shape shape = Shape::Harman;
    double bassDb = 6.6; // not for Flat
};

// Relative to the level around 1 kHz.
double targetDb(const Target &target, double freq);

struct CorrectionSettings {
    Target target;
    // Measured peaks and dips are corrected up to here. Above it the treble is
    // left as the speakers make it: never cut.
    double highestHz = 500.0;
    // A high shelf on top of the correction, for whoever wants more treble.
    double trebleDb = 0.0;
    double trebleHz = 4000.0;
    double maxBoostDb = 6.0;
    double maxCutDb = 15.0;
    int maxBands = 10;
    // How much of the correction to make, from 0 to 1.
    double strength = 1.0;
    // A broad dip around 3 kHz, where speakers sound harsh.
    double softenDb = 0.0;
    // The speaker by itself, from speakerResponse(). With it the range above
    // the bass is corrected too: to a flat speaker, not to a flat room.
    Response speaker;
};

struct Correction {
    bool ok = false;
    QString error;
    QVector<Band> bands;
    double preamp = 0.0;
    double levelDb = 0.0;  // where the target sits on the measured curve
    double lowestHz = 0.0; // nothing below this is boosted
};

// How loud it is on the whole, against the target; false when it is too noisy.
bool roomLevel(const Response &measured, const Target &target, double *levelDb);

Correction correctRoom(const Response &measured, const CorrectionSettings &settings, int rate = 48000);
