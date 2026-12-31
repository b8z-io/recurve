// The shipped engine config in a private PipeWire, driven by the real Backend:
// sweeps go in at the sink, and what each speaker would play is measured.
#include <QtTest>

#include <cmath>
#include <memory>

#include "analyser.h"
#include "backend.h"
#include "dsp.h"
#include "engine.h"
#include "recorder.h"
#include "simulated_pipewire.h"
#include "sweep.h"
#include "timing.h"

namespace {

Band peak(double freq, double gain, double q) { return {true, BandType::Peaking, freq, gain, q}; }

const QVector<Band> kLeft{peak(60, -9, 4), {true, BandType::HighShelf, 4000, 3, kShelfQ}};
const QVector<Band> kRight{peak(180, -12, 4), peak(1000, 2, 1), {true, BandType::LowShelf, 105, -4, kShelfQ}};
constexpr double kPreamp = -3.5;

// The module from the config file, with its output turned into a microphone.
QByteArray shipped() {
    QFile file(":/engine/60-recurve.conf");
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QByteArray text = file.readAll();
    text = text.mid(text.indexOf("context.modules = [") + 19);
    return text.left(text.lastIndexOf(']'));
}

// Both speakers into one microphone, as in a room.
QByteArray listening() {
    QByteArray text = shipped();
    text.replace("links = [", R"(links = [ { output = "b15hs:Out" input = "mix:In 1" }
                                          { output = "r15hs:Out" input = "mix:In 2" })");
    text.replace("nodes = [", "nodes = [ { type = builtin name = mix label = mixer }");
    text.replace(R"(outputs = [ "b15hs:Out" "r15hs:Out" ])", R"(outputs = [ "mix:Out" ])");
    text.replace(R"(node.name = "recurve.out")", R"(node.name = "recurve.out" media.class = Audio/Source
                                                    audio.channels = 1 audio.position = [ MONO ])");
    return text;
}

// Version 0.3 and before: one chain, run once per channel.
QByteArray old() {
    QByteArray text;
    for (const QByteArray &line : shipped().split('\n')) {
        if (!line.contains("name = r") && !line.contains("\"r") && !line.contains("puts = ["))
            text += line + '\n';
        else if (line.contains("node.name"))
            text += line + '\n';
    }
    text.replace(R"(node.name = "recurve.out")", R"(node.name = "recurve.out" media.class = Audio/Source)");
    return text;
}

} // namespace

class EngineTests : public QObject {
    Q_OBJECT

private slots:
    void cleanup() { m_pipewire.reset(); }

    void eachSpeakerGetsItsOwnCurve();
    void sharedBandsReachBothSpeakers();
    void anOldEngineStillPlaysAndAsksForARestart();
    void theServicePlaysWhatTheWindowSaved();
    void linesUpTheSpeakers();
    void barsShowWhatLeavesTheEngine();

private:
    bool start(const QByteArray &modules) {
        m_pipewire = std::make_unique<SimulatedPipewire>();
        return m_pipewire->start(modules);
    }
    // Largest difference from the bands, in dB; 999 when nothing was recorded.
    double difference(SweepRecorder::Channel channel, const QVector<Band> &bands, double preamp);
    SweepResult through(SweepRecorder::Channel channel);

    std::unique_ptr<SimulatedPipewire> m_pipewire;
};

SweepResult EngineTests::through(SweepRecorder::Channel channel) {
    SweepSpec spec;
    spec.seconds = 1.5;
    SweepRecorder recorder;
    SweepResult result;
    bool done = false;
    connect(&recorder, &SweepRecorder::finished, this, [&](const QVector<float> &recording, int lead) {
        result = analyseSweep(recording, lead, spec);
        done = true;
    });
    connect(&recorder, &SweepRecorder::failed, this, [&](const QString &error) {
        result.error = error;
        done = true;
    });
    recorder.start({"recurve.sink", "recurve.out", channel, 48000, makeSweep(spec)});
    if (!QTest::qWaitFor([&] { return done; }, 15000) || !result.ok)
        qWarning().noquote() << "no measurement:" << result.error;
    return result;
}

double EngineTests::difference(SweepRecorder::Channel channel, const QVector<Band> &bands, double preamp) {
    const SweepResult result = through(channel);
    if (!result.ok)
        return 999;
    double worst = 0;
    for (double freq = 25; freq < 18000; freq *= 1.1)
        worst = std::max(worst, std::abs(impulseMagnitudeDb(result.impulse, 48000, freq)
                                         - responseDb(bands, preamp, false, 48000, freq)));
    return worst;
}

void EngineTests::eachSpeakerGetsItsOwnCurve() {
    if (!start(listening()))
        QSKIP("Needs pipewire and wireplumber");
    Backend backend;
    QTRY_VERIFY_WITH_TIMEOUT(backend.engineLive(), 5000);
    backend.adoptCorrection("Split", kLeft, kRight, kPreamp);
    QTest::qWait(300);
    QVERIFY(!backend.needsRestart());
    const double left = difference(SweepRecorder::Channel::Left, kLeft, kPreamp);
    const double right = difference(SweepRecorder::Channel::Right, kRight, kPreamp);
    qInfo("left within %.3f dB, right within %.3f dB", left, right);
    QVERIFY(left < 0.2);
    QVERIFY(right < 0.2);
    // The measurement can tell them apart.
    QVERIFY(difference(SweepRecorder::Channel::Right, kLeft, kPreamp) > 3);

    backend.setBypass(true);
    QTest::qWait(300);
    QVERIFY(difference(SweepRecorder::Channel::Right, {}, backend.bypassDb()) < 0.1);
    backend.setFair(false);
    QTest::qWait(300);
    QVERIFY(difference(SweepRecorder::Channel::Right, {}, 0) < 0.1);
}

void EngineTests::sharedBandsReachBothSpeakers() {
    if (!start(listening()))
        QSKIP("Needs pipewire and wireplumber");
    Backend backend;
    QTRY_VERIFY_WITH_TIMEOUT(backend.engineLive(), 5000);
    backend.adoptCorrection("Shared", kLeft, {}, kPreamp);
    QTest::qWait(300);
    QVERIFY(difference(SweepRecorder::Channel::Left, kLeft, kPreamp) < 0.2);
    QVERIFY(difference(SweepRecorder::Channel::Right, kLeft, kPreamp) < 0.2);
}

void EngineTests::anOldEngineStillPlaysAndAsksForARestart() {
    if (!start(old()))
        QSKIP("Needs pipewire and wireplumber");
    Backend backend;
    QTRY_VERIFY_WITH_TIMEOUT(backend.engineLive(), 5000);
    backend.adoptCorrection("Shared", kLeft, {}, kPreamp);
    QTest::qWait(300);
    QVERIFY(!backend.needsRestart());
    QVERIFY(difference(SweepRecorder::Channel::Left, kLeft, kPreamp) < 0.2);
    backend.adoptCorrection("Split", kLeft, kRight, kPreamp);
    QTRY_VERIFY(backend.needsRestart());
}

void EngineTests::theServicePlaysWhatTheWindowSaved() {
    if (!start(listening()))
        QSKIP("Needs pipewire and wireplumber");
    {
        Backend window;
        window.adoptCorrection("Split", kLeft, kRight, kPreamp);
    } // saves as it closes
    {
        Backend service;
        service.followState();
        QTRY_VERIFY_WITH_TIMEOUT(service.engineLive(), 5000);
        QTest::qWait(300);
        QVERIFY(difference(SweepRecorder::Channel::Right, kRight, kPreamp) < 0.2);
        // It must never write its own idea of the state back.
        service.setPreamp(-20);
    }
    Backend again;
    QCOMPARE(again.preamp(), kPreamp);
    QCOMPARE(again.side(), QString("left"));
}

// Two equal notes go in and one of them is cut, so the bars must differ by it.
void EngineTests::barsShowWhatLeavesTheEngine() {
    if (!start(listening()))
        QSKIP("Needs pipewire and wireplumber");
    Backend backend;
    QTRY_VERIFY_WITH_TIMEOUT(backend.engineLive(), 5000);
    backend.adoptCorrection("Cut", {peak(500, -15, 1)}, {}, 0);
    Analyser analyser;
    analyser.setRunning(true);
    QTest::qWait(500);
    QVERIFY(!analyser.playing()); // nothing is, and it says so
    QVector<float> notes(4 * 48000);
    for (int i = 0; i < notes.size(); ++i)
        notes[i] = float(0.1 * (std::sin(2 * M_PI * 500 * i / 48000.0) + std::sin(2 * M_PI * 4000 * i / 48000.0)));
    SweepRecorder player;
    QVERIFY(player.start({"recurve.sink", "recurve.out", SweepRecorder::Channel::Both, 48000, notes}));
    QTRY_VERIFY_WITH_TIMEOUT(analyser.playing(), 5000);
    QTest::qWait(1200);
    const double apart = (analyser.levels()[23] - analyser.levels()[14]) * 48;
    qInfo("the cut note is %.1f dB lower", apart);
    QVERIFY(std::abs(apart - 15) < 1.5);
    player.cancel();
    QTRY_VERIFY(!analyser.playing());
}

// Loaded into the running engine, and out of it again. The microphone here
// hears the left speaker.
void EngineTests::linesUpTheSpeakers() {
    if (!AudioEngine::alignsTime())
        QSKIP("Needs PipeWire 1.6");
    QByteArray config = shipped();
    config.replace(R"(node.name = "recurve.out")", R"(node.name = "recurve.out" media.class = Audio/Source)");
    if (!start(config))
        QSKIP("Needs pipewire and wireplumber");
    Timing timing;
    for (int i = 0; i < 240; ++i) {
        const double freq = 20.0 * std::pow(2.0, i / 24.0);
        timing.left.append(freq > 40 && freq < 300 ? -4.0 * std::sin(M_PI * std::log(freq / 40) / std::log(300 / 40.0)) : 0.0);
        timing.right.append(0.0);
    }
    timing.leftTrimDb = -2.0;
    const auto late = [&](int note = 59, int early = 0) {
        const SweepResult result = through(SweepRecorder::Channel::Left);
        return lateness({result.impulse.mid(result.peakIndex - kKeptBefore - early, kKeptLength)}, 48000).ms[note];
    };
    {
        Backend backend;
        QTRY_VERIFY_WITH_TIMEOUT(backend.engineLive(), 5000);
        backend.adoptCorrection("Untimed", kLeft, kRight, kPreamp);
        QTest::qWait(500);
        // A slow subwoofer needs everything else held back for longer.
        Timing sub;
        for (int i = 0; i < 240; ++i)
            sub.left.append(-22.0 * std::exp(-std::pow((i - 28) / 16.0, 2.0)));
        sub.right = sub.left;
        const double slow = late(28, kKeptEarly);
        backend.adoptCorrection("Sub", kLeft, kRight, kPreamp, sub);
        QTest::qWait(800);
        const double waited = slow - late(28, kKeptEarly);
        qInfo("for a slow subwoofer: 45 Hz comes %.1f ms sooner, held back %.0f ms", waited, phaseLatencyMs(sub));
        QVERIFY(waited > 15.0 && waited < 25.0); // a filter this short rounds the top off
        QVERIFY(difference(SweepRecorder::Channel::Left, kLeft, kPreamp) < 0.6);

        backend.adoptCorrection("Untimed", kLeft, kRight, kPreamp);
        QTest::qWait(500);
        const double before = late();
        backend.adoptCorrection("Timed", kLeft, kRight, kPreamp, timing);
        QTest::qWait(800);
        const double level = difference(SweepRecorder::Channel::Left, kLeft, kPreamp - 2.0);
        const double sooner = before - late();
        qInfo("with timing: within %.3f dB, 110 Hz comes %.2f ms sooner", level, sooner);
        QVERIFY(level < 0.6);
        QVERIFY(std::abs(sooner - 4.0) < 1.0);
        backend.setTimed(false);
        QTest::qWait(500);
        QVERIFY(std::abs(before - late()) < 0.1);
        QVERIFY(difference(SweepRecorder::Channel::Left, kLeft, kPreamp) < 0.2);
        backend.setTimed(true);
        QTest::qWait(500);
    }
    // It plays on with the window closed, and another window leaves it alone.
    const auto isTimed = [&] { return difference(SweepRecorder::Channel::Left, kLeft, kPreamp - 2.0) < 0.6 && late() < -2.0; };
    QVERIFY(isTimed());
    Backend again;
    QTRY_VERIFY_WITH_TIMEOUT(again.engineLive(), 5000);
    QTest::qWait(500);
    QVERIFY(isTimed());
}

int main(int argc, char *argv[]) {
    // Until a private PipeWire is up, there is none to find.
    qputenv("PIPEWIRE_REMOTE", "none");
    qputenv("PIPEWIRE_RUNTIME_DIR", "/nonexistent");
    qputenv("PULSE_SERVER", "none");
    QGuiApplication app(argc, argv);
    app.setApplicationName("recurve");
    EngineTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "engine_tests.moc"
