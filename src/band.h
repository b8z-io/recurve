// A single parametric EQ band, independent of any audio backend.
#pragma once

#include <QJsonObject>
#include <QString>

// How many bands the sink has, see pkgbuild/60-recurve.conf.
inline constexpr int kMaxBands = 16;

// A shelf at slope 1. REW's plain LS and HS filters are this, and say no Q.
inline constexpr double kShelfQ = 0.70710678118654752;

enum class BandType { Peaking, LowShelf, HighShelf };

struct Band {
    bool enabled = false;
    BandType type = BandType::Peaking;
    double freq = 1000.0;
    double gain = 0.0;
    double q = 1.0;

    bool operator==(const Band &o) const {
        return enabled == o.enabled && type == o.type && freq == o.freq && gain == o.gain && q == o.q;
    }

    bool flat() const { return !enabled || qFuzzyZero(gain); }

    static bool qFuzzyZero(double v) { return v > -0.005 && v < 0.005; }
};

// REW writes PK, LS and HS; Accept the long names too, since AutoEQ and
// hand-written files use them.
inline QString bandTypeCode(BandType type) {
    switch (type) {
    case BandType::LowShelf: return QStringLiteral("LS");
    case BandType::HighShelf: return QStringLiteral("HS");
    case BandType::Peaking: break;
    }
    return QStringLiteral("PK");
}

inline BandType bandTypeFromCode(const QString &code) {
    const QString c = code.trimmed().toUpper();
    if (c == "LS" || c == "LOWSHELF" || c == "LOW_SHELF")
        return BandType::LowShelf;
    if (c == "HS" || c == "HIGHSHELF" || c == "HIGH_SHELF")
        return BandType::HighShelf;
    return BandType::Peaking;
}

inline QJsonObject bandToJson(const Band &band) {
    QJsonObject object;
    object.insert("enabled", band.enabled);
    object.insert("type", bandTypeCode(band.type));
    object.insert("freq", band.freq);
    object.insert("gain", band.gain);
    object.insert("q", band.q);
    return object;
}

inline Band bandFromJson(const QJsonObject &object) {
    Band band;
    band.enabled = object.value("enabled").toBool(true);
    band.type = bandTypeFromCode(object.value("type").toString("PK"));
    band.freq = object.value("freq").toDouble(1000.0);
    band.gain = object.value("gain").toDouble(0.0);
    band.q = object.value("q").toDouble(1.0);
    return band;
}
