// Speaks Equalizer APO's configuration language. Recurve owns one file,
// recurve.txt, which the main config.txt includes.
#pragma once

#include <QByteArray>
#include <QVector>

#include "band.h"
#include "timing.h"

constexpr auto kApoFile = "recurve.txt";

// The curve for both speakers, as the contents of recurve.txt.
// The phase filters are in files of their own, `name` with a rate and a side.
QByteArray apoCurve(const QVector<Band> &left, const QVector<Band> &right, double preamp, const Timing &timing = {},
                    const QByteArray &name = {});

// Equalizer APO only takes a filter made for the rate it runs at.
inline constexpr int kApoRates[] = {44100, 48000, 88200, 96000, 176400, 192000};
QByteArray apoFilterFile(const QByteArray &name, int rate, bool right);
// 32-bit float WAV, one channel.
QByteArray wavFile(const QVector<float> &samples, int rate);

enum class ApoConfig {
    Fresh, // as installed, or empty: a demonstration nobody chose
    Ours,  // plays recurve.txt
    Theirs // someone's own settings, without Recurve
};
ApoConfig apoConfigKind(const QByteArray &config);

// config.txt playing Recurve alone, or on top of what it plays already.
QByteArray apoOnlyRecurve();
QByteArray apoWithRecurve(const QByteArray &config);
