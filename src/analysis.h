// Puts a measurement into words: what the room does, what the speakers do,
// what each filter is for, and what no filter can mend.
#pragma once

#include "correction.h"
#include "timing.h"

#include <QVariantList>

struct Heard {
    QVector<Response> positions; // calibrated
    Response average;
    Response speaker;            // from close up; may be empty
    bool speakerCorrected = false; // or only shown, with the range on Bass
    QVector<float> impulse;      // at the seat; may be empty
    Correction correction;
    Target target;
    double strength = 1.0;
};

// Marks for the graph, in order of frequency: number, freq, db, kind, title,
// text. Kinds: "boom", "dip", "speaker", "limit".
QVariantList explainRoom(const Heard &heard, int rate);
// One for each band: number, freq, gain, q, title, text.
QVariantList explainBands(const Heard &heard, const CorrectionSettings &settings);
// How long the room keeps a note, in ms for a fall of 60 dB; 0 when unclear.
double ringing(const QVector<float> &impulse, double freq, int rate);
