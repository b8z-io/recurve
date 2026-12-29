// The Measure panel's work from end to end, in a simulated room where the left
// and the right speaker sound different and one microphone hears both.
#include <QtTest>

#include <cmath>

#include "dsp.h"
#include "measurer.h"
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
    QCOMPARE(states, QStringList({"waiting", "left", "right", "idle"}));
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

QTEST_GUILESS_MAIN(MeasurerTests)

#include "measurer_tests.moc"
