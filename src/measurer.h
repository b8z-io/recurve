// Everything behind the Measure panel: which devices to use, one sweep per
// speaker at each position, and the correction worked out from all of them.
#pragma once

#include "correction.h"
#include "recorder.h"
#include "room.h"
#include "sweep.h"
#include "timing.h"

#include <optional>

#include <QJsonObject>
#include <QMap>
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

    // "idle", "waiting" (about to start), "left", "right" or "timing" (playing)
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    // Not empty when a position waits for keep() or a new measure().
    Q_PROPERTY(QString question READ question NOTIFY questionChanged)
    Q_PROPERTY(QString questionHint READ questionHint NOTIFY questionChanged)
    // About the last position: is the level right?
    Q_PROPERTY(QString advice READ advice NOTIFY resultChanged)
    Q_PROPERTY(int positions READ positions NOTIFY resultChanged)

    Q_PROPERTY(QString target READ target WRITE setTarget NOTIFY targetChanged) // "flat", "warm", "harman"
    Q_PROPERTY(double bassDb READ bassDb WRITE setBassDb NOTIFY targetChanged)
    Q_PROPERTY(double trebleDb READ trebleDb WRITE setTrebleDb NOTIFY targetChanged)
    Q_PROPERTY(double softenDb READ softenDb WRITE setSoftenDb NOTIFY targetChanged)
    Q_PROPERTY(double strength READ strength WRITE setStrength NOTIFY targetChanged) // percent
    // Correct above the bass too, from the sweeps taken up close.
    Q_PROPERTY(bool fullRange READ fullRange WRITE setFullRange NOTIFY targetChanged)
    Q_PROPERTY(bool leftClose READ leftClose NOTIFY resultChanged)
    Q_PROPERTY(bool rightClose READ rightClose NOTIFY resultChanged)
    // "off", "align" (left with right) or "full" (also lows with highs).
    Q_PROPERTY(QString timing READ timing WRITE setTiming NOTIFY targetChanged)
    Q_PROPERTY(bool canTime READ canTime CONSTANT)
    // The unsmoothed spectrum behind the curves.
    Q_PROPERTY(bool showFft READ showFft WRITE setShowFft NOTIFY targetChanged)
    // Correct each speaker by itself, or both alike.
    Q_PROPERTY(bool separate READ separate WRITE setSeparate NOTIFY targetChanged)
    Q_PROPERTY(QVariantMap result READ result NOTIFY resultChanged)
    // The room without any correction, for whatever is playing: measured for
    // "left", "right" and "both", and wanted. Empty before a measurement.
    Q_PROPERTY(QVariantMap seat READ seat NOTIFY resultChanged)
    // The room's sizes, as roomToJson() has them, and what they explain.
    Q_PROPERTY(QVariantMap room READ room NOTIFY roomChanged)
    Q_PROPERTY(QVariantMap place READ place NOTIFY roomChanged)
    Q_PROPERTY(bool canUndoRoom READ canUndoRoom NOTIFY roomChanged)

public:
    // Tests pass their own file; empty means the user's.
    explicit Measurer(QObject *parent = nullptr, QString file = {});
    ~Measurer() override;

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
    QString questionHint() const;
    QString advice() const { return m_advice; }
    int positions() const { return int(m_positions.size()); }

    QString target() const;
    void setTarget(const QString &target);
    double bassDb() const { return m_settings.target.bassDb; }
    void setBassDb(double gain);
    double trebleDb() const { return m_settings.trebleDb; }
    void setTrebleDb(double gain);
    double softenDb() const { return m_settings.softenDb; }
    void setSoftenDb(double cut);
    double strength() const { return 100.0 * m_settings.strength; }
    void setStrength(double percent);
    bool fullRange() const { return m_fullRange; }
    void setFullRange(bool full);
    bool leftClose() const { return !m_close[0].isEmpty(); }
    bool rightClose() const { return !m_close[1].isEmpty(); }
    QString timing() const { return m_timingMode; }
    void setTiming(const QString &mode);
    bool showFft() const { return m_showFft; }
    void setShowFft(bool show);
    bool canTime() const { return m_canTime; }
    void setCanTime(bool can) { m_canTime = can; }
    bool separate() const { return m_separate; }
    void setSeparate(bool separate);

    // ok, error, bands, preamp, before and after (mean error in dB), and curves:
    // one map for both speakers, or a left and a right one, each with measured,
    // wanted and corrected, evenly spaced from 20 Hz to 20 kHz. Each also has
    // hints and filters (see analysis.h), each filter's own curve in parts, the
    // speaker up close, fft (see FineSpectrum), noise, decay, echoes, and late and lateAfter in ms with steady from 0
    // to 1. Beside curves: timing, what it does in words and numbers.
    QVariantMap result() const { return m_result; }
    QVariantMap seat() const { return m_seat; }
    QVariantMap room() const { return roomToJson(m_room).toVariantMap(); }
    QVariantMap place() const { return m_place; }
    // The whole room as JSON text; whatever does not fit is pushed inside.
    Q_INVOKABLE void setRoom(const QString &json);
    // A room file; the room before it can be had back until this one is in use.
    Q_INVOKABLE void openRoom(const QUrl &file);
    Q_INVOKABLE void saveRoom(const QUrl &file);
    Q_INVOKABLE void undoRoom();
    bool canUndoRoom() const { return m_roomBefore.has_value(); }
    const Correction &correction() const { return m_correction; }
    const Correction &rightCorrection() const { return m_right; }
    const Timing &correctionTiming() const { return m_timing; }

    Q_INVOKABLE void refreshDevices();
    Q_INVOKABLE void loadCalibration(const QUrl &url);
    Q_INVOKABLE void clearCalibration();
    // Left, then right, as one more position.
    Q_INVOKABLE void measure();
    // One speaker with the microphone about 50 cm in front of it.
    Q_INVOKABLE void measureClose(const QString &side);
    // Plays the correction and measures what became of it, at the first position.
    Q_INVOKABLE void check();
    // Everything there is, for a closer look elsewhere. Returns where it went.
    Q_INVOKABLE QString saveReport(const QString &folder = {});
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
    void addClose(int side, const SweepResult &sweep);
    void addCheck(const SweepResult &left, const SweepResult &right);
    void setGap(const Gap &gap);
    // What the check plays: the sweep as the correction would change it.
    QVector<float> corrected(const QVector<float> &sound, bool right) const;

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
    void roomChanged();
    void roomFileFailed(const QString &why);
    void ready(const QString &name, const QVector<Band> &bands, const QVector<Band> &right,
               double preamp, const Timing &timing);

private:
    // Without the microphone's calibration, so that can still change.
    struct Position {
        Response left, right;
        QVector<float> leftImpulse, rightImpulse; // empty when from an older version
    };
    enum class Job { Position, Close, Check };

    void setState(const QString &state, const QString &error = {});
    void ask(const QString &question);
    void begin(Job job);
    void forgetCheck();
    void playNext();
    void onFinished(const QVector<float> &recording, int lead);
    void workOut();
    void workOutTiming();
    QVariantList drumHit(bool right) const;
    void workOutPlace();
    QVariantMap explain(bool right, const Correction &correction, const CorrectionSettings &settings) const;
    Response calibrated(Response response) const;
    const MicCalibration calibration() const;
    bool readyToMeasure();
    QString impulseFile() const { return m_file + ".impulses"; }
    void saveImpulses() const;
    QJsonObject toJson() const;
    void load();
    void save() const;

    QString m_file;
    QVariantList m_outputs, m_microphones;
    QString m_output, m_microphone;
    // Each microphone has its own, by its name.
    struct MicFile {
        QString path;
        MicCalibration calibration;
    };
    QMap<QString, MicFile> m_calibrations;
    // The microphone everything so far was measured with.
    QString m_measuredWith;
    bool m_showFft = false;
    double m_levelDb = -30.0;

    SweepRecorder m_recorder;
    SweepSpec m_spec;
    SweepResult m_left, m_rightSweep;
    SweepResult m_askedLeft, m_askedRight; // while there is a question
    bool m_keepsDoubts = false;
    QTimer m_wait, m_workOut, m_saveSoon;
    int m_startDelay = 3000;
    QString m_state = QStringLiteral("idle");
    QString m_error, m_question, m_advice;
    double m_progress = 0.0;

    QVector<Position> m_positions;
    CorrectionSettings m_settings;
    bool m_separate = true;
    Correction m_correction; // the left speaker, or both
    Correction m_right;      // only when separate
    Job m_job = Job::Position;
    int m_closeSide = 0;
    Response m_close[2];
    Gap m_gap;
    bool m_fullRange = true;
    bool m_canTime = true;
    double m_warmBass = 3.5, m_harmanBass = 6.6;
    QString m_timingMode = QStringLiteral("full");
    Timing m_timing; // what apply() hands over
    // From the impulse responses, for each speaker.
    struct Lined {
        Lateness before, after;
        QVector<double> later;
        double from = 0.0, to = 0.0; // spread() at a typical position
        bool worth = false;
        LateBass latest; // before
        double latestAfter = 0.0; // the same note, lined up
        double lowestHz = 60.0;   // below it the speakers give up
    };
    Lined m_lined[2];
    Response m_checked[2];
    Lateness m_checkedLate[2];
    QVariantMap m_result, m_seat;
    Room m_room; // stays when starting over: walls do not move
    std::optional<Room> m_roomBefore; // opening a file
    QVariantMap m_place;
};
