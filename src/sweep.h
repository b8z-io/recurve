// The measurement maths: a logarithmic sine sweep, and turning its recording
// back into the impulse response of whatever it was played through.
#pragma once

#include <QString>
#include <QVector>

struct SweepSpec {
    int rate = 48000;
    double startHz = 10.0;
    double endHz = 22000.0;
    double seconds = 5.5;
    double levelDb = -20.0; // peak, dBFS
};

// Peak level is levelDb; both ends are faded so nothing clicks.
QVector<float> makeSweep(const SweepSpec &spec);

struct SweepResult {
    bool ok = false;
    QString error;
    // Direct sound sits at peakIndex. Scaled so that 1.0 is a path that
    // returns exactly what was played.
    QVector<float> impulse;
    int peakIndex = 0;
    double peakDb = -200.0;   // highest recorded sample, dBFS
    double signalDb = -200.0; // RMS while the sweep played
    double noiseDb = -200.0;  // RMS of the silence before it
    double snrDb() const { return signalDb - noiseDb; }
};

// recording starts with `lead` samples of silence, recorded before the sweep.
SweepResult analyseSweep(const QVector<float> &recording, int lead, const SweepSpec &spec);

// Level of an impulse response at one frequency, in dB.
double impulseMagnitudeDb(const QVector<float> &impulse, int rate, double freq);
