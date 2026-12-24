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
    void probe();
    void sweepsThroughWasapi_data();
    void sweepsThroughWasapi();
    void stopsAtOnce();

private:
    // Largest difference from the bands on one channel, in dB.
    double difference(int channel, const QVector<Band> &bands, double preamp);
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

double WindowsTests::difference(int channel, const QVector<Band> &bands, double preamp) {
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
        return 999;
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
        return 999;
    }
    QVector<float> heard;
    for (qsizetype at = start + channel * 2; at + 1 < out.size(); at += 4) {
        qint16 value;
        std::memcpy(&value, out.constData() + at, 2);
        heard.append(float(value) / 32768.0f);
    }
    heard.resize(sound.size());
    const SweepResult result = analyseSweep(heard, lead, spec);
    if (!result.ok) {
        qWarning().noquote() << result.error << said;
        return 999;
    }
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
    QVERIFY(difference(0, {}, 0) < 0.1);
}

bool WindowsTests::cable(QString *output, QString *input) {
    const AudioDevices devices = audioDevices();
    for (const QVariant &device : devices.outputs) {
        qInfo().noquote() << "output" << device.toMap().value("description").toString();
        if (device.toMap().value("description").toString().contains("VB-Audio"))
            *output = device.toMap().value("name").toString();
    }
    for (const QVariant &device : devices.microphones) {
        qInfo().noquote() << "input" << device.toMap().value("description").toString();
        if (device.toMap().value("description").toString().contains("VB-Audio"))
            *input = device.toMap().value("name").toString();
    }
    return !output->isEmpty() && !input->isEmpty();
}

// Where the recording departs from what was played.
void WindowsTests::probe() {
    QString output, input;
    if (!cable(&output, &input))
        QSKIP("Needs a virtual cable");
    qputenv("RECURVE_SWEEP_LOG", "1");
    for (int round = 0; round < 6; ++round) {
        if (round % 2)
            qputenv("RECURVE_SHARED_MIC", "1");
        else
            qunsetenv("RECURVE_SHARED_MIC");
        SweepSpec spec;
        spec.seconds = 2.0;
        const QVector<float> sound = makeSweep(spec);
        SweepRecorder recorder;
        QSignalSpy finished(&recorder, &SweepRecorder::finished), failed(&recorder, &SweepRecorder::failed);
        recorder.start({output, input, SweepRecorder::Channel::Left, spec.rate, sound});
        QTRY_VERIFY_WITH_TIMEOUT(finished.size() + failed.size() == 1, 20000);
        if (!failed.isEmpty()) {
            qInfo().noquote() << failed[0][0].toString();
            continue;
        }
        const auto heard = finished[0][0].value<QVector<float>>();
        // Follow the delay in steps of 20 ms by correlation.
        QStringList delays;
        const int block = 960;
        for (int at = 9600; at + block < sound.size(); at += 9600) {
            double best = -1;
            int where = 0;
            for (int lag = 0; at + block + lag < heard.size() && lag < 60000; ++lag) {
                double sum = 0, power = 1e-12, own = 1e-12;
                for (int i = 0; i < block; i += 1) {
                    sum += sound[at + i] * heard[at + i + lag];
                    power += heard[at + i + lag] * heard[at + i + lag];
                    own += sound[at + i] * sound[at + i];
                }
                const double match = sum / std::sqrt(power * own);
                if (match > best) {
                    best = match;
                    where = lag;
                }
            }
            delays << QString("%1(%2)").arg(where).arg(best, 0, 'f', 3);
        }
        qInfo().noquote() << "delays" << delays.join(' ');
    }
    qunsetenv("RECURVE_SWEEP_LOG");
    qunsetenv("RECURVE_SHARED_MIC");
}

void WindowsTests::sweepsThroughWasapi_data() {
    QTest::addColumn<int>("channel");
    // The microphone is taken from its first channel, so the right speaker
    // must not be heard: that is what proves the channels are not mixed up.
    QTest::newRow("left") << int(SweepRecorder::Channel::Left);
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
    SweepRecorder recorder;
    QSignalSpy finished(&recorder, &SweepRecorder::finished), failed(&recorder, &SweepRecorder::failed);
    recorder.start({output, input, SweepRecorder::Channel(channel), spec.rate, makeSweep(spec)});
    QTRY_VERIFY_WITH_TIMEOUT(finished.size() + failed.size() == 1, 20000);
    QVERIFY2(failed.isEmpty(), qPrintable(failed.value(0).value(0).toString()));
    const auto recording = finished[0][0].value<QVector<float>>();
    float loudest = 0;
    for (const float value : recording)
        loudest = std::max(loudest, std::abs(value));
    qInfo("loudest %.1f dBFS", 20 * std::log10(std::max(loudest, 1e-9f)));
    if (channel == int(SweepRecorder::Channel::Right)) {
        QVERIFY(loudest < 0.001f);
        return;
    }
    const SweepResult result = analyseSweep(recording, finished[0][1].toInt(), spec);
    QVERIFY2(result.ok, qPrintable(result.error));
    const double level = impulseMagnitudeDb(result.impulse, spec.rate, 1000);
    double worst = 0;
    for (double freq = 25; freq < 18000; freq *= 1.1)
        worst = std::max(worst, std::abs(impulseMagnitudeDb(result.impulse, spec.rate, freq) - level));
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
