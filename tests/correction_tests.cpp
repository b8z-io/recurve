#include <QtTest>

#include "correction.h"
#include "dsp.h"
#include "room.h"
#include "timing.h"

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
    void followsSoundRoundARoom();
    void namesWhatItHeard();
    void saysWhenTheRoomIsWrong();
    void keepsARoomInsideItsWalls();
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

void CorrectionTests::followsSoundRoundARoom() {
    Room room;
    room.width = 4.0, room.length = 5.0, room.height = 2.5;
    room.speaker[0] = {1.0, 1.0, 1.0};
    room.seat = {1.0, 4.0, 1.0};
    const QVector<Path> paths = soundPaths(room, false);
    const auto over = [&](const QVector<int> &surfaces) -> const Path * {
        for (const Path &path : paths)
            if (path.surfaces == surfaces)
                return &path;
        return nullptr;
    };
    // Worked out by hand: 3 m direct, and 1 m from the left wall and the floor.
    for (const int surface : {0, 4}) {
        QVERIFY(over({surface}));
        QVERIFY(std::abs(over({surface})->extra - (std::sqrt(13.0) - 3.0)) < 1e-9);
        QVERIFY(std::abs(over({surface})->points[1].y - 2.5) < 1e-9);
    }
    QVERIFY(std::abs(over({3})->extra - 2.0) < 1e-9); // on to the back wall and back again
    QVERIFY(std::abs(over({2})->extra - 2.0) < 1e-9);
    QVERIFY(over({0, 1}) && over({1, 0}));
    QVERIFY(std::abs(over({0, 1})->extra - (std::sqrt(9.0 + 64.0) - 3.0)) < 1e-9);
    // Six walls once. Twice: twelve pairs of neighbours, one way round only, and
    // three pairs of opposites both ways. Nothing in line, or a way goes through an edge.
    Room odd = room;
    odd.speaker[1] = {2.9, 0.63, 1.17};
    odd.seat = {1.84, 3.71, 1.05};
    int count[2] = {0, 0};
    for (const Path &path : soundPaths(odd, true))
        ++count[path.off.size() - 1];
    QCOMPARE(count[0], 6);
    QCOMPARE(count[1], 18);

    // A low table catches what would have reached the floor.
    room.things = {{"table", false, {0.5, 2.0, 0.2}, 1.5, 1.0}};
    for (const Path &path : soundPaths(room, false))
        QVERIFY(path.surfaces != QVector<int>{4} || path.blocked);

    // A desk half way adds its own bounce, and hides nothing at ear height.
    room.things = {{"desk", false, {0.5, 2.0, 0.7}, 1.5, 1.0}};
    bool desk = false;
    for (const Path &path : soundPaths(room, false)) {
        if (path.surfaces == QVector<int>{6}) {
            desk = true;
            QVERIFY(std::abs(path.extra - (std::sqrt(9.36) - 3.0)) < 1e-9);
        }
        if (path.surfaces == QVector<int>{5})
            QVERIFY(!path.blocked);
    }
    QVERIFY(desk);
    QVERIFY(inTheWay(room, false).isEmpty());
    room.speaker[0].z = 0.3; // under the desk
    QCOMPARE(inTheWay(room, false), QStringList{"desk"});

    const QVector<Mode> modes = roomModes(room, 100.0);
    QVERIFY(std::abs(modes[0].freq - 34.3) < 1e-9);
    QVERIFY(std::abs(modes[1].freq - 42.875) < 1e-9);
    QVERIFY(modeAt(room, modes[1], {2.0, 0.0, 0.0}) < 1e-9);
    QVERIFY(modeAt(room, modes[1], {4.0, 0.0, 0.0}) > 0.999);
}

// Rooms played through the echo finder itself: every way of one and two bounces
// sounds, and the places are a little off what was typed.
void CorrectionTests::namesWhatItHeard() {
    std::mt19937 random(5);
    const auto any = [&](double from, double to) { return std::uniform_real_distribution<double>(from, to)(random); };
    int single = 0, right = 0, either = 0, stray = 0, strayNamed = 0;
    for (int round = 0; round < 120; ++round) {
        Room room;
        room.use = true;
        room.width = any(2.2, 5.0), room.length = any(2.5, 6.0), room.height = any(2.2, 2.7);
        room.speaker[0] = {any(0.4, room.width * 0.4), any(0.3, 0.8), any(0.6, 1.2)};
        room.speaker[1] = {any(room.width * 0.6, room.width - 0.4), any(0.3, 0.8), any(0.6, 1.2)};
        room.seat = {room.width / 2 + any(-0.2, 0.2), room.length * any(0.45, 0.75), any(1.0, 1.25)};
        Room real = room;
        for (Point *point : {&real.speaker[0], &real.seat})
            *point = {point->x + any(-0.02, 0.02), point->y + any(-0.02, 0.02), point->z + any(-0.02, 0.02)};
        QVector<float> impulse(kKeptLength, 0.0f);
        const auto sound = [&](double ms, double size) {
            const double at = kKeptBefore + ms * 48.0;
            const int whole = int(at);
            impulse[whole] += float(size * (1.0 - (at - whole)));
            impulse[whole + 1] += float(size * (at - whole));
        };
        sound(0.0, 1.0);
        const QVector<Path> ways = soundPaths(real, false);
        for (const Path &path : ways)
            sound(1000.0 * path.extra / kSoundSpeed, std::pow(10.0, path.db / 20.0) * std::pow(0.7, path.off.size()));
        const auto name = [&](const QVariantList &heard) {
            return explainPlace(room, {{"left", QVariantMap{{"echoes", heard}}}}, false, 0.0).value("left").toMap();
        };
        QVariantList heard;
        for (const Echo &echo : echoes(impulse, 48000))
            heard.append(QVariantMap{{"ms", echo.ms}, {"db", echo.db}});
        const QVariantMap side = name(heard);
        for (int i = 0; i < heard.size(); ++i) {
            // What it was: the nearest of the real ones, if that is one bounce.
            const double extra = heard[i].toMap().value("ms").toDouble() * kSoundSpeed / 1000.0;
            const Path *was = &ways.first();
            for (const Path &path : ways)
                was = std::abs(path.extra - extra) < std::abs(was->extra - extra) ? &path : was;
            if (was->off.size() > 1)
                continue;
            ++single;
            const QVariantMap said = side.value("echoes").toList()[i].toMap();
            const int path = said.value("path").toInt();
            const bool exact = path >= 0 && side.value("paths").toList()[path].toMap().value("name") == was->off.first();
            right += exact;
            either += exact || said.value("text").toString().contains(was->off.first());
        }
        // Something that was never entered.
        const QVariantMap said = name({QVariantMap{{"ms", any(1.0, 10.0)}, {"db", -8.0}}}).value("echoes").toList().first().toMap();
        ++stray;
        strayNamed += said.value("path").toInt() >= 0 && !said.value("title").toString().contains("perhaps");
    }
    qInfo("of %d single bounces %d named, %d named or offered; %d of %d strangers mistaken for a wall", single, right,
          either, strayNamed, stray);
    QVERIFY(single > 150);
    QVERIFY(right > 0.9 * single);
    QVERIFY(strayNamed < 0.3 * stray);

    // A boom between two walls, a dip from the floor, and an echo from nowhere.
    Room room;
    room.use = true;
    room.width = 3.0, room.length = 4.6, room.height = 2.4;
    room.speaker[0] = {0.6, 0.5, 1.0}, room.speaker[1] = {2.4, 0.5, 1.0}, room.seat = {1.0, 3.0, 1.1};
    double floor = 0.0;
    for (const Path &path : soundPaths(room, false))
        floor = path.surfaces == QVector<int>{4} ? path.extra : floor;
    const QVariantList hints{QVariantMap{{"number", "A"}, {"kind", "boom"}, {"freq", 57.0}, {"title", "Boom"}},
                             QVariantMap{{"number", "B"}, {"kind", "dip"}, {"freq", kSoundSpeed / 2 / floor}, {"title", "Dip"}}};
    const QVariantList nowhere{QVariantMap{{"ms", 24.0}, {"db", -6.0}}};
    const QVariantMap side = explainPlace(room, {{"leftShared", QVariantMap{{"hints", hints}, {"echoes", nowhere}}}}, false, 0.0)
                                 .value("left").toMap();
    const QVariantList causes = side.value("causes").toList();
    QCOMPARE(causes.size(), 2);
    QCOMPARE(causes[0].toMap().value("mode").toList(), (QVariantList{1, 0, 0}));
    QVERIFY(causes[0].toMap().value("text").toString().contains("3.00 m"));
    QVERIFY(causes[1].toMap().value("text").toString().contains("floor"));
    QCOMPARE(side.value("echoes").toList().first().toMap().value("path").toInt(), -1);
}

void CorrectionTests::saysWhenTheRoomIsWrong() {
    Room room;
    const auto notes = [&](double rightLater) {
        QString all;
        for (const QVariant &note : explainPlace(room, {}, true, rightLater).value("notes").toList())
            all += note.toMap().value("title").toString() + ". ";
        return all;
    };
    QVERIFY(notes(0.0).isEmpty()); // until the numbers are the user's own
    room.use = true;
    QVERIFY(notes(0.0).contains("fit"));
    QVERIFY(notes(0.6).contains("Check"));
    room.speaker[1].y -= 0.25;
    QVERIFY(notes(0.6).contains("fit"));
    QVERIFY(notes(-0.6).contains("Check"));
}

void CorrectionTests::keepsARoomInsideItsWalls() {
    Room room;
    room.use = true;
    room.width = 2.1;
    room.things = {{"desk", false, {0.2, 0.3, 0.74}, 1.5, 0.7}, {"screen", true, {0.4, 0.3, 0.9}, 0.8, 0.4}};
    room.speaker[1].x = 1.8;
    room.seat.x = 1.0;
    QCOMPARE(roomToJson(roomFromJson(roomToJson(room))), roomToJson(room));
    room.speaker[1].x = 9.0;
    room.things[0].across = 7.0;
    const Room held = roomFromJson(roomToJson(room));
    QVERIFY(held.speaker[1].x < 2.1);
    QVERIFY(held.things[0].corner.x + held.things[0].across <= 2.1 + 1e-9);
    // Nonsense is a room like any other.
    QVERIFY(!roomFromJson({{"width", -4}, {"seat", "here"}, {"things", 3}}).use);
    QVERIFY(!soundPaths(roomFromJson({{"width", 0}, {"length", 1e9}}), true).isEmpty());
}

QTEST_GUILESS_MAIN(CorrectionTests)

#include "correction_tests.moc"
