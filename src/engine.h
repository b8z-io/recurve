// Whatever runs the filters: on Linux the Recurve sink in the PipeWire daemon,
// retuned through SPA_PROP_params; on Windows Equalizer APO, through its config
// file.
#pragma once

#include <QObject>
#include <QPair>
#include <QVariantMap>
#include <QVector>

#include "band.h"
#include "timing.h"

class AudioEngine : public QObject {
    Q_OBJECT

public:
    struct Private;

    explicit AudioEngine(QObject *parent = nullptr);
    ~AudioEngine() override;

    // Connects to it. Safe to call again after it restarted; returns false when
    // it could not connect.
    bool start();
    void stop();

    bool connected() const;
    // "live", or what is in the way: "offline", "missing", and on Windows also
    // "device" (not on this output) and "theirs" (other settings in use).
    QString state() const;
    bool hasSink() const;
    int sinkId() const;

    // The whole curve for both speakers, changed in one go.
    // Timing beyond the trims is for Windows so far.
    void play(const QVector<Band> &left, const QVector<Band> &right, double preamp, const Timing &timing = {});
    static bool alignsTime();
    void requestControls();

signals:
    void sinkFound(int id);
    void sinkLost();
    void controlsRead(const QVariantMap &values);
    // The filter chain's running sample rate, emitted when the graph switches
    // (44.1 kHz for CD material, 88.2/96 for hi-res).
    void rateChanged(int rate);
    void failed(const QString &message);

private:
    Private *d;
};
