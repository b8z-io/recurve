// Everything the window works with: the band list, presets, importing REW,
// and keeping the running PipeWire graph in step with it.
#pragma once

#include "band.h"
#include "presets.h"
#include "rew.h"

#include <QAbstractListModel>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVector>

class AudioEngine;

class BandModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum Roles {
        EnabledRole = Qt::UserRole + 1,
        TypeRole,
        FreqRole,
        GainRole,
        QRole,
        ActiveRole,
        NumberRole,
    };

    explicit BandModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role) override;
    QHash<int, QByteArray> roleNames() const override;

    const QVector<Band> &bands() const { return m_bands; }
    void setBands(QVector<Band> bands);
    void resetAll();
    void clearGains();

signals:
    void edited();

private:
    QVector<Band> m_bands;
};

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *bands READ bandsObject CONSTANT)
    Q_PROPERTY(int bandCount READ bandCount CONSTANT)
    Q_PROPERTY(double preamp READ preamp WRITE setPreamp NOTIFY preampChanged)
    Q_PROPERTY(bool bypass READ bypass WRITE setBypass NOTIFY bypassChanged)
    // Bypass at the loudness of the correction, so that only the sound differs.
    Q_PROPERTY(bool fair READ fair WRITE setFair NOTIFY bypassChanged)
    // The preset's timing: whether it has any, plays it, and what it is.
    Q_PROPERTY(bool hasTiming READ hasTiming NOTIFY presetChanged)
    Q_PROPERTY(bool timed READ timed WRITE setTimed NOTIFY presetChanged)
    Q_PROPERTY(QString timingText READ timingText NOTIFY presetChanged)
    Q_PROPERTY(QString presetName READ presetName NOTIFY presetChanged)
    // Each has file, name, saved and current; the newest first.
    Q_PROPERTY(QVariantList presets READ presets NOTIFY presetListChanged)
    // The one deleted last, which can still be put back; empty for none.
    Q_PROPERTY(QString deletedPreset READ deletedPreset NOTIFY presetListChanged)
    Q_PROPERTY(QString engineState READ engineState NOTIFY engineStateChanged)
    // What to tell about it: badge, and unless it is live title, text and the
    // labels of one or two buttons, action and other.
    Q_PROPERTY(QVariantMap engineHelp READ engineHelp NOTIFY engineStateChanged)
    Q_PROPERTY(bool engineLive READ engineLive NOTIFY engineStateChanged)
    Q_PROPERTY(bool isDefaultSink READ isDefaultSink NOTIFY defaultSinkChanged)
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
    // The tone sliders. Each is an ordinary shelf band at a fixed place, so it is
    // saved, drawn and played like any other.
    Q_PROPERTY(double bass READ bass WRITE setBass NOTIFY revisionChanged)
    Q_PROPERTY(double treble READ treble WRITE setTreble NOTIFY revisionChanged)
    // Highest point of the curve with the preamp, bypassed or not. Above 0 dB
    // loud music can clip.
    Q_PROPERTY(double peakDb READ peakDb NOTIFY revisionChanged)
    // "both" while the speakers share their bands; otherwise the speaker whose
    // bands are shown and edited.
    Q_PROPERTY(QString side READ side WRITE setSide NOTIFY revisionChanged)
    Q_PROPERTY(bool split READ split NOTIFY revisionChanged)
    // The running engine is from before the speakers had chains of their own.
    Q_PROPERTY(bool needsRestart READ needsRestart NOTIFY needsRestartChanged)
    Q_PROPERTY(QString sinkName READ sinkName CONSTANT)

public:
    explicit Backend(QObject *parent = nullptr, QString configDirectory = {});
    ~Backend() override;

    QObject *bandsObject() { return &m_model; }
    int bandCount() const { return m_model.rowCount(); }

    double preamp() const { return m_preamp; }
    void setPreamp(double preamp);

    double bass() const { return tone(BandType::LowShelf); }
    double treble() const { return tone(BandType::HighShelf); }
    void setBass(double gain) { setTone(BandType::LowShelf, gain); }
    void setTreble(double gain) { setTone(BandType::HighShelf, gain); }
    double peakDb() const;

    QString side() const;
    void setSide(const QString &side);
    bool split() const { return m_split; }
    bool needsRestart() const { return m_split && engineLive() && !m_engineSplit; }

    // For the background service: play what the window saved, never save.
    void followState() { m_follow = true; }

    bool bypass() const { return m_bypass; }
    void setBypass(bool bypass);
    bool fair() const { return m_fair; }
    void setFair(bool fair);
    // The preamp while bypassed.
    double bypassDb() const;
    bool hasTiming() const { return !m_timing.none(); }
    bool timed() const { return m_timed; }
    void setTimed(bool timed);
    QString timingText() const;

    QString presetName() const { return m_presetName; }
    QVariantList presets() const;
    QString deletedPreset() const { return m_deleted.isEmpty() ? QString() : m_deleted.last().name; }

    QString engineState() const { return m_engineState; }
    QVariantMap engineHelp() const;
    bool engineLive() const { return m_engineState == "live"; }
    bool isDefaultSink() const { return m_isDefaultSink; }

    int revision() const { return m_revision; }
    QString message() const { return m_message; }
    QString sinkName() const { return QStringLiteral("recurve.sink"); }

    Q_INVOKABLE void setBand(int row, const QString &field, const QVariant &value);
    Q_INVOKABLE QVariantList curve(int points = 240) const;
    // The speaker that is not being edited; empty when they share.
    Q_INVOKABLE QVariantList otherCurve(int points = 240) const;
    Q_INVOKABLE double responseAt(double hz) const;
    Q_INVOKABLE QVariantList bandMarks() const;
    // What the bands do to the tone at each point of a measurement: the curve
    // without the preamp, which only makes everything quieter.
    Q_INVOKABLE QVariantList change() const;
    Q_INVOKABLE void note(const QString &message) { showMessage(message); }

    Q_INVOKABLE bool importFile(const QUrl &url);
    Q_INVOKABLE bool importText(const QString &text, const QString &name);
    // Filters read from a running REW, already trimmed to what the sink holds.
    void adoptRewFilters(const QString &name, const RewResult &result);
    // A correction Recurve measured itself: plays it and keeps it as a new
    // preset, never over one that exists.
    void adoptCorrection(const QString &name, const QVector<Band> &bands, const QVector<Band> &right,
                         double preamp, const Timing &timing = {});
    Q_INVOKABLE bool loadPreset(const QString &name);
    Q_INVOKABLE bool savePreset(const QString &name);
    Q_INVOKABLE bool deletePreset(const QString &name);
    Q_INVOKABLE bool undoDeletePreset();
    Q_INVOKABLE bool renamePreset(const QString &name, const QString &to);
    // The file a name is kept in: two names with the same one are the same preset.
    Q_INVOKABLE QString presetFile(const QString &name) const { return PresetStore::slug(name); }
    Q_INVOKABLE void resetFlat();

    // The two buttons of engineHelp.
    Q_INVOKABLE void startEngine();
    Q_INVOKABLE void keepOtherSettings();
    Q_INVOKABLE void makeDefault();
    // Hardware outputs Recurve can feed, as [{ "name": node, "description": label }].
    // Reads the same helper the bar widget uses so there is one source of truth.
    Q_INVOKABLE QVariantList availableOutputs();
    // Route Recurve's corrected stream into the named hardware sink.
    Q_INVOKABLE bool routeTo(const QString &sink);
    Q_INVOKABLE void clearMessage();

signals:
    void preampChanged();
    void bypassChanged();
    void presetChanged();
    void presetListChanged();
    void engineStateChanged();
    void defaultSinkChanged();
    void revisionChanged();
    void messageChanged();
    void needsRestartChanged();
    void imported(const QString &name, const QString &warning);

private:
    void bootstrap();
    const QVector<Band> &leftBands() const { return m_split && m_side == 1 ? m_other : m_model.bands(); }
    const QVector<Band> &rightBands() const { return m_split && m_side == 0 ? m_other : m_model.bands(); }
    double tone(BandType type) const;
    void setTone(BandType type, double gain);
    void scheduleApply();
    void applyNow();
    void schedulePersist();
    void persistNow();
    void setEngineState(const QString &state);
    void refreshDefaultSink();
    void showMessage(const QString &message);
    void reconnect();
    Preset currentPreset() const;
    void adoptBands(const QVector<Band> &bands, const QString &name, double preamp, bool hasPreamp,
                    const QVector<Band> &right = {}, const Timing &timing = {});
    // What a fresh install plays; empty for flat.
    static QString firstPreset();
    static QVector<Band> defaultBands();

    BandModel m_model;
    PresetStore m_store;
    AudioEngine *m_engine = nullptr;
    // m_model is the side being edited. m_other is the other one; after the
    // sides are joined it stays, so that splitting again brings it back.
    QVector<Band> m_other;
    bool m_split = false;
    int m_side = 0; // 0 left, 1 right
    bool m_engineSplit = true;
    bool m_follow = false;
    double m_preamp = 0.0;
    bool m_bypass = false;
    bool m_fair = true;
    Timing m_timing;
    bool m_timed = true;
    QString m_presetName;
    QVector<PresetStore::Kept> m_deleted; // the last one at the end
    QString m_engineState = QStringLiteral("offline");
    QString m_message;
    bool m_isDefaultSink = false;
    int m_revision = 0;
    // The rate the filter chain is actually running at, reported by the engine
    // as the graph switches between 44.1, 48, 88.2 and 96 kHz.
    int m_sampleRate = 48000;
    QTimer m_applyTimer, m_persistTimer, m_defaultTimer, m_reconnectTimer;
};
