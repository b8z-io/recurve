// Measures a room that does not exist: a filter chain is "speaker, room and
// microphone", so the whole path runs without a sound and the answer is known.
#include <QCoreApplication>
#include <QtTest>

#include <random>

#include "dsp.h"
#include "recorder.h"
#include "simulated_pipewire.h"
#include "sweep.h"

namespace {

Band peak(double freq, double gain, double q) {
    Band band;
    band.enabled = true;
    band.freq = freq;
    band.gain = gain;
    band.q = q;
    return band;
}

const QVector<Band> kRoom{peak(45, 8, 4), peak(120, -6, 5), peak(2500, 4, 2)};
constexpr double kRoomGainDb = -12.0412; // 0.25

QByteArray room(const char *name, double gain) {
    return QByteArray(R"conf(
    { name = libpipewire-module-filter-chain args = {
        node.description = "room" media.name = "room"
        filter.graph = {
          nodes = [
            { type = builtin name = p1 label = bq_peaking control = { "Freq" = 45.0 "Q" = 4.0 "Gain" = 8.0 } }
            { type = builtin name = p2 label = bq_peaking control = { "Freq" = 120.0 "Q" = 5.0 "Gain" = -6.0 } }
            { type = builtin name = p3 label = bq_peaking control = { "Freq" = 2500.0 "Q" = 2.0 "Gain" = 4.0 } }
            { type = builtin name = air label = delay config = { "max-delay" = 0.1 } control = { "Delay (s)" = 0.01 } }
            { type = builtin name = far label = linear control = { "Mult" = GAIN "Add" = 0.0 } }
          ]
          links = [
            { output = "p1:Out" input = "p2:In" } { output = "p2:Out" input = "p3:In" }
            { output = "p3:Out" input = "air:In" } { output = "air:Out" input = "far:In" }
          ]
        }
        audio.channels = 2 audio.position = [ FL FR ]
        capture.props = { node.name = "NAME.sink" media.class = Audio/Sink }
        playback.props = { node.name = "NAME.mic" media.class = Audio/Source }
    } }
)conf").replace("NAME", name).replace("GAIN", QByteArray::number(gain));
}

} // namespace

class SweepTests : public QObject {
    Q_OBJECT

private slots:
    void noticesMissingSound() {
        SweepSpec spec;
        const int lead = spec.rate / 2;
        const QVector<float> sweep = makeSweep(spec);
        // Direct sound, a strong reflection and a little steady noise.
        QVector<float> recording(lead + sweep.size() + 2 * spec.rate, 0.0f);
        for (int i = 0; i < sweep.size(); ++i) {
            recording[lead + 300 + i] += sweep[i];
            recording[lead + 480 + i] += -0.7f * sweep[i];
        }
        for (int i = 0; i < recording.size(); ++i)
            recording[i] += 1e-4f * float((i * 7919) % 2003 - 1001) / 1001.0f;
        const SweepResult good = analyseSweep(recording, lead, spec);
        QVERIFY2(good.ok && good.doubt.isEmpty(), qPrintable(good.error + good.doubt));

        for (const double when : {0.6, 0.75, 0.85}) {
            QVector<float> broken = recording;
            broken.remove(lead + int(when * sweep.size()), 600); // 12.5 ms
            broken.resize(recording.size());
            const SweepResult result = analyseSweep(broken, lead, spec);
            QVERIFY2(result.ok, qPrintable(result.error));
            QVERIFY(!result.doubt.isEmpty());
        }
        // A silence slipped in, also down in the bass.
        for (const double when : {0.32, 0.45, 0.6, 0.85}) {
            QVector<float> broken = recording;
            broken.insert(lead + int(when * sweep.size()), 512, 0.0f);
            broken.resize(recording.size());
            QVERIFY2(!analyseSweep(broken, lead, spec).doubt.isEmpty(), qPrintable(QString::number(when)));
        }
    }
    // As in a real room: the direct sound cancels around 250 Hz, so that an
    // echo 20 ms later is the loudest. Nothing is missing, and it can be used.
    void asksAboutAnEcho() {
        SweepSpec spec;
        const int lead = spec.rate / 2, echo = spec.rate / 50;
        const QVector<float> sweep = makeSweep(spec);
        QVector<float> recording(lead + sweep.size() + 2 * spec.rate, 0.0f);
        for (int i = 0; i < sweep.size(); ++i) {
            const double freq = spec.startHz * std::pow(spec.endHz / spec.startHz, double(i) / sweep.size());
            const double octaves = std::abs(std::log2(freq / 250.0));
            const float cancelled = octaves < 0.6 ? float(0.5 + 0.5 * std::cos(M_PI * octaves / 0.6)) : 0.0f;
            recording[lead + 300 + i] += (1.0f - 0.9f * cancelled) * sweep[i];
            recording[lead + 300 + echo + i] += 0.9f * cancelled * sweep[i];
        }
        for (int i = 0; i < recording.size(); ++i)
            recording[i] += 1e-4f * float((i * 7919) % 2003 - 1001) / 1001.0f;
        const SweepResult result = analyseSweep(recording, lead, spec);
        QVERIFY2(result.ok, qPrintable(result.error));
        QVERIFY(!result.impulse.isEmpty());
        QVERIFY2(result.doubt.contains("250 Hz") && result.doubt.contains("late"), qPrintable(result.doubt));
    }
    void initTestCase();

    void recoversAKnownFilter();
    void survivesRoomNoise();
    void refusesSilenceAndNoise();

    void measuresTheSimulatedRoom();
    void playsOnlyTheChosenChannel();
    void refusesAMissingOutput();
    void refusesAMissingMicrophone();
    void stopsWhenTheMicrophoneOverloads();
    void cancelsAndRunsAgain();
    void neverPlaysLouderThanItsLimit();

private:
    struct Outcome {
        QVector<float> recording;
        int lead = 0;
        QString error;
        qint64 took = 0;
    };
    Outcome run(const QString &sink, const QString &source, const QVector<float> &sound,
                SweepRecorder::Channel channel = SweepRecorder::Channel::Both);

    SimulatedPipewire m_pipewire;
    bool m_simulated = false;
};

void SweepTests::initTestCase() {
    m_simulated = m_pipewire.start(room("room", 0.25) + room("loud", 8.0));
}

SweepTests::Outcome SweepTests::run(const QString &sink, const QString &source, const QVector<float> &sound,
                                    SweepRecorder::Channel channel) {
    Outcome outcome;
    SweepRecorder recorder;
    bool done = false;
    connect(&recorder, &SweepRecorder::finished, this, [&](const QVector<float> &recording, int lead) {
        outcome.recording = recording;
        outcome.lead = lead;
        done = true;
    });
    connect(&recorder, &SweepRecorder::failed, this, [&](const QString &error) {
        outcome.error = error;
        done = true;
    });
    QElapsedTimer clock;
    clock.start();
    recorder.start({sink, source, channel, 48000, sound});
    if (!QTest::qWaitFor([&] { return done; }, 20000))
        outcome.error = "timed out";
    outcome.took = clock.elapsed();
    return outcome;
}

void SweepTests::recoversAKnownFilter() {
    SweepSpec spec;
    spec.seconds = 2;
    const Biquad filter = makeBiquad(BandType::Peaking, 48000, 60, 4, -9);
    const int lead = 24000;
    QVector<float> recording(lead + 480, 0.0f);
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    QVector<float> sound = makeSweep(spec);
    sound.resize(sound.size() + 48000);
    for (float x : std::as_const(sound)) {
        const double y = filter.b0 * x + filter.b1 * x1 + filter.b2 * x2 - filter.a1 * y1 - filter.a2 * y2;
        x2 = x1; x1 = x; y2 = y1; y1 = y;
        recording.append(float(y));
    }
    const SweepResult result = analyseSweep(recording, lead, spec);
    QVERIFY2(result.ok, qPrintable(result.error));
    for (double freq : {25.0, 60.0, 90.0, 1000.0, 15000.0}) {
        const double expected = biquadMagnitudeDb(filter, 48000, freq);
        const double measured = impulseMagnitudeDb(result.impulse, 48000, freq);
        QVERIFY2(std::abs(measured - expected) < 0.1,
                 qPrintable(QString("%1 Hz: %2, expected %3").arg(freq).arg(measured).arg(expected)));
    }
}

void SweepTests::survivesRoomNoise() {
    SweepSpec spec;
    std::mt19937 random(1);
    std::normal_distribution<float> noise(0.0f, 0.002f);
    QVector<float> recording(24000, 0.0f);
    recording += makeSweep(spec);
    recording.resize(recording.size() + 48000);
    for (float &value : recording)
        value += noise(random);
    const SweepResult result = analyseSweep(recording, 24000, spec);
    QVERIFY2(result.ok, qPrintable(result.error));
    QVERIFY(result.snrDb() > 25 && result.snrDb() < 40);
    QVERIFY(std::abs(impulseMagnitudeDb(result.impulse, 48000, 1000)) < 1.0);
}

void SweepTests::refusesSilenceAndNoise() {
    SweepSpec spec;
    spec.seconds = 1;
    QVERIFY(analyseSweep(QVector<float>(100000, 0.0f), 24000, spec).error.contains("silence"));
    std::mt19937 random(1);
    std::normal_distribution<float> noise(0.0f, 0.01f);
    QVector<float> recording(100000);
    for (float &value : recording)
        value = noise(random);
    QVERIFY(analyseSweep(recording, 24000, spec).error.contains("barely"));
    QVERIFY(!analyseSweep(QVector<float>(100), 50, spec).ok);
}

void SweepTests::measuresTheSimulatedRoom() {
    if (!m_simulated)
        QSKIP("Needs pipewire and wireplumber");
    SweepSpec spec;
    spec.seconds = 3;
    const Outcome outcome = run("room.sink", "room.mic", makeSweep(spec));
    QVERIFY2(outcome.error.isEmpty(), qPrintable(outcome.error));
    const SweepResult result = analyseSweep(outcome.recording, outcome.lead, spec);
    QVERIFY2(result.ok, qPrintable(result.error));

    double worst = 0;
    for (double freq = 20; freq < 18000; freq *= 1.08) {
        const double expected = responseDb(kRoom, kRoomGainDb, false, 48000, freq);
        const double difference = impulseMagnitudeDb(result.impulse, 48000, freq) - expected;
        QVERIFY(std::isfinite(difference));
        worst = std::max(worst, std::abs(difference));
    }
    qInfo("largest difference from the simulated room: %.3f dB, SNR %.0f dB", worst, result.snrDb());
    QVERIFY(worst < 0.2);
}

void SweepTests::playsOnlyTheChosenChannel() {
    if (!m_simulated)
        QSKIP("Needs pipewire and wireplumber");
    // The recorder listens to the first channel, which is the left speaker here.
    SweepSpec spec;
    spec.seconds = 1;
    const Outcome left = run("room.sink", "room.mic", makeSweep(spec), SweepRecorder::Channel::Left);
    QVERIFY2(left.error.isEmpty(), qPrintable(left.error));
    QVERIFY(analyseSweep(left.recording, left.lead, spec).ok);
    const Outcome right = run("room.sink", "room.mic", makeSweep(spec), SweepRecorder::Channel::Right);
    QVERIFY2(right.error.isEmpty(), qPrintable(right.error));
    QVERIFY(analyseSweep(right.recording, right.lead, spec).error.contains("silence"));
}

void SweepTests::refusesAMissingOutput() {
    if (!m_simulated)
        QSKIP("Needs pipewire and wireplumber");
    // room.sink is there to fall back to; it must not be used.
    const Outcome outcome = run("unplugged.sink", "room.mic", makeSweep({}));
    QVERIFY(!outcome.error.isEmpty());
    QVERIFY(outcome.recording.isEmpty());
}

void SweepTests::refusesAMissingMicrophone() {
    if (!m_simulated)
        QSKIP("Needs pipewire and wireplumber");
    const Outcome outcome = run("room.sink", "unplugged.mic", makeSweep({}));
    QVERIFY(!outcome.error.isEmpty());
    QVERIFY(outcome.recording.isEmpty());
}

void SweepTests::stopsWhenTheMicrophoneOverloads() {
    if (!m_simulated)
        QSKIP("Needs pipewire and wireplumber");
    SweepSpec spec;
    spec.levelDb = -10;
    const Outcome outcome = run("loud.sink", "loud.mic", makeSweep(spec));
    QVERIFY2(outcome.error.contains("overloading"), qPrintable(outcome.error));
    QVERIFY2(outcome.took < 3000, qPrintable(QString::number(outcome.took)));
}

void SweepTests::cancelsAndRunsAgain() {
    if (!m_simulated)
        QSKIP("Needs pipewire and wireplumber");
    SweepRecorder recorder;
    QSignalSpy finished(&recorder, &SweepRecorder::finished);
    QSignalSpy failed(&recorder, &SweepRecorder::failed);
    SweepSpec spec;
    spec.seconds = 1;
    QVERIFY(recorder.start({"room.sink", "room.mic", SweepRecorder::Channel::Both, 48000, makeSweep(spec)}));
    QVERIFY(!recorder.start({"room.sink", "room.mic", SweepRecorder::Channel::Both, 48000, makeSweep(spec)}));
    QTest::qWait(700);
    recorder.cancel();
    QVERIFY(!recorder.running());
    QTest::qWait(300);
    QCOMPARE(finished.size() + failed.size(), 0);
    QVERIFY(recorder.start({"room.sink", "room.mic", SweepRecorder::Channel::Both, 48000, makeSweep(spec)}));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 8000);
}

void SweepTests::neverPlaysLouderThanItsLimit() {
    if (!m_simulated)
        QSKIP("Needs pipewire and wireplumber");
    // A constant far over full scale; the room passes DC at a quarter.
    const Outcome outcome = run("room.sink", "room.mic", QVector<float>(24000, 10.0f));
    QVERIFY2(outcome.error.isEmpty(), qPrintable(outcome.error));
    // Settled part, away from the ringing at each end.
    const float level = outcome.recording[outcome.lead + 20000];
    QVERIFY2(level > 0.05f && level < SweepRecorder::kLoudest * 0.25f * 1.1f,
             qPrintable(QString::number(level)));
}

QTEST_GUILESS_MAIN(SweepTests)

#include "sweep_tests.moc"
