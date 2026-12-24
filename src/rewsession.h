// The connection to a running Room EQ Wizard: finds it, starts it, lists what
// it has measured, and fetches the filters designed for a measurement.
#pragma once

#include "rew.h"

#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QVariantList>

#include <functional>

class QJsonDocument;

class RewSession : public QObject {
    Q_OBJECT
    // "absent"   REW is not installed and nothing answers on its port
    // "stopped"  installed, but its API is not running
    // "starting" launched, not answering yet
    // "ready"    answering
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString version READ version NOTIFY stateChanged)
    Q_PROPERTY(QVariantList measurements READ measurements NOTIFY measurementsChanged)
    // Polls while true. The window sets it while its REW panel is open.
    Q_PROPERTY(bool watching READ watching WRITE setWatching NOTIFY watchingChanged)

public:
    static constexpr quint16 kDefaultPort = 4735;

    explicit RewSession(QObject *parent = nullptr, quint16 port = kDefaultPort);
    ~RewSession() override;

    QString state() const { return m_state; }
    QString version() const { return m_version; }
    QVariantList measurements() const { return m_measurements; }
    bool watching() const { return m_poll.isActive(); }
    void setWatching(bool watching);

    // Path of the REW launcher, or empty. $RECURVE_REW wins over the usual places.
    static QString findLauncher();

    Q_INVOKABLE void refresh();
    // Opens REW with its window and its API on. It belongs to the user from
    // then on: Recurve never closes it, as it may hold unsaved measurements.
    Q_INVOKABLE void open();
    // Runs REW without a window, as our own child, until stop() or exit.
    void startHeadless();
    // Shuts down a headless REW we started. Anything else is left alone.
    void stop();

    Q_INVOKABLE void importFilters(const QString &uuid, const QString &title);

signals:
    void stateChanged();
    void measurementsChanged();
    void watchingChanged();
    void failed(const QString &message);
    void filtersReady(const QString &name, const RewResult &result);

private:
    using Reply = std::function<void(int status, const QJsonDocument &body)>;
    void get(const QString &path, Reply done);
    void setState(const QString &state);
    void setMeasurements(const QVariantList &measurements);
    void notAnswering();
    QStringList launchArguments() const;
    static QProcessEnvironment launchEnvironment();

    QNetworkAccessManager m_network;
    QProcess m_child;
    QTimer m_poll;
    QElapsedTimer m_startedAt;
    quint16 m_port;
    bool m_busy = false;
    QString m_state = QStringLiteral("stopped");
    QString m_version;
    QVariantList m_measurements;
};
