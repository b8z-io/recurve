// Recurve against the real thing: Equalizer APO's own engine, run by its
// Benchmark tool on a file, and WASAPI through a virtual cable. CI sets both
// up. Changes this machine's Equalizer APO settings, so it only runs when
// RECURVE_APO names an unpacked copy that the registry points at.
#include <QtTest>

#include <cmath>
#include <cstring>

#include "backend.h"
#include "devices.h"
#include "dsp.h"
#include "recorder.h"
#include "sweep.h"
#include "timing.h"

namespace {

Band peak(double freq, double gain, double q) { return {true, BandType::Peaking, freq, gain, q}; }

const QVector<Band> kLeft{peak(60, -9, 4), peak(4000, -3, 2), {true, BandType::HighShelf, 4000, 3, kShelfQ}};
const QVector<Band> kRight{peak(180, -12, 4), peak(1000, 2, 1), {true, BandType::LowShelf, 105, -4, 0.5}};
constexpr double kPreamp = -4.5;

QString apo() { return qEnvironmentVariable("RECURVE_APO"); }
QString config(const char *name) { return apo() + "/config/" + name; }

QByteArray contents(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("(cannot read)");
}

bool put(const QString &path, const QByteArray &text) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(text) == text.size();
}

void little(QByteArray &out, quint32 value, int bytes) {
    for (int i = 0; i < bytes; ++i)
        out.append(char(value >> (8 * i)));
}

} // namespace

class WindowsTests : public QObject {
    Q_OBJECT

private slots:
    void takesOverTheSampleSettings();
    void asksBeforeTouchingOtherSettings();
    void eachSpeakerGetsItsOwnCurve();
    void linesUpTheSpeakers();
    void sweepsThroughWasapi_data();
    void sweepsThroughWasapi();
    void takesTurns();
    void stopsAtOnce();

private:
    // Largest difference from the bands on one channel, in dB.
    double difference(int channel, const QVector<Band> &bands, double preamp);
    // The impulse response of one channel; empty when that failed.
    SweepResult through(int channel);
    bool cable(QString *output, QString *input);
};

void WindowsTests::takesOverTheSampleSettings() {
    if (apo().isEmpty())
        QSKIP("Needs RECURVE_APO");
    const QByteArray sample = contents(config("config.txt"));
    Backend backend;
    QCOMPARE(backend.engineState(), QString("fresh"));
    QVERIFY(!QFile::exists(config("recurve.txt")));
    backend.startEngine();
    QCOMPARE(contents(config("config.txt")), QByteArray("Include: recurve.txt\r\n"));
    QCOMPARE(contents(config("config-before-recurve.txt")), sample);
    QTRY_VERIFY(QFile::exists(config("recurve.txt")));
    // Installed, but on no output of this machine.
    QVERIFY2(backend.engineState() == "device" || backend.engineState() == "live", qPrintable(backend.engineState()));
}

void WindowsTests::asksBeforeTouchingOtherSettings() {
    if (apo().isEmpty())
        QSKIP("Needs RECURVE_APO");
    const QByteArray theirs = "Preamp: -7 dB\r\nInclude: peace.txt\r\n";
    QVERIFY(put(config("config.txt"), theirs));
    Backend backend;
    QCOMPARE(backend.engineState(), QString("theirs"));
    backend.setPreamp(-3);
    QTest::qWait(300);
    QCOMPARE(contents(config("config.txt")), theirs);
    backend.keepOtherSettings();
    QCOMPARE(contents(config("config.txt")), "Include: recurve.txt\r\n" + theirs);
    QCOMPARE(contents(config("config-before-recurve-2.txt")), theirs);

    QVERIFY(put(config("config.txt"), theirs));
    Backend again;
    again.startEngine();
    QCOMPARE(contents(config("config.txt")), QByteArray("Include: recurve.txt\r\n"));
}

SweepResult WindowsTests::through(int channel) {
    SweepSpec spec;
    spec.seconds = 2.0;
    spec.levelDb = -3.0;
    const int lead = spec.rate / 2;
    QVector<float> sound(lead, 0.0f);
    sound += makeSweep(spec);
    sound.resize(sound.size() + 2 * spec.rate); // zeroes

    // Both channels carry the sweep.
    QByteArray wav = "RIFF";
    const quint32 bytes = quint32(sound.size()) * 8;
    little(wav, 36 + bytes, 4);
    wav += "WAVEfmt ";
    little(wav, 16, 4);
    little(wav, 3, 2); // float
    little(wav, 2, 2);
    little(wav, 48000, 4);
    little(wav, 48000 * 8, 4);
    little(wav, 8, 2);
    little(wav, 32, 2);
    wav += "data";
    little(wav, bytes, 4);
    for (const float value : std::as_const(sound)) {
        wav.append(reinterpret_cast<const char *>(&value), 4);
        wav.append(reinterpret_cast<const char *>(&value), 4);
    }
    const QTemporaryDir folder;
    if (!put(folder.filePath("in.wav"), wav))
        return {};
    QProcess benchmark;
    benchmark.setProcessChannelMode(QProcess::MergedChannels);
    benchmark.start(apo() + "/Benchmark.exe", {"--nopause", "-v", "-i", folder.filePath("in.wav"), "-o",
                                               folder.filePath("out.wav")});
    benchmark.waitForFinished(30000);
    const QByteArray said = benchmark.readAll();
    const QByteArray out = contents(folder.filePath("out.wav"));
    const qsizetype start = out.indexOf("data") + 8;
    if (benchmark.exitCode() != 0 || start < 44 || said.contains("clipped")) {
        qWarning().noquote() << said;
        return {};
    }
    QVector<float> heard;
    for (qsizetype at = start + channel * 2; at + 1 < out.size(); at += 4) {
        qint16 value;
        std::memcpy(&value, out.constData() + at, 2);
        heard.append(float(value) / 32768.0f);
    }
    heard.resize(sound.size());
    const SweepResult result = analyseSweep(heard, lead, spec);
    if (!result.ok)
        qWarning().noquote() << result.error << said;
    return result;
}

double WindowsTests::difference(int channel, const QVector<Band> &bands, double preamp) {
    const SweepResult result = through(channel);
    if (!result.ok)
        return 999;
    double worst = 0;
    for (double freq = 25; freq < 18000; freq *= 1.1)
        worst = std::max(worst, std::abs(impulseMagnitudeDb(result.impulse, 48000, freq)
                                         - responseDb(bands, preamp, false, 48000, freq)));
    return worst;
}

void WindowsTests::eachSpeakerGetsItsOwnCurve() {
    if (apo().isEmpty())
        QSKIP("Needs RECURVE_APO");
    Backend backend;
    backend.adoptCorrection("Split", kLeft, kRight, kPreamp);
    QTRY_VERIFY(contents(config("recurve.txt")).contains("Channel: R"));
    const double left = difference(0, kLeft, kPreamp), right = difference(1, kRight, kPreamp);
    qInfo("left within %.3f dB, right within %.3f dB", left, right);
    QVERIFY(left < 0.2);
    QVERIFY(right < 0.2);
    // The measurement can tell them apart.
    QVERIFY(difference(1, kLeft, kPreamp) > 3);

    backend.setBypass(true);
    QTRY_VERIFY(!contents(config("recurve.txt")).contains("Filter"));
    QVERIFY(difference(0, {}, backend.bypassDb()) < 0.1);
    backend.setFair(false);
    QTRY_VERIFY(!contents(config("recurve.txt")).contains("Preamp"));
    QVERIFY(difference(0, {}, 0) < 0.1);
    backend.setFair(true);
}

// The phase filters and the delay, as Equalizer APO itself plays them.
void WindowsTests::linesUpTheSpeakers() {
    if (apo().isEmpty())
        QSKIP("Needs RECURVE_APO");
    Timing timing;
    for (int i = 0; i < 240; ++i) {
        const double freq = 20.0 * std::pow(2.0, i / 24.0);
        timing.left.append(freq > 40 && freq < 300 ? -4.0 * std::sin(M_PI * std::log(freq / 40) / std::log(300 / 40.0)) : 0.0);
        timing.right.append(0.0);
    }
    timing.rightDelayMs = 0.5;
    timing.leftTrimDb = -2.0;
    Backend backend;
    backend.adoptCorrection("Timed", kLeft, kRight, kPreamp, timing);
    QTRY_VERIFY(contents(config("recurve.txt")).contains("Convolution"));
    QCOMPARE(QDir(apo() + "/config").entryList({"recurve-phase-*.wav"}).size(), 12);
    // The level is what it would be without.
    const double left = difference(0, kLeft, kPreamp - 2.0), right = difference(1, kRight, kPreamp);
    qInfo("with timing: left within %.3f dB, right within %.3f dB", left, right);
    QVERIFY(left < 0.6);
    QVERIFY(right < 0.4);
    // Bass around 110 Hz comes 4 ms sooner on the left.
    const auto late = [&](int channel) {
        const SweepResult result = through(channel);
        return lateness({result.impulse.mid(result.peakIndex - kKeptBefore, kKeptLength)}, 48000).ms[59];
    };
    const double sooner = late(1) - late(0);
    qInfo("110 Hz comes %.2f ms sooner", sooner);
    QVERIFY(std::abs(sooner - 4.0) < 1.0);

    // Turned off, and gone with the correction it belonged to.
    backend.setTimed(false);
    QTRY_VERIFY(!contents(config("recurve.txt")).contains("Convolution"));
    backend.setTimed(true);
    QTRY_VERIFY(contents(config("recurve.txt")).contains("Convolution"));
}

// Chirps from the left speaker, the right and the left again.
void WindowsTests::takesTurns() {
    QString output, input;
    if (!cable(&output, &input))
        QSKIP("Needs a virtual cable");
    const Turns turns = makeTurns(48000, -20);
    SweepRecorder recorder;
    QSignalSpy finished(&recorder, &SweepRecorder::finished), failed(&recorder, &SweepRecorder::failed);
    for (int attempt = 0; attempt < 5 && finished.isEmpty(); ++attempt) {
        failed.clear();
        SweepRecorder::Request request{output, input, SweepRecorder::Channel::Turns, 48000, turns.sound};
        request.rightFrom = turns.rightFrom;
        request.rightTo = turns.rightTo;
        recorder.start(request);
        QTRY_VERIFY_WITH_TIMEOUT(finished.size() + failed.size() == 1, 20000);
    }
    QVERIFY(!finished.isEmpty());
    // The microphone here hears the left channel only.
    const auto recording = finished[0][0].value<QVector<float>>();
    const int lead = finished[0][1].toInt(), third = turns.sound.size() / 3;
    const auto loudest = [&](int from, int to) {
        float value = 0;
        for (int i = from; i < to; ++i)
            value = std::max(value, std::abs(recording[i]));
        return value;
    };
    QVERIFY(loudest(lead, lead + third) > 0.05f);
    QVERIFY(loudest(lead + 2 * third, recording.size()) > 0.05f);
    QVERIFY(loudest(lead + turns.rightFrom + 9600, lead + turns.rightTo - 9600) < 0.001f);
}

bool WindowsTests::cable(QString *output, QString *input) {
    const AudioDevices devices = audioDevices();
    for (const QVariant &device : devices.outputs) {
        qInfo().noquote() << "output" << device.toMap().value("description").toString();
        // Not its 16-channel twin, which loses stretches of sound.
        const QString name = device.toMap().value("description").toString();
        if (name.contains("VB-Audio") && !name.contains("16"))
            *output = device.toMap().value("name").toString();
    }
    for (const QVariant &device : devices.microphones) {
        qInfo().noquote() << "input" << device.toMap().value("description").toString();
        if (device.toMap().value("description").toString().contains("VB-Audio"))
            *input = device.toMap().value("name").toString();
    }
    return !output->isEmpty() && !input->isEmpty();
}

void WindowsTests::sweepsThroughWasapi_data() {
    QTest::addColumn<int>("channel");
    // The microphone is taken from its first channel, so the right speaker
    // must not be heard: that is what proves the channels are not mixed up.
    // More than once: lost stretches come and go.
    for (const char *name : {"left", "left again", "left once more", "left 4", "left 5", "left 6"})
        QTest::newRow(name) << int(SweepRecorder::Channel::Left);
    QTest::newRow("right") << int(SweepRecorder::Channel::Right);
}

void WindowsTests::sweepsThroughWasapi() {
    QFETCH(int, channel);
    QString output, input;
    if (!cable(&output, &input)) {
        if (qEnvironmentVariableIsSet("RECURVE_CABLE"))
            QFAIL("The virtual cable is missing");
        QSKIP("Needs a virtual cable");
    }
    SweepSpec spec;
    spec.seconds = 2.0;
    // This machine is shared and the cable is software, so a stretch may get
    // lost. Then Recurve has to say so; it must never pass for a good sweep.
    double level = 0, worst = 0;
    SweepResult result;
    for (int attempt = 0; attempt < 5 && (!result.ok || !result.doubt.isEmpty() || worst >= 0.5); ++attempt) {
        SweepRecorder recorder;
        QSignalSpy finished(&recorder, &SweepRecorder::finished), failed(&recorder, &SweepRecorder::failed);
        recorder.start({output, input, SweepRecorder::Channel(channel), spec.rate, makeSweep(spec)});
        QTRY_VERIFY_WITH_TIMEOUT(finished.size() + failed.size() == 1, 20000);
        if (!failed.isEmpty()) {
            const QString why = failed[0][0].toString();
            qInfo().noquote() << "refused:" << why;
            QVERIFY2(why.contains("broke up"), qPrintable(why));
            continue;
        }
        const auto recording = finished[0][0].value<QVector<float>>();
        if (channel == int(SweepRecorder::Channel::Right)) {
            float loudest = 0;
            for (const float value : recording)
                loudest = std::max(loudest, std::abs(value));
            QVERIFY(loudest < 0.001f);
            return;
        }
        result = analyseSweep(recording, finished[0][1].toInt(), spec);
        // Kept for a look when something is wrong with it.
        const QString folder = qEnvironmentVariable("RECURVE_RECORDINGS");
        if (!folder.isEmpty())
            put(QStringLiteral("%1/%2-%3.f32").arg(folder, QString(QTest::currentDataTag()).replace(' ', '-')).arg(attempt),
                QByteArray(reinterpret_cast<const char *>(recording.constData()), recording.size() * qsizetype(sizeof(float))));
        QVERIFY2(result.ok, qPrintable(result.error));
        if (!result.doubt.isEmpty())
            qInfo().noquote() << "in doubt:" << result.doubt;
        // Too short a gap to notice still bends the curve a little.
        level = impulseMagnitudeDb(result.impulse, spec.rate, 1000);
        worst = 0;
        for (double freq = 25; freq < 18000; freq *= 1.1)
            worst = std::max(worst, std::abs(impulseMagnitudeDb(result.impulse, spec.rate, freq) - level));
    }
    QVERIFY(result.ok && result.doubt.isEmpty());
    qInfo("flat within %.3f dB, at %.1f dB", worst, level);
    QVERIFY(worst < 0.5);
    // Never louder than asked for.
    QVERIFY(level < 0.1);
}

void WindowsTests::stopsAtOnce() {
    QString output, input;
    if (!cable(&output, &input))
        QSKIP("Needs a virtual cable");
    SweepRecorder recorder;
    QSignalSpy finished(&recorder, &SweepRecorder::finished), failed(&recorder, &SweepRecorder::failed);
    recorder.start({output, input, SweepRecorder::Channel::Left, 48000, makeSweep({})});
    QTest::qWait(1200);
    QElapsedTimer clock;
    clock.start();
    recorder.cancel();
    QVERIFY(clock.elapsed() < 200);
    QTest::qWait(300);
    QVERIFY(finished.isEmpty() && failed.isEmpty());

    // A device that is not there is refused, not replaced by another.
    recorder.start({"{0.0.0.00000000}.{00000000-0000-0000-0000-000000000000}", input, SweepRecorder::Channel::Left,
                    48000, makeSweep({})});
    QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 5000);
}

QTEST_MAIN(WindowsTests)

#include "windows_tests.moc"
