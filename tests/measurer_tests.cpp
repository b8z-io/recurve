// The Measure panel's work from end to end, in a simulated room where the left
// and the right speaker sound different and one microphone hears both.
#include <QtTest>

#include <complex>

#include <cmath>

#include "dsp.h"
#include "measurer.h"
#include "pretend_room.h"
#include "simulated_pipewire.h"

namespace {

// Left has a peak at 60 Hz, right one at 180 Hz.
const char *kStereoRoom = R"conf(
    { name = libpipewire-module-filter-chain args = {
        node.description = "stereo room" media.name = "stereo room"
        filter.graph = {
          nodes = [
            { type = builtin name = left label = bq_peaking control = { "Freq" = 60.0 "Q" = 4.0 "Gain" = 9.0 } }
            { type = builtin name = right label = bq_peaking control = { "Freq" = 180.0 "Q" = 4.0 "Gain" = 12.0 } }
            { type = builtin name = air label = mixer control = { "Gain 1" = 0.1 "Gain 2" = 0.1 } }
          ]
          links = [ { output = "left:Out" input = "air:In 1" } { output = "right:Out" input = "air:In 2" } ]
          inputs = [ "left:In" "right:In" ]
          outputs = [ "air:Out" ]
        }
        capture.props = { node.name = "stereo.sink" media.class = Audio/Sink
                          audio.channels = 2 audio.position = [ FL FR ] }
        playback.props = { node.name = "stereo.mic" media.class = Audio/Source
                           audio.channels = 1 audio.position = [ MONO ] }
    } }
)conf";

SweepResult impulse(float size) {
    SweepResult sweep;
    sweep.ok = true;
    sweep.impulse.fill(0.0f, 131072);
    sweep.peakIndex = 4800;
    sweep.impulse[4800] = size;
    sweep.noiseOffset = 52800;
    return sweep;
}

double at(const QVariantMap &result, const char *curve, double freq, const char *speaker = "left") {
    const QVariantMap curves = result.value("curves").toMap();
    const QVariantMap side = curves.value(curves.contains(speaker) ? speaker : "both").toMap();
    return side.value(curve).toList().value(qRound(24 * std::log2(freq / 20.0))).toDouble();
}

} // namespace

class MeasurerTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { m_simulated = m_pipewire.start(kStereoRoom); }

    void measuresBothSpeakersAndCorrects();
    void stopsAtOnce();
    void reportsAMissingOutput();
    void needsDevicesFirst();
    void remembersEverything();
    void calibrationCanChangeLater();
    void survivesABrokenFile();
    void listsOnlyRealDevices();
    void neverSweepsTooLoud();
    void asksAboutADoubtfulPosition();
    void linesUpTheSpeakers();
    void waitsForALateSubwoofer();
    void correctsTheSpeakerItself();
    void strengthScalesIt();
    void timesLeftAgainstRight();
    void eachMicrophoneHasItsOwnFile();
    void showsEveryDetail();

private:
    QString file(const char *name) const { return m_files.filePath(name); }

    QTemporaryDir m_files;
    SimulatedPipewire m_pipewire;
    bool m_simulated = false;
};

void MeasurerTests::measuresBothSpeakersAndCorrects() {
    if (!m_simulated)
        QSKIP("Needs pipewire and wireplumber");
    Measurer measurer(nullptr, file("room.json"));
    measurer.setStartDelay(50);
    measurer.setOutput("stereo.sink");
    measurer.setMicrophone("stereo.mic");
    QStringList states;
    connect(&measurer, &Measurer::stateChanged, this, [&] {
        if (states.isEmpty() || states.last() != measurer.state())
            states.append(measurer.state());
    });
    measurer.measure();
    QVERIFY(measurer.busy());
    QTRY_VERIFY_WITH_TIMEOUT(!measurer.busy(), 30000);
    QVERIFY2(measurer.error().isEmpty(), qPrintable(measurer.error()));
    QCOMPARE(states, QStringList({"waiting", "left", "right", "timing", "idle"}));
    QCOMPARE(measurer.positions(), 1);

    // Each speaker by itself: its own peak, and not the other's.
    QVariantMap result = measurer.result();
    QVERIFY2(result.value("ok").toBool(), qPrintable(result.value("error").toString()));
    QVERIFY(std::abs(at(result, "measured", 60, "left") - at(result, "measured", 1000, "left") - 9) < 0.7);
    QVERIFY(std::abs(at(result, "measured", 60, "right") - at(result, "measured", 1000, "right")) < 0.7);
    QVERIFY(std::abs(at(result, "measured", 180, "right") - at(result, "measured", 1000, "right") - 12) < 0.7);
    QVERIFY(result.value("after").toDouble() < 1.0);
    const auto cut = [](const Correction &correction, double freq) {
        return responseDb(correction.bands, 0.0, false, 48000, freq);
    };
    QVERIFY(cut(measurer.correction(), 60) < -7 && cut(measurer.correction(), 180) > -2);
    QVERIFY(cut(measurer.rightCorrection(), 180) < -10 && cut(measurer.rightCorrection(), 60) > -2);
    QSignalSpy separate(&measurer, &Measurer::ready);
    measurer.apply();
    QCOMPARE(separate.first().at(0).toString(), QString("Room Flat L/R"));
    QVERIFY(!separate.first().at(2).value<QVector<Band>>().isEmpty());

    // Both alike.
    measurer.setSeparate(false);
    QTRY_VERIFY(measurer.result().value("curves").toMap().contains("both"));
    result = measurer.result();
    QVERIFY2(result.value("ok").toBool(), qPrintable(result.value("error").toString()));
    // Power average of a flat speaker and one with the peak.
    const auto average = [](double db) { return 10 * std::log10((1 + std::pow(10, db / 10)) / 2); };
    QVERIFY(std::abs(at(result, "measured", 60) - at(result, "measured", 1000) - average(9)) < 0.7);
    QVERIFY(std::abs(at(result, "measured", 180) - at(result, "measured", 1000) - average(12)) < 0.7);
    QVERIFY(result.value("after").toDouble() < 1.0);
    QVERIFY(result.value("after").toDouble() < result.value("before").toDouble() / 2);

    QSignalSpy ready(&measurer, &Measurer::ready);
    measurer.apply();
    QCOMPARE(ready.size(), 1);
    QCOMPARE(ready.first().at(0).toString(), QString("Room Flat"));
    QVERIFY(ready.first().at(2).value<QVector<Band>>().isEmpty());
}

void MeasurerTests::stopsAtOnce() {
    if (!m_simulated)
        QSKIP("Needs pipewire and wireplumber");
    Measurer measurer(nullptr, file("stop.json"));
    measurer.setOutput("stereo.sink");
    measurer.setMicrophone("stereo.mic");
    // While waiting: nothing may play afterwards.
    measurer.setStartDelay(300);
    measurer.measure();
    measurer.stop();
    QCOMPARE(measurer.state(), QString("idle"));
    QTest::qWait(500);
    QCOMPARE(measurer.state(), QString("idle"));
    // While playing.
    measurer.setStartDelay(0);
    measurer.measure();
    QTRY_VERIFY_WITH_TIMEOUT(measurer.progress() > 0.1, 5000);
    measurer.stop();
    QVERIFY(!measurer.busy());
    QTest::qWait(300);
    QCOMPARE(measurer.positions(), 0);
    QVERIFY(measurer.error().isEmpty());
}

void MeasurerTests::reportsAMissingOutput() {
    if (!m_simulated)
        QSKIP("Needs pipewire and wireplumber");
    Measurer measurer(nullptr, file("missing.json"));
    measurer.setStartDelay(0);
    measurer.setOutput("unplugged.sink");
    measurer.setMicrophone("stereo.mic");
    measurer.measure();
    QTRY_VERIFY_WITH_TIMEOUT(!measurer.busy(), 10000);
    QVERIFY(!measurer.error().isEmpty());
    QCOMPARE(measurer.positions(), 0);
}

void MeasurerTests::needsDevicesFirst() {
    Measurer measurer(nullptr, file("none.json"));
    measurer.measure();
    QVERIFY(!measurer.busy());
    QVERIFY(!measurer.error().isEmpty());
    QSignalSpy ready(&measurer, &Measurer::ready);
    measurer.apply();
    QCOMPARE(ready.size(), 0);
}

void MeasurerTests::remembersEverything() {
    const QString path = file("keep.json");
    QVariantMap before;
    {
        Measurer measurer(nullptr, path);
        measurer.setOutput("a");
        measurer.setMicrophone("b");
        measurer.setLevelDb(-25);
        measurer.setTarget("harman");
        measurer.setBassDb(4);
        measurer.setTrebleDb(2);
        measurer.addPosition(impulse(0.1f), impulse(0.05f));
        measurer.addPosition(impulse(0.1f), impulse(0.1f));
        before = measurer.result();
    }
    Measurer measurer(nullptr, path);
    QCOMPARE(measurer.output(), QString("a"));
    QCOMPARE(measurer.microphone(), QString("b"));
    QCOMPARE(measurer.levelDb(), -25.0);
    QCOMPARE(measurer.target(), QString("harman"));
    QCOMPARE(measurer.bassDb(), 4.0);
    QCOMPARE(measurer.trebleDb(), 2.0);
    QCOMPARE(measurer.positions(), 2);
    QVERIFY(measurer.result().value("ok").toBool());
    QVERIFY(std::abs(at(measurer.result(), "measured", 100) - at(before, "measured", 100)) < 0.05);

    measurer.removeLast();
    QCOMPARE(measurer.positions(), 1);
    measurer.startOver();
    QCOMPARE(Measurer(nullptr, path).positions(), 0);
}

void MeasurerTests::calibrationCanChangeLater() {
    const QString path = file("mic.txt");
    QFile mic(path);
    QVERIFY(mic.open(QIODevice::WriteOnly));
    mic.write("20 0\n1000 0\n5000 0\n10000 -6\n20000 -6\n");
    mic.close();
    const QString state = file("calibrated.json");
    Measurer measurer(nullptr, state);
    measurer.addPosition(impulse(0.1f), impulse(0.1f));
    QVERIFY(std::abs(at(measurer.result(), "measured", 14000)) < 0.1);
    measurer.loadCalibration(QUrl::fromLocalFile(path));
    QCOMPARE(measurer.calibrationName(), QString("mic.txt"));
    QVERIFY(std::abs(at(measurer.result(), "measured", 14000) - 6.0) < 0.1);

    // Not a calibration: say so and keep the good one.
    QFile bad(file("bad.txt"));
    QVERIFY(bad.open(QIODevice::WriteOnly));
    bad.write("hello");
    bad.close();
    measurer.loadCalibration(QUrl::fromLocalFile(bad.fileName()));
    QVERIFY(!measurer.error().isEmpty());
    QCOMPARE(measurer.calibrationName(), QString("mic.txt"));

    // Still there when the file is gone.
    QVERIFY(QFile::remove(path));
    Measurer again(nullptr, state);
    QCOMPARE(again.calibrationName(), QString("mic.txt"));
    QVERIFY(std::abs(at(again.result(), "measured", 14000) - 6.0) < 0.1);
    again.clearCalibration();
    QVERIFY(again.calibrationName().isEmpty());
}

void MeasurerTests::survivesABrokenFile() {
    for (const char *text : {"", "nonsense", "[]", R"({"positions":[{"left":{"db":[1]}},7],"level":900})"}) {
        QFile broken(file("broken.json"));
        QVERIFY(broken.open(QIODevice::WriteOnly | QIODevice::Truncate));
        broken.write(text);
        broken.close();
        Measurer measurer(nullptr, broken.fileName());
        QCOMPARE(measurer.positions(), 0);
        QVERIFY(measurer.levelDb() <= Measurer::kLoudestDb);
    }
}

void MeasurerTests::listsOnlyRealDevices() {
    const QByteArray sinks = R"([{"name":"recurve.sink","description":"Recurve"},
        {"name":"alsa_output.usb-DAC","description":"A  DAC"},{"name":"audio_effect.speakers","description":"DSP"}])";
    const QVariantList outputs = Measurer::devicesFromJson(sinks, true);
    QCOMPARE(outputs.size(), 1);
    QCOMPARE(outputs.first().toMap().value("description").toString(), QString("A DAC"));
    const QByteArray sources = R"([{"name":"alsa_output.usb-DAC.monitor"},{"name":"alsa_input.usb-Umik"}])";
    QCOMPARE(Measurer::devicesFromJson(sources, false).size(), 1);
    QVERIFY(Measurer::devicesFromJson("not json", true).isEmpty());
}

void MeasurerTests::neverSweepsTooLoud() {
    Measurer measurer(nullptr, file("loud.json"));
    measurer.setLevelDb(0);
    QCOMPARE(measurer.levelDb(), Measurer::kLoudestDb);
}

void MeasurerTests::asksAboutADoubtfulPosition() {
    Measurer measurer(nullptr, file("doubt.json"));
    SweepResult odd = impulse(0.1f);
    odd.doubt = "notes near 250 Hz came 20 ms late.";
    measurer.review(odd, impulse(0.1f));
    QCOMPARE(measurer.positions(), 0);
    QCOMPARE(measurer.question(), QString("Left speaker: notes near 250 Hz came 20 ms late."));
    // Turned down: closing the panel, or measuring again.
    measurer.stop();
    QVERIFY(measurer.question().isEmpty());
    measurer.keep();
    QCOMPARE(measurer.positions(), 0);

    measurer.review(odd, impulse(0.1f));
    measurer.keep();
    QVERIFY(measurer.question().isEmpty());
    QCOMPARE(measurer.positions(), 1);
    QVERIFY(measurer.result().value("ok").toBool());
    // The next one is not asked about, but it is mentioned.
    measurer.review(impulse(0.1f), odd);
    QCOMPARE(measurer.positions(), 2);
    QVERIFY(measurer.advice().contains("Right speaker") && measurer.advice().contains("250 Hz"));
    // Another room, perhaps.
    measurer.startOver();
    measurer.review(odd, odd);
    QCOMPARE(measurer.positions(), 0);
    QVERIFY(measurer.question().contains("Right speaker"));
}

void MeasurerTests::linesUpTheSpeakers() {
    const QString path = file("timing.json");
    Timing kept;
    {
        Measurer measurer(nullptr, path);
        measurer.setGap({true, 0.42, 10.0, false});
        for (int i = 0; i < 2; ++i)
            measurer.addPosition(PretendRoom{true, i}.measure(), PretendRoom{true, i}.measure(1.26));
        // Two positions cannot tell the speaker from the room.
        QVERIFY(!measurer.correctionTiming().phase());
        measurer.addPosition(PretendRoom{true, 2}.measure(), PretendRoom{true, 2}.measure(1.26));
        QVERIFY2(measurer.result().value("ok").toBool(), qPrintable(measurer.result().value("error").toString()));
        kept = measurer.correctionTiming();
        QVERIFY2(kept.phase(), qPrintable(measurer.result().value("timing").toString()));
        // The right one is later, so the left one waits; and louder, so it comes down.
        QCOMPARE(kept.leftDelayMs, 0.42);
        QCOMPARE(kept.rightDelayMs, 0.0);
        QCOMPARE(kept.leftTrimDb, 0.0);
        QVERIFY(std::abs(kept.rightTrimDb + 2.0) < 0.35);
        // Bass comes late here, so it is what must come sooner.
        QVERIFY(kept.left[qRound(24 * std::log2(90 / 20.0))] < -2.0);
        QVERIFY(std::abs(kept.left[qRound(24 * std::log2(8000 / 20.0))]) < 0.05);

        // What is played by the check is in line, too.
        QVector<float> impulse(kKeptLength, 0.0f);
        const SweepResult seat = PretendRoom{false, 0}.measure();
        for (int i = 0; i < kKeptLength; ++i)
            impulse[i] = seat.impulse[seat.peakIndex - kKeptBefore + i];
        const Lateness before = lateness({impulse}, 48000);
        const Lateness after = lateness({measurer.corrected(impulse, false).mid(960, kKeptLength)}, 48000);
        QVERIFY2(spread(after) < 0.6 * spread(before), qPrintable(QString("%1 %2").arg(spread(before)).arg(spread(after))));

        measurer.setTiming("align");
        QTRY_VERIFY(!measurer.correctionTiming().phase());
        QCOMPARE(measurer.correctionTiming().leftDelayMs, 0.42);
        measurer.setTiming("off");
        QTRY_VERIFY(measurer.correctionTiming().none());
        measurer.setTiming("full");
        QTRY_VERIFY(measurer.correctionTiming() == kept);
        measurer.check(); // no devices: says so, plays nothing
        QVERIFY(!measurer.busy() && !measurer.error().isEmpty());
        measurer.addCheck(PretendRoom{true, 0}.measure(), PretendRoom{true, 0}.measure());
        QVERIFY(measurer.result().value("checked").toBool());
        QVERIFY(measurer.saveReport(m_files.path()).contains("Recurve report"));
        QVERIFY(!QDir(m_files.path()).entryList({"Recurve report*.json"}).isEmpty());
        QTest::qWait(150);
    }
    Measurer again(nullptr, path);
    QCOMPARE(again.positions(), 3);
    QVERIFY(again.correctionTiming() == kept);
    again.setCanTime(false);
    again.setStrength(95);
    QTRY_VERIFY(!again.correctionTiming().phase());
    again.startOver();
    QVERIFY(Measurer(nullptr, path).correctionTiming().none());
}

void MeasurerTests::waitsForALateSubwoofer() {
    Measurer measurer(nullptr, file("sub.json"));
    measurer.setGap({true, 0.0, 0.0, false});
    const auto seat = [](int i) { return PretendRoom{true, i, 50.0, 3}.measure(); };
    for (int i = 0; i < 4; ++i)
        measurer.addPosition(seat(i), seat(i + 4));
    const Timing timing = measurer.correctionTiming();
    QVERIFY2(timing.phase(), qPrintable(measurer.result().value("timing").toString()));
    // One filter: what both sides send to the subwoofer must stay together.
    QVERIFY(timing.left == timing.right);
    const double latency = phaseLatencyMs(timing);
    QVERIFY(latency > kPhaseLatencyMs && latency < 60.0);
    QVERIFY2(measurer.result().value("timing").toString().contains("ms late now"),
             qPrintable(measurer.result().value("timing").toString()));

    // One drum hit, for both speakers: the click waits longest, the bass least,
    // and lands closer to it than before.
    const QVariantMap curves = measurer.result().value("curves").toMap();
    for (const QString side : {"left", "right"}) {
        const QVariantList hit = curves.value(curves.contains(side) ? side : side + "Shared").toMap().value("hit").toList();
        QVERIFY(hit.size() > 2);
        const QVariantMap low = hit.first().toMap(), click = hit.last().toMap();
        QCOMPARE(click.value("freq").toInt(), 3000);
        const auto of = [](const QVariantMap &part, const char *key) { return part.value(key).toDouble(); };
        QVERIFY(std::abs(of(click, "held") - latency) < 1.0);
        QVERIFY(of(low, "held") < of(click, "held") - 5.0);
        QVERIFY(of(low, "after") - of(click, "after") < 0.6 * (of(low, "late") - of(click, "late")));
        QVERIFY(of(low, "after") >= 0.0);

        // And the wait is the filter's own, from how its phase turns.
        const QVector<float> own = phaseFilter(timing.left, 48000, latency);
        const auto phase = [&](double freq) {
            std::complex<double> sum = 0.0;
            for (int i = 0; i < own.size(); ++i)
                sum += double(own[i]) * std::polar(1.0, -2.0 * M_PI * freq * (i / 48000.0 - latency / 1000.0));
            return std::arg(sum);
        };
        for (const QVariant &part : hit) {
            const double freq = part.toMap().value("freq").toDouble();
            const double turn = std::remainder(phase(freq + 0.5) - phase(freq - 0.5), 2.0 * M_PI);
            const double waits = latency - 1000.0 * turn / (2.0 * M_PI);
            QVERIFY2(std::abs(waits - of(part.toMap(), "held")) < 2.0,
                     qPrintable(QString("%1 Hz: %2, shown as %3").arg(freq).arg(waits).arg(of(part.toMap(), "held"))));
        }
    }

    // Time and nothing else: flat within a quarter of a decibel.
    const QVector<float> filter = phaseFilter(timing.left, 48000, latency);
    for (double freq = 25; freq < 18000; freq *= 1.06) {
        std::complex<double> sum = 0.0;
        for (int i = 0; i < filter.size(); ++i)
            sum += double(filter[i]) * std::polar(1.0, -2.0 * M_PI * freq * i / 48000.0);
        QVERIFY2(std::abs(20.0 * std::log10(std::abs(sum))) < 0.25, qPrintable(QString::number(freq)));
    }

    // And the window can show the seat with any correction.
    const QVariantMap room = measurer.seat();
    for (const char *side : {"left", "right", "both", "wanted"})
        QCOMPARE(room.value(side).toList().size(), qsizetype(240));
    QVERIFY(room.value("both").toList()[qRound(24 * std::log2(67 / 20.0))].toDouble() > 4.0); // the boom
    measurer.startOver();
    QVERIFY(measurer.seat().isEmpty());
}

void MeasurerTests::correctsTheSpeakerItself() {
    Measurer measurer(nullptr, file("close.json"));
    measurer.addPosition(PretendRoom{true, 0}.measure(), PretendRoom{true, 0}.measure());
    const auto at3k = [&] { return responseDb(measurer.correction().bands, 0.0, false, 48000, 3200); };
    QVERIFY(std::abs(at3k()) < 1.0);
    measurer.addClose(0, PretendRoom{false, 0}.measure());
    QVERIFY(std::abs(at3k()) < 1.0); // one is not enough
    measurer.addClose(1, PretendRoom{false, 0}.measure());
    QVERIFY(measurer.result().value("full").toBool());
    QVERIFY2(at3k() < -3.0 && at3k() > -6.5, qPrintable(QString::number(at3k())));
    QVERIFY(std::abs(responseDb(measurer.correction().bands, 0.0, false, 48000, 900)) < 1.5);
    const QVariantMap left = measurer.result().value("curves").toMap().value("left").toMap();
    QCOMPARE(left.value("filters").toList().size(), measurer.correction().bands.size());
    QString said;
    for (const QVariant &hint : left.value("hints").toList())
        said += hint.toMap().value("title").toString() + "; ";
    QVERIFY2(said.contains("Boom at 6") && said.contains("speaker is loud"), qPrintable(said));
    measurer.setFullRange(false);
    QTRY_VERIFY(std::abs(at3k()) < 1.0);
    // Left as they are, the speakers can still be looked at.
    for (const char *side : {"left", "right"}) {
        const QVariantMap curve = measurer.result().value("curves").toMap().value(side).toMap();
        QCOMPARE(curve.value("speaker").toList().size(), curve.value("measured").toList().size());
        QVERIFY(!curve.value("speakerCorrected").toBool());
    }
}

void MeasurerTests::strengthScalesIt() {
    Measurer measurer(nullptr, file("strength.json"));
    measurer.addPosition(PretendRoom{true, 0}.measure(), PretendRoom{true, 0}.measure());
    const auto at67 = [&] { return responseDb(measurer.correction().bands, 0.0, false, 48000, 67); };
    const double whole = at67();
    QVERIFY(whole < -6.0);
    measurer.setStrength(50);
    QTRY_VERIFY2(std::abs(at67() - whole / 2) < 1.5, qPrintable(QString("%1 %2").arg(whole).arg(at67())));
    measurer.setStrength(0);
    QTRY_VERIFY(measurer.correction().bands.isEmpty());
    measurer.setSoftenDb(3);
    QTRY_COMPARE(measurer.correction().bands.size(), 1);
}

void MeasurerTests::eachMicrophoneHasItsOwnFile() {
    const auto write = [&](const char *name, const char *text) {
        QFile mic(file(name));
        mic.open(QIODevice::WriteOnly);
        mic.write(text);
        return QUrl::fromLocalFile(mic.fileName());
    };
    const QString state = file("two.json");
    {
        Measurer measurer(nullptr, state);
        measurer.setOutput("dac");
        measurer.setMicrophone("umik");
        measurer.loadCalibration(write("umik.txt", "20 0\n1000 0\n5000 0\n10000 -6\n20000 -6\n"));
        measurer.setMicrophone("omnimic");
        QVERIFY(measurer.calibrationName().isEmpty()); // not the other one's
        measurer.loadCalibration(write("40-1.omm", "20 0\n1000 0\n5000 0\n10000 3\n20000 3\n"));
        measurer.addPosition(impulse(0.1f), impulse(0.1f));
        QVERIFY(std::abs(at(measurer.result(), "measured", 14000) + 3.0) < 0.1);
        // The other one is chosen, but did not do this.
        measurer.setMicrophone("umik");
        QCOMPARE(measurer.calibrationName(), QString("umik.txt"));
        measurer.setSeparate(false);
        QTRY_VERIFY(measurer.result().value("curves").toMap().contains("both"));
        QVERIFY(std::abs(at(measurer.result(), "measured", 14000) + 3.0) < 0.1);
        measurer.measure();
        QVERIFY(!measurer.busy() && measurer.error().contains("another microphone"));
    }
    Measurer again(nullptr, state);
    QCOMPARE(again.calibrationName(), QString("umik.txt"));
    QVERIFY(std::abs(at(again.result(), "measured", 14000) + 3.0) < 0.1);
    again.startOver();
    again.addPosition(impulse(0.1f), impulse(0.1f));
    QVERIFY(std::abs(at(again.result(), "measured", 14000) - 6.0) < 0.1);
    // From before 0.7: one file, one microphone.
    QFile old(file("old.json"));
    QVERIFY(old.open(QIODevice::WriteOnly));
    old.write(R"({"microphone":"b","calibration":"/x/mic.txt","calibrationText":"20 0\n100 0\n1000 0\n10000 1\n20000 1\n"})");
    old.close();
    QCOMPARE(Measurer(nullptr, old.fileName()).calibrationName(), QString("mic.txt"));
}

void MeasurerTests::showsEveryDetail() {
    Measurer measurer(nullptr, file("fft.json"));
    measurer.addPosition(PretendRoom{true, 0}.measure(), PretendRoom{true, 0}.measure());
    const QVariantMap left = measurer.result().value("curves").toMap().value("left").toMap();
    const QVariantList low = left.value("fft").toMap().value("low").toList(), high = left.value("fft").toMap().value("high").toList();
    QCOMPARE(low.size(), high.size());
    QCOMPARE(low.size(), 957);
    // On average it is where the smooth curve is.
    const QVariantList smooth = left.value("measured").toList();
    double difference = 0.0;
    int count = 0;
    for (int i = 24; i < 230; ++i, ++count)
        difference += (low[4 * i].toDouble() + high[4 * i].toDouble()) / 2 - smooth[i].toDouble();
    QVERIFY2(std::abs(difference / count) < 1.5, qPrintable(QString::number(difference / count)));
    // The note at 67 Hz outlasts its neighbours.
    const QVariantList decay = left.value("decay").toList();
    QCOMPARE(decay.size(), kDecaySlices);
    const auto falls = [&](double freq) {
        const int i = qRound(24 * std::log2(freq / 20));
        return decay[0].toList()[i].toDouble() - decay[3].toList()[i].toDouble();
    };
    QVERIFY(falls(67) > 3 && falls(67) + 6 < falls(200));
}

void MeasurerTests::timesLeftAgainstRight() {
    const Turns turns = makeTurns(48000, -20);
    const int lead = 24000, late = 1500, right = 31; // samples
    QVector<float> recording(lead + turns.sound.size() + 96000, 0.0f);
    for (const bool upsideDown : {false, true}) {
        recording.fill(0.0f);
        for (int i = 0; i < turns.sound.size(); ++i) {
            const bool side = i >= turns.rightFrom && i < turns.rightTo;
            const float value = 0.1f * turns.sound[i] * (side && upsideDown ? -1 : 1);
            recording[lead + late + i + (side ? right : 0)] += value;
            recording[lead + late + i + (side ? right : 0) + 140] += 0.6f * value;
        }
        const Gap gap = analyseTurns(recording, lead, 48000);
        QVERIFY(gap.ok);
        QVERIFY2(std::abs(gap.rightLaterMs - right / 48.0) < 0.01, qPrintable(QString::number(gap.rightLaterMs)));
        QVERIFY(std::abs(gap.driftPpm) < 2);
        QCOMPARE(gap.inverted, upsideDown);
    }
    recording.fill(0.0f);
    QVERIFY(!analyseTurns(recording, lead, 48000).ok);
}

QTEST_GUILESS_MAIN(MeasurerTests)

#include "measurer_tests.moc"
