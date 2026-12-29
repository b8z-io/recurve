// Everything behind the Measure panel: which devices to use, one sweep per
// speaker at each position, and the correction worked out from all of them.
#pragma once

#include "correction.h"
#include "recorder.h"
#include "sweep.h"

#include <QObject>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

class Measurer : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList outputs READ outputs NOTIFY devicesChanged)
    Q_PROPERTY(QVariantList microphones READ microphones NOTIFY devicesChanged)
    Q_PROPERTY(QString output READ output WRITE setOutput NOTIFY setupChanged)
    Q_PROPERTY(QString microphone READ microphone WRITE setMicrophone NOTIFY setupChanged)
    Q_PROPERTY(QString calibrationName READ calibrationName NOTIFY setupChanged)
    Q_PROPERTY(double levelDb READ levelDb WRITE setLevelDb NOTIFY setupChanged)

    // "idle", "waiting" (about to start), "left" or "right" (playing)
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    // Not empty when a position waits for keep() or a new measure().
    Q_PROPERTY(QString question READ question NOTIFY questionChanged)
    // About the last position: is the level right?
    Q_PROPERTY(QString advice READ advice NOTIFY resultChanged)
    Q_PROPERTY(int positions READ positions NOTIFY resultChanged)

    Q_PROPERTY(QString target READ target WRITE setTarget NOTIFY targetChanged) // "flat", "harman"
    Q_PROPERTY(double bassDb READ bassDb WRITE setBassDb NOTIFY targetChanged)
    Q_PROPERTY(double trebleDb READ trebleDb WRITE setTrebleDb NOTIFY targetChanged)
    // Correct each speaker by itself, or both alike.
    Q_PROPERTY(bool separate READ separate WRITE setSeparate NOTIFY targetChanged)
    Q_PROPERTY(QVariantMap result READ result NOTIFY resultChanged)

public:
    // Tests pass their own file; empty means the user's.
    explicit Measurer(QObject *parent = nullptr, QString file = {});

    static constexpr double kQuietestDb = -45.0;
    static constexpr double kLoudestDb = -12.0;

    QVariantList outputs() const { return m_outputs; }
    QVariantList microphones() const { return m_microphones; }
    QString output() const { return m_output; }
    void setOutput(const QString &name);
    QString microphone() const { return m_microphone; }
    void setMicrophone(const QString &name);
    QString calibrationName() const;
    double levelDb() const { return m_levelDb; }
    void setLevelDb(double level);

    QString state() const { return m_state; }
    bool busy() const { return m_state != QLatin1String("idle"); }
    double progress() const { return m_progress; }
    QString error() const { return m_error; }
    QString question() const { return m_question; }
    QString advice() const { return m_advice; }
    int positions() const { return int(m_positions.size()); }

    QString target() const;
    void setTarget(const QString &target);
    double bassDb() const { return m_settings.target.bassDb; }
    void setBassDb(double gain);
    double trebleDb() const { return m_settings.trebleDb; }
    void setTrebleDb(double gain);
    bool separate() const { return m_separate; }
    void setSeparate(bool separate);

    // ok, error, bands, preamp, before and after (mean error in dB), and curves:
    // one map for both speakers, or a left and a right one, each with measured,
    // wanted and corrected, evenly spaced from 20 Hz to 20 kHz.
    QVariantMap result() const { return m_result; }
    const Correction &correction() const { return m_correction; }
    const Correction &rightCorrection() const { return m_right; }

    Q_INVOKABLE void refreshDevices();
    Q_INVOKABLE void loadCalibration(const QUrl &url);
    Q_INVOKABLE void clearCalibration();
    // Left, then right, as one more position.
    Q_INVOKABLE void measure();
    // Silent at once; the position being measured is dropped.
    Q_INVOKABLE void stop();
    // Accepts the position in question, and others like it until startOver():
    // the room does not change between them.
    Q_INVOKABLE void keep();
    Q_INVOKABLE void removeLast();
    Q_INVOKABLE void startOver();
    // Hands the correction over through ready().
    Q_INVOKABLE void apply();

    // Adds the two sweeps of one position, or asks first if one is in doubt.
    void review(const SweepResult &left, const SweepResult &right);
    // The two sweeps of one position, from analyseSweep().
    void addPosition(const SweepResult &left, const SweepResult &right);

    void setStartDelay(int milliseconds) { m_startDelay = milliseconds; }

    // Real devices in `pactl --format=json list sinks` or `sources`.
    static QVariantList devicesFromJson(const QByteArray &json, bool sinks);

signals:
    void devicesChanged();
    void setupChanged();
    void stateChanged();
    void questionChanged();
    void progressChanged();
    void targetChanged();
    void resultChanged();
    void ready(const QString &name, const QVector<Band> &bands, const QVector<Band> &right,
               double preamp);

private:
    // Without the microphone's calibration, so that can still change.
    struct Position {
        Response left, right;
    };

    void setState(const QString &state, const QString &error = {});
    void ask(const QString &question);
    void playNext();
    void onFinished(const QVector<float> &recording, int lead);
    void workOut();
    void load();
    void save() const;

    QString m_file;
    QVariantList m_outputs, m_microphones;
    QString m_output, m_microphone, m_calibrationPath;
    MicCalibration m_calibration;
    double m_levelDb = -30.0;

    SweepRecorder m_recorder;
    SweepSpec m_spec;
    SweepResult m_left;
    SweepResult m_askedLeft, m_askedRight; // while there is a question
    bool m_keepsDoubts = false;
    QTimer m_wait, m_workOut;
    int m_startDelay = 3000;
    QString m_state = QStringLiteral("idle");
    QString m_error, m_question, m_advice;
    double m_progress = 0.0;

    QVector<Position> m_positions;
    CorrectionSettings m_settings;
    bool m_separate = true;
    Correction m_correction; // the left speaker, or both
    Correction m_right;      // only when separate
    QVariantMap m_result;
};
