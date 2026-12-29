// Plays a sound through one chosen output while recording one chosen input.
// The sweep goes straight to the hardware and past Recurve's own correction.
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <QVector>

#include <memory>

class SweepRecorder : public QObject {
    Q_OBJECT

public:
    enum class Channel { Both, Left, Right, Turns };

    struct Request {
        QString sink;   // the output, by its name in audioDevices()
        QString source; // the microphone, likewise
        Channel channel = Channel::Both;
        int rate = 48000;
        QVector<float> sound;
        // With Channel::Turns: samples from here to there come from the right
        // speaker, the others from the left.
        int rightFrom = 0, rightTo = 0;
    };

    struct Run; // recorder_run.h

    // Nothing louder than this is ever played, whatever is asked for.
    static constexpr float kLoudest = 0.5f; // -6 dBFS
    static constexpr double kLeadSeconds = 0.5;
    static constexpr double kTailSeconds = 2.0; // arrival, decay, then a stretch of noise

    explicit SweepRecorder(QObject *parent = nullptr);
    ~SweepRecorder() override;

    // False, with failed() emitted, when it could not start.
    bool start(const Request &request);
    // Silent within a few milliseconds. Emits nothing further.
    void cancel();
    bool running() const { return m_run != nullptr; }

signals:
    // progress from 0 to 1, and the loudest sample since the last report.
    void progressed(double progress, double peakDb);
    // recording begins with `lead` samples taken before the sound started.
    void finished(const QVector<float> &recording, int lead);
    void failed(const QString &message);

private:
    static std::unique_ptr<Run> makeRun(); // the platform's
    void check();
    void fail(const QString &message);

    std::unique_ptr<Run> m_run;
    QTimer m_check;
};
