#include "analysis.h"

#include "dsp.h"
#include "sweep.h"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>
#include <complex>

namespace {

QString tr(const char *text) { return QCoreApplication::translate("Analysis", text); }

QString hertz(double freq) {
    return freq >= 1000.0 ? tr("%1 kHz").arg(freq / 1000.0, 0, 'f', 1) : tr("%1 Hz").arg(qRound(freq));
}
QString decibels(double db) { return (db > 0 ? "+" : "") + QString::number(db, 'f', 1) + " dB"; }

// How much the microphone positions disagree here, in dB.
double disagreement(const QVector<Response> &positions, int at) {
    double sum = 0.0, squares = 0.0;
    for (const Response &one : positions) {
        sum += one[at].db;
        squares += one[at].db * one[at].db;
    }
    const double count = double(positions.size());
    return count < 2 ? 0.0 : std::sqrt(std::max(0.0, squares / count - sum * sum / count / count));
}

double mean(const Response &response, double from, double to) {
    double sum = 0.0;
    int count = 0;
    for (const ResponsePoint &point : response) {
        if (point.freq >= from && point.freq <= to) {
            sum += point.db;
            ++count;
        }
    }
    return count ? sum / count : 0.0;
}

} // namespace

double ringing(const QVector<float> &impulse, double freq, int rate) {
    if (impulse.isEmpty())
        return 0.0;
    size_t size = 1;
    while (size < size_t(impulse.size()) * 2)
        size <<= 1;
    std::vector<std::complex<double>> x(size);
    for (qsizetype i = 0; i < impulse.size(); ++i)
        x[size_t(i)] = impulse[i];
    transform(x, false);
    for (size_t i = 0; i < size; ++i) {
        const double away = i > 0 && i < size / 2 ? std::log2(double(i) * rate / double(size) / freq) / 0.33 : 9.0;
        x[i] *= std::abs(away) < 1.0 ? 1.0 + std::cos(M_PI * away) : 0.0;
    }
    transform(x, true);
    // Energy still to come, and how fast that falls from -5 to -20 dB.
    std::vector<double> left(size_t(impulse.size()) + 1, 0.0);
    for (size_t i = size_t(impulse.size()); i-- > 0;)
        left[i] = left[i + 1] + std::norm(x[i]);
    int at5 = -1, at20 = -1;
    for (int i = 0; i < impulse.size() && at20 < 0; ++i) {
        const double db = 10.0 * std::log10(std::max(left[size_t(i)] / left[0], 1e-12));
        if (at5 < 0 && db < -5.0)
            at5 = i;
        if (db < -20.0)
            at20 = i;
    }
    return at20 < 0 ? 0.0 : 4.0 * 1000.0 * (at20 - at5) / rate;
}

QVariantList explainRoom(const Heard &heard, int rate) {
    const Response &room = heard.average;
    if (room.isEmpty() || !heard.correction.ok)
        return {};
    const double level = heard.correction.levelDb;
    struct Mark { double freq, db, weight; QString kind, title, text; };
    QVector<Mark> marks;
    const auto above = [&](int i) { return room[i].db - level - targetDb(heard.target, room[i].freq); };

    for (int i = 6; i + 6 < room.size() && room[i].freq < 500.0; ++i) {
        if (room[i].freq < heard.correction.lowestHz)
            continue;
        bool top = true, bottom = true;
        double around = 0.0;
        for (int k = -6; k <= 6; ++k) {
            top = top && room[i + k].db <= room[i].db;
            bottom = bottom && room[i + k].db >= room[i].db;
        }
        for (int k = -12; k <= 12; ++k)
            around += room[std::clamp(i + k, 0, int(room.size()) - 1)].db / 25.0;
        const double over = above(i);
        if (top && over > 3.5) {
            const double rings = ringing(heard.impulse, room[i].freq, rate);
            QString text = tr("%1 louder than the target.").arg(decibels(over));
            if (rings > 0.0)
                text += " " + tr("The note takes about %1 ms to die away.").arg(qRound(rings / 10.0) * 10);
            text += " " + (room[i].freq < 200.0 ? tr("The room holds on to it. EQ handles this well.")
                                                : tr("Probably a surface close by adding to the speaker."));
            marks.append({room[i].freq, room[i].db - level, over, "boom", tr("Boom at %1").arg(hertz(room[i].freq)), text});
        } else if (bottom && over < -4.0 && room[i].db < around - 3.0) {
            const double differs = disagreement(heard.positions, i);
            marks.append({room[i].freq, room[i].db - level, -over, "dip", tr("Dip at %1").arg(hertz(room[i].freq)),
                          differs > 3.0
                              ? tr("An echo cancels the sound here, and it changes as the microphone moves. "
                                   "EQ cannot fill it, so at most the broad part around it is lifted.")
                              : tr("Nearly the same at every position, so moving the speaker or the seat changes it "
                                   "and EQ mostly cannot. Only the broad part is filled.")});
        }
    }
    if (heard.correction.lowestHz > 22.0)
        marks.append({heard.correction.lowestHz, -10.0, 4.0, "limit",
                      tr("Bass ends near %1").arg(hertz(heard.correction.lowestHz)),
                      tr("Nothing is boosted below this. It would only strain the speaker.")});
    if (!heard.speaker.isEmpty()) {
        const double middle = mean(heard.speaker, 500.0, 5000.0);
        int hump = -1;
        for (int i = 6; i + 6 < heard.speaker.size(); ++i) {
            const double freq = heard.speaker[i].freq;
            if (freq > 600.0 && freq < 12000.0 && (hump < 0 || heard.speaker[i].db > heard.speaker[hump].db))
                hump = i;
        }
        if (hump >= 0 && heard.speaker[hump].db - middle > 1.5)
            marks.append({heard.speaker[hump].freq, room[hump].db - level, 6.0, "speaker",
                          tr("The speaker is loud at %1").arg(hertz(heard.speaker[hump].freq)),
                          tr("%1 up close, so this is the driver or the cabinet and not the room.")
                                  .arg(decibels(heard.speaker[hump].db - middle))
                              + (heard.speaker[hump].freq > 1500.0 && heard.speaker[hump].freq < 6500.0
                                     ? " " + tr("This is where harshness lives.") : QString())
                              + (heard.speakerCorrected ? QString() : " " + tr("Set Range to Full to correct it."))});
    } else {
        const double forward = mean(room, 2000.0, 5000.0) - mean(room, 500.0, 1500.0);
        if (forward > 1.0)
            marks.append({3200.0, mean(room, 2000.0, 5000.0) - level, 5.0, "speaker", tr("Forward around 3 kHz"),
                          tr("%1 against the midrange, which can sound harsh. Measure each speaker up close to "
                             "correct it, or use Soften.").arg(decibels(forward))});
    }
    // The ones that matter most, then in order.
    std::sort(marks.begin(), marks.end(), [](const Mark &a, const Mark &b) { return a.weight > b.weight; });
    marks = marks.mid(0, 8);
    std::sort(marks.begin(), marks.end(), [](const Mark &a, const Mark &b) { return a.freq < b.freq; });
    QVariantList list;
    for (const Mark &mark : std::as_const(marks))
        list.append(QVariantMap{{"number", QString(QChar(char16_t(u'A' + list.size())))}, {"freq", mark.freq},
                                {"db", mark.db}, {"kind", mark.kind}, {"title", mark.title}, {"text", mark.text}});
    return list;
}

QVariantList explainBands(const Heard &heard, const CorrectionSettings &settings) {
    QVariantList list;
    int number = 0;
    const int own = int(heard.correction.bands.size()) - (settings.softenDb > 0.0) - (settings.trebleDb > 0.0);
    for (const Band &band : heard.correction.bands) {
        const bool speaker = heard.speakerCorrected && band.freq > 400.0;
        QString why;
        if (number >= own)
            why = band.type == BandType::HighShelf ? tr("Your Treble setting") : tr("Your Soften setting");
        else if (speaker)
            why = band.gain < 0 ? tr("Evens out the speaker: too loud here") : tr("Evens out the speaker: too quiet here");
        else if (band.gain < 0)
            why = band.freq < 200.0 ? tr("Tames a room boom")
                                    : tr("Clears build-up from surfaces close by");
        else if (targetDb(heard.target, band.freq) > 1.0)
            why = tr("Adds the bass the target asks for");
        else
            why = band.q > 2.0 ? tr("Evens out what the filters beside it leave") : tr("Fills a broad dip");
        ++number;
        list.append(QVariantMap{{"number", QString::number(number)}, {"freq", band.freq}, {"gain", band.gain},
                                {"q", band.q}, {"type", bandTypeCode(band.type)},
                                {"title", hertz(band.freq) + "  " + decibels(band.gain)}, {"text", why}});
    }
    return list;
}
