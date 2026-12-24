// Talks to the running PipeWire daemon: finds the Recurve sink node and
// retunes its biquads through SPA_PROP_params.
#pragma once

#include <QObject>
#include <QPair>
#include <QVariantMap>
#include <QVector>

class PipewireEngine : public QObject {
    Q_OBJECT

public:
    struct Private;

    explicit PipewireEngine(QObject *parent = nullptr);
    ~PipewireEngine() override;

    // Connects to the machine's PipeWire daemon. Safe to call again after a
    // restart of the daemon; returns false when it could not connect.
    bool start();
    void stop();

    bool connected() const;
    bool hasSink() const;
    int sinkId() const;

    // Pushes a batch of control values, e.g. {"b3pk:Gain", -4.5}, in one
    // parameter update so the whole curve changes between two buffers.
    void pushControls(const QVector<QPair<QString, double>> &controls);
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
