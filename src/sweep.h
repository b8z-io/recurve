// The measurement maths: a logarithmic sine sweep, and turning its recording
// back into the impulse response of whatever it was played through.
#pragma once

#include <QString>
#include <QVector>

#include <complex>
#include <vector>

// Fourier transform in place; the size must be a power of two. The inverse
// divides by it.
void transform(std::vector<std::complex<double>> &x, bool inverse);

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
    // Set on a sweep that is usable but odd: some notes arrived out of step. A
    // room's echoes do that, and so does lost sound; only a listener can tell.
    QString doubt;
    // The doubt is one that no room explains; see slippedMs().
    bool slipped = false;
    // Direct sound sits at peakIndex. Scaled so that 1.0 is a path that
    // returns exactly what was played.
    QVector<float> impulse;
    int peakIndex = 0;
    // Samples after the direct sound where only noise is left: past the room's
    // decay, before the end of the recording.
    int noiseOffset = 0;
    double peakDb = -200.0;   // highest recorded sample, dBFS
    double signalDb = -200.0; // RMS while the sweep played
    double noiseDb = -200.0;  // RMS of the silence before it
    double snrDb() const { return signalDb - noiseDb; }
    // How far the sweep stands above the noise at a typical frequency between
    // 100 Hz and 10 kHz. Rumble below that can drown snrDb() of a good sweep.
    double clearDb = -200.0;
};

// recording starts with `lead` samples of silence, recorded before the sweep.
SweepResult analyseSweep(const QVector<float> &recording, int lead, const SweepSpec &spec);

// How much later the midrange arrives than the treble, in ms, when that is more
// than any speaker or room does; 0 otherwise. The recording's clock slipped
// during the sweep, or a little of it was lost: levels are hardly touched, but
// nothing about its timing or echoes can be believed.
double slippedMs(const QVector<float> &impulse, int rate);

// The part of an impulse response used for the room's curve, faded at its end.
inline constexpr double kWindowSeconds = 0.4;
// Power in each bin, rate / kPowerSize hertz apart, of the window that starts
// `offset` samples after the direct sound.
inline constexpr int kPowerSize = 65536;
QVector<double> impulsePower(const SweepResult &result, int rate, int offset = 0);

// The spectrum without any smoothing, 96 points to the octave from 20 Hz to
// 20 kHz. Where many bins share a point, the lowest and the highest, in dB.
struct FineSpectrum {
    QVector<double> low, high;
};
FineSpectrum fineSpectrum(const QVector<float> &impulse, int peakIndex, int rate);

// What is left of the sound after 0, 40, 80 ... ms, in dB, 24 points to the
// octave from 20 Hz. How the bass dies away.
inline constexpr int kDecaySlices = 8;
inline constexpr int kDecayStepMs = 40;
inline constexpr int kDecayPoints = 113; // to 508 Hz
QVector<QVector<double>> decaySlices(const QVector<float> &impulse, int peakIndex, int rate);

// Level of an impulse response at one frequency, in dB.
double impulseMagnitudeDb(const QVector<float> &impulse, int rate, double freq);
