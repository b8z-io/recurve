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

class PipewireEngine;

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
    Q_PROPERTY(QString presetName READ presetName NOTIFY presetChanged)
    Q_PROPERTY(QStringList presetNames READ presetNames NOTIFY presetListChanged)
    Q_PROPERTY(QString engineState READ engineState NOTIFY engineStateChanged)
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

    bool bypass() const { return m_bypass; }
    void setBypass(bool bypass);

    QString presetName() const { return m_presetName; }
    QStringList presetNames() const { return m_store.names(); }

    QString engineState() const { return m_engineState; }
    bool engineLive() const { return m_engineState == "live"; }
    bool isDefaultSink() const { return m_isDefaultSink; }

    int revision() const { return m_revision; }
    QString message() const { return m_message; }
    QString sinkName() const { return QStringLiteral("recurve.sink"); }

    Q_INVOKABLE void setBand(int row, const QString &field, const QVariant &value);
    Q_INVOKABLE QVariantList curve(int points = 240) const;
    Q_INVOKABLE double responseAt(double hz) const;
    Q_INVOKABLE QVariantList bandMarks() const;
    Q_INVOKABLE void note(const QString &message) { showMessage(message); }

    Q_INVOKABLE bool importFile(const QUrl &url);
    Q_INVOKABLE bool importText(const QString &text, const QString &name);
    // Filters read from a running REW, already trimmed to what the sink holds.
    void adoptRewFilters(const QString &name, const RewResult &result);
    // A correction Recurve measured itself: plays it and keeps it as a new
    // preset, never over one that exists.
    void adoptCorrection(const QString &name, const QVector<Band> &bands, double preamp);
    Q_INVOKABLE bool loadPreset(const QString &name);
    Q_INVOKABLE bool savePreset(const QString &name);
    Q_INVOKABLE bool deletePreset(const QString &name);
    Q_INVOKABLE void resetFlat();

    Q_INVOKABLE void startEngine();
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
    void imported(const QString &name, const QString &warning);

private:
    void bootstrap();
    int toneRow(BandType type) const; // -1 when the slider is at rest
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
    void adoptBands(const QVector<Band> &bands, const QString &name, double preamp, bool hasPreamp);
    static QVector<Band> defaultBands();

    BandModel m_model;
    PresetStore m_store;
    PipewireEngine *m_engine = nullptr;
    double m_preamp = 0.0;
    bool m_bypass = false;
    QString m_presetName;
    QString m_engineState = QStringLiteral("offline");
    QString m_message;
    bool m_isDefaultSink = false;
    int m_revision = 0;
    // The rate the filter chain is actually running at, reported by the engine
    // as the graph switches between 44.1, 48, 88.2 and 96 kHz.
    int m_sampleRate = 48000;
    QTimer m_applyTimer, m_persistTimer, m_defaultTimer, m_reconnectTimer;
};
