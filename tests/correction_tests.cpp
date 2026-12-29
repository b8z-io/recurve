#include <QtTest>

#include "correction.h"
#include "dsp.h"

#include <cmath>
#include <random>

namespace {

Band band(BandType type, double freq, double gain, double q) { return {true, type, freq, gain, q}; }

// A room whose curve is known, without playing anything.
Response room(const QVector<Band> &shape, double clear = 40.0) {
    Response response;
    for (int i = 0; i <= 239; ++i) {
        const double freq = 20.0 * std::pow(2.0, i / 24.0);
        response.append({freq, -45.0 + responseDb(shape, 0.0, false, 48000.0, freq), clear});
    }
    return response;
}

// Largest distance from the target after correcting, in one range.
double worstMiss(const Response &measured, const Correction &correction, const Target &target,
                 double from, double to) {
    double worst = 0.0;
    for (const ResponsePoint &point : measured) {
        if (point.freq < from || point.freq > to)
            continue;
        const double after = point.db + responseDb(correction.bands, 0.0, false, 48000.0, point.freq);
        worst = std::max(worst, std::abs(after - correction.levelDb - targetDb(target, point.freq)));
    }
    return worst;
}

const Target kFlat{Target::Shape::Flat, 0.0};

} // namespace

class CorrectionTests : public QObject {
    Q_OBJECT

private slots:
    void readsAUmikFile();
    void readsDaytonFiles();
    void refusesOtherFiles();
    void takesTheMicrophoneOut();
    void flattensRoomPeaks();
    void followsTheHarmanTarget();
    void neverCutsTheTreble();
    void addsTrebleWhenAsked();
    void leavesNullsAlone();
    void doesNotBoostBelowTheSpeakers();
    void refusesNoisyBass();
    void toleratesNoiseAtTheVeryBottom();
    void usesNoNarrowBandsHigherUp();
    void averagesPositions();
    void hearsAQuietSweepOverRumble();
};

void CorrectionTests::readsAUmikFile() {
    const MicCalibration calibration = parseMicCalibration(
        "\"Sens Factor =1.912dB, SERNO: 1234567\"\r\n10.0\t-3.0\r\n20.0\t-1.0\r\n40\t0\r\n1000\t0.0\r\n"
        "10000\t2.0\r\n20000\t0.5\r\n");
    QVERIFY2(calibration.ok, qPrintable(calibration.error));
    QCOMPARE(calibration.serial, QString("1234567"));
    QCOMPARE(calibration.points.size(), 6);
    QCOMPARE(calibration.at(5), -3.0);
    QCOMPARE(calibration.at(10000), 2.0);
    QVERIFY(std::abs(calibration.at(std::sqrt(200.0)) + 2.0) < 1e-9);
    QCOMPARE(calibration.at(24000), 0.5);
}

// Sensitivity first, in either of two ways, and a phase column.
void CorrectionTests::readsDaytonFiles() {
    for (const char *first : {"*1000Hz\t-41.2\r\n", "1000\t-41.2\r\n", "Sens 12.5\r\n"}) {
        const MicCalibration calibration = parseMicCalibration(
            QString(first) + "20.00\t-1.5\t0.0\r\n100\t0.0\t0\r\n1000\t0.0\t0\r\n10000\t1.5\t0\r\n20000\t-2.0\t0\r\n");
        QVERIFY2(calibration.ok, qPrintable(calibration.error));
        QCOMPARE(calibration.points.size(), 5);
        QCOMPARE(calibration.at(20), -1.5);
        QCOMPARE(calibration.at(1000), 0.0);
    }
}

void CorrectionTests::refusesOtherFiles() {
    QVERIFY(!parseMicCalibration("hello").ok);
    QVERIFY(!parseMicCalibration("").ok);
    QVERIFY(!parseMicCalibration("Filter 1: ON PK Fc 66 Hz Gain -8 dB Q 9").ok);
    QVERIFY(!parseMicCalibration("100 1\n90 1\n80 1\n70 1\n60 1\n").ok);
}

void CorrectionTests::takesTheMicrophoneOut() {
    SweepResult sweep;
    sweep.impulse.fill(0.0f, 131072);
    sweep.peakIndex = 4800;
    sweep.impulse[4800] = 1.0f;
    const MicCalibration calibration = parseMicCalibration("10 -3\n100 0\n1000 0\n10000 3\n20000 1\n");
    for (const ResponsePoint &point : measuredResponse(sweep, 48000, calibration))
        QVERIFY(std::abs(point.db + calibration.at(point.freq)) < 0.01);
}

void CorrectionTests::flattensRoomPeaks() {
    const Response measured = room({band(BandType::Peaking, 45, 9, 5), band(BandType::Peaking, 120, 6, 4),
                                    band(BandType::Peaking, 210, -4, 1)});
    CorrectionSettings settings;
    settings.target = kFlat;
    const Correction correction = correctRoom(measured, settings);
    QVERIFY2(correction.ok, qPrintable(correction.error));
    const double worst = worstMiss(measured, correction, kFlat, 20, 400);
    qInfo("%d bands, worst miss %.2f dB", int(correction.bands.size()), worst);
    QVERIFY(worst < 1.5);
    QVERIFY(correction.bands.size() <= settings.maxBands);
}

void CorrectionTests::followsTheHarmanTarget() {
    const Response measured = room({band(BandType::Peaking, 45, 9, 5), band(BandType::Peaking, 120, 6, 4)});
    CorrectionSettings settings;
    settings.maxBoostDb = 8.0;
    const Correction correction = correctRoom(measured, settings);
    QVERIFY2(correction.ok, qPrintable(correction.error));
    const double worst = worstMiss(measured, correction, settings.target, 20, 380);
    qInfo("%d bands, worst miss %.2f dB, preamp %.1f", int(correction.bands.size()), worst, correction.preamp);
    QVERIFY(worst < 1.5);
    for (double freq = 20; freq < 20000; freq *= 1.02)
        QVERIFY(responseDb(correction.bands, correction.preamp, false, 48000.0, freq) < 0.05);
}

void CorrectionTests::neverCutsTheTreble() {
    // Bright speakers: 8 dB up at the top, which a target alone would cut.
    const Response measured = room({band(BandType::HighShelf, 5000, 8, kShelfQ),
                                    band(BandType::Peaking, 60, 8, 4)});
    for (const Target &target : {kFlat, Target{}}) {
        CorrectionSettings settings;
        settings.target = target;
        const Correction correction = correctRoom(measured, settings);
        QVERIFY(correction.ok);
        for (double freq = 2000; freq < 20000; freq *= 1.05) {
            const double change = responseDb(correction.bands, 0.0, false, 48000.0, freq);
            QVERIFY2(change > -0.3, qPrintable(QString("%1 dB at %2 Hz").arg(change).arg(freq)));
        }
    }
}

void CorrectionTests::addsTrebleWhenAsked() {
    CorrectionSettings settings;
    settings.target = kFlat;
    settings.trebleDb = 4.0;
    const Correction correction = correctRoom(room({}), settings);
    QVERIFY(correction.ok);
    QCOMPARE(correction.bands.size(), 1);
    QVERIFY(std::abs(responseDb(correction.bands, 0.0, false, 48000.0, 16000) - 4.0) < 0.3);
    QVERIFY(correction.preamp <= -3.9);
}

void CorrectionTests::leavesNullsAlone() {
    const Response measured = room({band(BandType::Peaking, 80, -20, 8)});
    CorrectionSettings settings;
    settings.target = kFlat;
    const Correction correction = correctRoom(measured, settings);
    QVERIFY(correction.ok);
    QVERIFY(responseDb(correction.bands, 0.0, false, 48000.0, 80) < 3.5);
}

void CorrectionTests::doesNotBoostBelowTheSpeakers() {
    // Small speakers: 24 dB down at the bottom.
    const Response measured = room({band(BandType::LowShelf, 55, -24, kShelfQ)});
    const Correction correction = correctRoom(measured, {});
    QVERIFY(correction.ok);
    QVERIFY(correction.lowestHz > 30 && correction.lowestHz < 90);
    QVERIFY(responseDb(correction.bands, 0.0, false, 48000.0, 25) < 1.5);
}

void CorrectionTests::refusesNoisyBass() {
    Response measured = room({});
    for (ResponsePoint &point : measured) {
        if (point.freq < 150)
            point.clearDb = 3.0;
    }
    QVERIFY(correctRoom(measured, {}).error.contains("bass"));
    QVERIFY(!correctRoom(room({}, 0.0), {}).ok);
    QVERIFY(!correctRoom({}, {}).ok);
}

void CorrectionTests::toleratesNoiseAtTheVeryBottom() {
    Response measured = room({band(BandType::Peaking, 60, 8, 4)});
    for (ResponsePoint &point : measured) {
        if (point.freq < 28) {
            point.clearDb = 1.0;
            point.db -= 6.0;
        }
    }
    const Correction correction = correctRoom(measured, {});
    QVERIFY2(correction.ok, qPrintable(correction.error));
    QVERIFY(correction.lowestHz > 25 && correction.lowestHz < 29);
}

void CorrectionTests::usesNoNarrowBandsHigherUp() {
    const Response measured = room({band(BandType::Peaking, 350, 8, 12), band(BandType::Peaking, 45, 8, 7)});
    const Correction correction = correctRoom(measured, {});
    QVERIFY(correction.ok);
    for (const Band &fitted : correction.bands)
        QVERIFY(fitted.freq < 200 || fitted.q <= 5.3);
}

void CorrectionTests::averagesPositions() {
    Response a = room({}), b = a;
    for (ResponsePoint &point : b)
        point.db += 10.0 * std::log10(3.0);
    b[5].clearDb = 12.0;
    a[5].clearDb = 12.0;
    const Response average = averageResponses({a, b});
    QVERIFY(std::abs(average[100].db - a[100].db - 10.0 * std::log10(2.0)) < 1e-9);
    QVERIFY(std::abs(average[5].clearDb - 12.0) < 1e-9);
    QVERIFY(std::abs(average[100].clearDb - 40.0) < 1e-9);
    QVERIFY(averageResponses({}).isEmpty());
}

void CorrectionTests::hearsAQuietSweepOverRumble() {
    // Rumble as loud as the sweep, all of it below 30 Hz.
    SweepSpec spec;
    const QVector<float> sweep = makeSweep(spec);
    const int lead = 24000;
    QVector<float> recording(lead + sweep.size() + 96000);
    std::mt19937 random(1);
    std::normal_distribution<double> white(0.0, 1.0);
    double slow = 0.0;
    for (float &value : recording) {
        slow += (white(random) - slow) * 0.002;
        value = float(slow * 0.005);
    }
    for (int i = 0; i < sweep.size(); ++i)
        recording[lead + i] += 0.001f * sweep[i];
    const SweepResult result = analyseSweep(recording, lead, spec);
    QVERIFY(result.snrDb() < 10.0);
    QVERIFY2(result.ok, qPrintable(result.error));
    QVERIFY(result.clearDb > 10.0);
}

QTEST_GUILESS_MAIN(CorrectionTests)

#include "correction_tests.moc"
