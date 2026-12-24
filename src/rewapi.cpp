#include "rewapi.h"

#include "dsp.h"

#include <QCoreApplication>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace {

QString translated(const char *text) {
    return QCoreApplication::translate("RewApi", text);
}

// Roughly the area a filter covers on a log-frequency plot. A shelf holds its
// gain all the way to the edge, so it always outranks a peak of similar gain.
double weight(const Band &band) {
    return std::abs(band.gain) * (band.type == BandType::Peaking ? 1.0 / band.q : 10.0);
}

} // namespace

QVector<RewMeasurement> measurementsFromJson(const QJsonObject &object) {
    QStringList keys = object.keys();
    std::sort(keys.begin(), keys.end(),
              [](const QString &a, const QString &b) { return a.toInt() < b.toInt(); });

    QVector<RewMeasurement> measurements;
    for (const QString &key : std::as_const(keys)) {
        const QJsonObject entry = object.value(key).toObject();
        RewMeasurement measurement;
        measurement.uuid = entry.value("uuid").toString();
        measurement.title = entry.value("title").toString();
        measurement.date = entry.value("date").toString();
        if (!measurement.uuid.isEmpty())
            measurements.append(measurement);
    }
    return measurements;
}

RewResult bandsFromRewFilters(const QJsonArray &filters, int maxBands) {
    RewResult result;
    QStringList skipped;

    for (const auto &value : filters) {
        const QJsonObject filter = value.toObject();
        const QString type = filter.value("type").toString();
        if (type.isEmpty() || type == "None" || !filter.value("enabled").toBool())
            continue;

        Band band;
        band.enabled = true;
        if (type == "PK")
            band.type = BandType::Peaking;
        else if (type == "LS" || type == "LS Q")
            band.type = BandType::LowShelf;
        else if (type == "HS" || type == "HS Q")
            band.type = BandType::HighShelf;
        else {
            ++result.unsupported;
            if (!skipped.contains(type))
                skipped.append(type);
            continue;
        }

        band.freq = filter.value("frequency").toDouble();
        band.gain = filter.value("gaindB").toDouble();
        // Plain LS and HS come without a Q; REW runs those at slope 1.
        band.q = filter.value("q").toDouble(kShelfQ);
        if (Band::qFuzzyZero(band.gain))
            continue;
        if (band.freq <= 0.0 || band.q <= 0.0) {
            ++result.unsupported;
            skipped.append(type);
            continue;
        }
        result.bands.append(band);
    }

    if (result.unsupported > 0) {
        result.warnings.append(translated("Skipped %1 filter(s) Recurve cannot run: %2.")
                                   .arg(result.unsupported)
                                   .arg(skipped.join(", ")));
    }

    if (result.bands.isEmpty()) {
        result.error = result.unsupported > 0
            ? result.warnings.first()
            : translated("That measurement has no EQ filters yet. In REW open EQ and run Match target.");
        return result;
    }

    if (result.bands.size() > maxBands) {
        const int total = result.bands.size();
        QVector<int> order(total);
        std::iota(order.begin(), order.end(), 0);
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
            return weight(result.bands[a]) > weight(result.bands[b]);
        });
        order.resize(maxBands);
        std::sort(order.begin(), order.end());
        QVector<Band> kept;
        for (int index : std::as_const(order))
            kept.append(result.bands[index]);
        result.bands = kept;
        result.warnings.append(translated("Kept the %1 strongest of %2 filters.").arg(maxBands).arg(total));
    }

    result.preamp = safePreamp(result.bands);
    result.hasPreamp = true;
    result.ok = true;
    return result;
}

double safePreamp(const QVector<Band> &bands, double sampleRate) {
    double peak = 0.0;
    const auto consider = [&](double freq) {
        peak = std::max(peak, responseDb(bands, 0.0, false, sampleRate, freq));
    };
    for (int i = 0; i <= 480; ++i)
        consider(20.0 * std::pow(1000.0, i / 480.0));
    // A narrow boost can sit between two grid points.
    for (const Band &band : bands)
        consider(band.freq);
    return peak < 0.05 ? 0.0 : -std::ceil(peak * 10.0) / 10.0;
}

QByteArray encodeRewFloats(const QVector<float> &values) {
    QByteArray raw(values.size() * qsizetype(sizeof(float)), Qt::Uninitialized);
    qToBigEndian<float>(values.constData(), values.size(), raw.data());
    return raw.toBase64();
}

QVector<float> decodeRewFloats(const QByteArray &base64) {
    const QByteArray raw = QByteArray::fromBase64(base64);
    QVector<float> values(raw.size() / qsizetype(sizeof(float)));
    qFromBigEndian<float>(raw.constData(), values.size(), values.data());
    return values;
}
