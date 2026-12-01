// Reads the parametric filter text Room EQ Wizard exports, and the nearly
// identical AutoEQ profiles, into bands.
#pragma once

#include "band.h"

#include <QStringList>
#include <QVector>

struct RewResult {
    bool ok = false;
    QString error;
    QVector<Band> bands;
    double preamp = 0.0;
    bool hasPreamp = false;
    int unsupported = 0;
    QStringList warnings;
};

RewResult parseRewText(const QString &text);

// Room EQ Wizard's shelf filters carry a slope S instead of a Q. RBJ's shelf
// alpha is sin(w0)/2 * sqrt((A + 1/A)(1/S - 1) + 2), so the equivalent Q that
// this filter chain takes is 1/sqrt((A + 1/A)(1/S - 1) + 2).
double slopeToQ(double slope, double gainDb);
