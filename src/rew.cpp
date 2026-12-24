#include "rew.h"

#include <QRegularExpression>
#include <cmath>

namespace {

QStringList lines(const QString &text) {
    QString normalised = text;
    normalised.replace("\r\n", "\n");
    normalised.replace('\r', '\n');
    return normalised.split('\n');
}

// "1,000.5" -> "1000.5"; REW itself never adds separators, but edited files do.
double number(const QString &raw) {
    QString value = raw;
    value.remove(',');
    bool ok = false;
    const double parsed = value.toDouble(&ok);
    return ok ? parsed : 0.0;
}

} // namespace

double slopeToQ(double slope, double gainDb) {
    if (slope <= 0.0)
        return 1.0;
    const double A = std::pow(10.0, gainDb / 40.0);
    const double inside = (A + 1.0 / A) * (1.0 / slope - 1.0) + 2.0;
    if (inside <= 0.0)
        return 1.0;
    return 1.0 / std::sqrt(inside);
}

RewResult parseRewText(const QString &text) {
    RewResult result;

    static const QRegularExpression filterLine(
        QStringLiteral(R"(^\s*Filter\s*(\d+)\s*:\s*(ON|OFF)\s+([A-Za-z]+)\s*(.*)$)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression freqPattern(QStringLiteral(R"(Fc\s+([\d.,]+)\s*(?:Hz)?)"),
                                                QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression gainPattern(QStringLiteral(R"(Gain\s+(-?[\d.,]+)\s*(?:dB)?)"),
                                                QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression qPattern(QStringLiteral(R"(\bQ\s+([\d.,]+))"),
                                             QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression sPattern(QStringLiteral(R"(\bS\s+([\d.,]+))"),
                                             QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression preampPattern(QStringLiteral(R"(^\s*Preamp\s*:\s*(-?[\d.,]+)\s*dB)"),
                                                  QRegularExpression::CaseInsensitiveOption);
    // A filter chain config line, which is handy when someone pastes the
    // equalizer section of a PipeWire or EasyEffects profile.
    static const QRegularExpression chainPattern(
        QStringLiteral(R"(type\s*=\s*["']?(bq_[a-z]+|PK|LS|HS)["']?[^\n]*?freq\s*=\s*([\d.,]+)[^\n]*?q\s*=\s*([\d.,]+)[^\n]*?gain\s*=\s*(-?[\d.,]+))"),
        QRegularExpression::CaseInsensitiveOption);

    for (const auto &line : lines(text)) {
        const auto preamp = preampPattern.match(line);
        if (preamp.hasMatch()) {
            result.preamp = number(preamp.captured(1));
            result.hasPreamp = true;
            continue;
        }

        const auto match = filterLine.match(line);
        if (!match.hasMatch()) {
            const auto chain = chainPattern.match(line);
            if (chain.hasMatch()) {
                Band band;
                const QString type = chain.captured(1).toLower();
                if (type.contains("low") && type.contains("shelf"))
                    band.type = BandType::LowShelf;
                else if (type.contains("high") && type.contains("shelf"))
                    band.type = BandType::HighShelf;
                else
                    band.type = bandTypeFromCode(chain.captured(1));
                band.freq = number(chain.captured(2));
                band.q = number(chain.captured(3));
                band.gain = number(chain.captured(4));
                band.enabled = band.freq > 0 && band.q > 0;
                if (band.enabled)
                    result.bands.append(band);
                continue;
            }
            continue;
        }

        Band band;
        band.enabled = match.captured(2).compare("ON", Qt::CaseInsensitive) == 0;

        const QString type = match.captured(3).trimmed().toUpper();
        if (type == "PK" || type == "PEAK" || type == "PEAKING" || type == "BELL")
            band.type = BandType::Peaking;
        else if (type == "LS" || type == "LOWSHELF" || type == "LOW_SHELF" || type == "LSHELF")
            band.type = BandType::LowShelf;
        else if (type == "HS" || type == "HIGHSHELF" || type == "HIGH_SHELF" || type == "HSHELF")
            band.type = BandType::HighShelf;
        else if (type == "NONE")
            band.enabled = false;
        else {
            // Room correction rarely uses these, and the sink has no node for
            // them, so say so rather than silently dropping the line.
            ++result.unsupported;
            result.warnings.append(QStringLiteral("Unsupported filter type %1").arg(type));
            continue;
        }

        const QString rest = match.captured(4);
        band.freq = number(freqPattern.match(rest).captured(1));
        band.gain = number(gainPattern.match(rest).captured(1));

        const auto qMatch = qPattern.match(rest);
        const auto sMatch = sPattern.match(rest);
        if (qMatch.hasMatch())
            band.q = number(qMatch.captured(1));
        else if (sMatch.hasMatch())
            band.q = slopeToQ(number(sMatch.captured(1)), band.gain);
        else
            band.q = band.type == BandType::Peaking ? 1.0 : kShelfQ;

        if (band.freq <= 0) {
            ++result.unsupported;
            result.warnings.append(QStringLiteral("Filter %1 has no frequency").arg(match.captured(1)));
            continue;
        }
        result.bands.append(band);
    }

    if (result.bands.isEmpty()) {
        result.error = QStringLiteral("No parametric filters found. In REW use "
                                      "\"Export filter settings as text\" and pick this file.");
        return result;
    }
    if (result.unsupported > 0)
        result.warnings.prepend(QStringLiteral("%1 filter(s) skipped").arg(result.unsupported));

    result.ok = true;
    return result;
}
