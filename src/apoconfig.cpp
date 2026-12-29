#include "apoconfig.h"

#include <algorithm>
#include <cmath>

namespace {

// Never three decimals: Equalizer APO reads "4.000" as four thousand, because
// REW writes thousands that way.
QByteArray number(double value, int decimals = 2) { return QByteArray::number(value, 'f', decimals); }

QByteArray filters(const QVector<Band> &bands) {
    QByteArray text;
    for (const Band &band : bands) {
        if (band.flat())
            continue;
        // The C forms take the centre frequency and Q, as Recurve means them.
        const char *type = band.type == BandType::LowShelf    ? "LSC"
                           : band.type == BandType::HighShelf ? "HSC"
                                                              : "PK";
        text += QByteArray("Filter: ON ") + type + " Fc " + number(band.freq) + " Hz Gain " + number(band.gain)
                + " dB Q " + number(band.q, 4) + "\r\n";
    }
    return text;
}

QByteArray preampLine(double preamp) {
    return std::abs(preamp) < 0.005 ? QByteArray() : "Preamp: " + number(preamp) + " dB\r\n";
}

// The lines that do something, without spaces around them.
QList<QByteArray> commands(const QByteArray &config) {
    QByteArray text = config;
    if (text.startsWith("\xEF\xBB\xBF"))
        text.remove(0, 3);
    QList<QByteArray> lines;
    for (const QByteArray &raw : text.split('\n')) {
        const QByteArray line = raw.trimmed();
        if (!line.isEmpty() && !line.startsWith('#') && line.contains(':'))
            lines.append(line);
    }
    return lines;
}

bool isInclude(const QByteArray &line) {
    const int colon = line.indexOf(':');
    return line.left(colon).trimmed() == "Include"
           && line.mid(colon + 1).trimmed().compare(kApoFile, Qt::CaseInsensitive) == 0;
}

} // namespace

QByteArray apoFilterFile(const QByteArray &name, int rate, bool right) {
    return name + "-" + QByteArray::number(rate) + (right ? "-right.wav" : "-left.wav");
}

QByteArray wavFile(const QVector<float> &samples, int rate) {
    QByteArray wav = "RIFF";
    const auto little = [&](quint32 value, int bytes) {
        for (int i = 0; i < bytes; ++i)
            wav.append(char(value >> (8 * i)));
    };
    const quint32 bytes = quint32(samples.size()) * 4;
    little(36 + bytes, 4);
    wav += "WAVEfmt ";
    little(16, 4);
    little(3, 2); // float
    little(1, 2);
    little(quint32(rate), 4);
    little(quint32(rate) * 4, 4);
    little(4, 2);
    little(32, 2);
    wav += "data";
    little(bytes, 4);
    wav.append(reinterpret_cast<const char *>(samples.constData()), qsizetype(bytes));
    return wav;
}

QByteArray apoCurve(const QVector<Band> &left, const QVector<Band> &right, double preamp, const Timing &timing,
                    const QByteArray &name) {
    QByteArray text = "# Written by Recurve. Changes made here are overwritten.\r\nChannel: all\r\n";
    text += preampLine(preamp);
    if (left == right && timing.none())
        return text + filters(left);
    const auto delay = [](double ms) {
        return ms < 0.012 ? QByteArray() : "Delay: " + number(ms) + " ms\r\n";
    };
    text += "Channel: L\r\n" + preampLine(timing.leftTrimDb) + delay(timing.leftDelayMs) + filters(left);
    text += "Channel: R\r\n" + preampLine(timing.rightTrimDb) + delay(timing.rightDelayMs) + filters(right);
    if (timing.phase() && !name.isEmpty()) {
        for (const int rate : kApoRates) {
            text += "If: sampleRate == " + QByteArray::number(rate) + "\r\n";
            text += "Channel: L\r\nConvolution: " + apoFilterFile(name, rate, false) + "\r\n";
            text += "Channel: R\r\nConvolution: " + apoFilterFile(name, rate, true) + "\r\n";
            text += "EndIf:\r\n";
        }
        text += "Channel: all\r\n";
    }
    return text;
}

ApoConfig apoConfigKind(const QByteArray &config) {
    const QList<QByteArray> lines = commands(config);
    if (std::any_of(lines.begin(), lines.end(), isInclude))
        return ApoConfig::Ours;
    if (lines.isEmpty())
        return ApoConfig::Fresh;
    // The installer's config.txt: a preamp, a sample file and a flat graph.
    if (lines.size() > 3)
        return ApoConfig::Theirs;
    for (const QByteArray &line : lines) {
        const bool sample = line == "Preamp: -6 dB" || line == "Include: example.txt"
                            || line
                                   == "GraphicEQ: 25 0; 40 0; 63 0; 100 0; 160 0; 250 0; 400 0; 630 0; 1000 0; "
                                      "1600 0; 2500 0; 4000 0; 6300 0; 10000 0; 16000 0";
        if (!sample)
            return ApoConfig::Theirs;
    }
    return ApoConfig::Fresh;
}

QByteArray apoOnlyRecurve() { return QByteArray("Include: ") + kApoFile + "\r\n"; }

QByteArray apoWithRecurve(const QByteArray &config) {
    if (apoConfigKind(config) == ApoConfig::Ours)
        return config;
    // First, so no Channel or Device line of theirs narrows it.
    const bool mark = config.startsWith("\xEF\xBB\xBF");
    return (mark ? config.left(3) : QByteArray()) + apoOnlyRecurve() + config.mid(mark ? 3 : 0);
}
