#include "rewsession.h"

#include "rewapi.h"

#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonDocument>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QStandardPaths>

#ifndef Q_OS_WIN
#include <signal.h>
#include <unistd.h>
#endif

namespace {

constexpr int kPollInterval = 1000;
constexpr int kRequestTimeout = 3000;
// A cold start takes under four seconds on an M1; leave room for slow disks.
constexpr int kStartTimeout = 40000;
constexpr auto kJava17 = "/usr/lib/jvm/java-17-openjdk";

} // namespace

RewSession::RewSession(QObject *parent, quint16 port) : QObject(parent), m_port(port) {
    // REW is always on this machine; a system proxy must never see this.
    m_network.setProxy(QNetworkProxy::NoProxy);
    m_poll.setInterval(kPollInterval);
    connect(&m_poll, &QTimer::timeout, this, &RewSession::refresh);

    // The launcher is a shell script that runs Java. Giving it its own process
    // group lets stop() reach both.
#ifndef Q_OS_WIN
    m_child.setChildProcessModifier([] { ::setpgid(0, 0); });
#endif
    m_child.setStandardOutputFile(QProcess::nullDevice());
    m_child.setStandardErrorFile(QProcess::nullDevice());
    connect(&m_child, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        m_startedAt.invalidate();
        setState("stopped");
        emit failed(tr("Could not start REW."));
    });
    connect(&m_child, &QProcess::finished, this, [this] {
        const bool early = m_state == "starting";
        m_startedAt.invalidate();
        setMeasurements({});
        setState("stopped");
        if (early)
            emit failed(tr("REW quit while starting. It needs Java 17 (jre17-openjdk)."));
    });
}

RewSession::~RewSession() {
    m_child.disconnect(this);
    stop();
}

QString RewSession::findLauncher() {
    const auto runnable = [](const QString &path) {
        const QFileInfo info(path);
        return info.isFile() && info.isExecutable();
    };

    const QString chosen = qEnvironmentVariable("RECURVE_REW");
    if (!chosen.isEmpty())
        return runnable(chosen) ? chosen : QString();

    // The beta first: 5.40 is the release with the API this talks to.
    for (const char *name : {"roomeqwizard-beta", "roomeqwizard"}) {
        const QString path = QStandardPaths::findExecutable(QString::fromLatin1(name));
        if (!path.isEmpty())
            return path;
    }
#ifdef Q_OS_WIN
    for (const char *folder : {"ProgramFiles", "ProgramW6432"}) {
        const QString path = qEnvironmentVariable(folder) + "/REW/roomeqwizard.exe";
        if (runnable(path))
            return path;
    }
#endif
    for (const QString &path : {QDir::homePath() + "/REW/roomeqwizard",
                                QStringLiteral("/opt/REW/roomeqwizard")}) {
        if (runnable(path))
            return path;
    }
    return {};
}

QProcessEnvironment RewSession::launchEnvironment() {
    // The launcher insists on Java 17 and only tries the default Java by
    // itself, which on Arch is often a newer one.
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    const QString key = QStringLiteral("INSTALL4J_JAVA_HOME_OVERRIDE");
    if (!environment.contains(key) && QFileInfo::exists(kJava17))
        environment.insert(key, kJava17);
    return environment;
}

QStringList RewSession::launchArguments() const {
    return {"-api", "-port", QString::number(m_port)};
}

void RewSession::setWatching(bool watching) {
    if (watching == m_poll.isActive())
        return;
    if (watching) {
        m_poll.start();
        refresh();
    } else {
        m_poll.stop();
    }
    emit watchingChanged();
}

void RewSession::get(const QString &path, Reply done) {
    QUrl url;
    url.setScheme("http");
    url.setHost("127.0.0.1");
    url.setPort(m_port);
    url.setPath(path);
    QNetworkRequest request(url);
    request.setTransferTimeout(kRequestTimeout);
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [reply, done = std::move(done)] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        done(status, QJsonDocument::fromJson(reply->readAll()));
    });
}

void RewSession::refresh() {
    if (m_busy)
        return;
    m_busy = true;
    // While REW starts, its port answers 404 before the API is in place, so
    // only a version that reads like one counts.
    get("/version", [this](int status, const QJsonDocument &body) {
        const QString version = body.object().value("message").toString();
        if (status != 200 || !version.contains("API")) {
            m_busy = false;
            notAnswering();
            return;
        }
        get("/measurements", [this, version](int status, const QJsonDocument &body) {
            m_busy = false;
            if (status != 200 || !body.isObject()) {
                notAnswering();
                return;
            }
            QVariantList list;
            for (const RewMeasurement &measurement : measurementsFromJson(body.object())) {
                list.append(QVariantMap{{"uuid", measurement.uuid},
                                        {"title", measurement.title},
                                        {"date", measurement.date}});
            }
            m_startedAt.invalidate();
            m_version = version;
            setMeasurements(list);
            setState("ready");
        });
    });
}

void RewSession::notAnswering() {
    if (m_startedAt.isValid()) {
        if (!m_startedAt.hasExpired(kStartTimeout)) {
            // Keep asking, whether or not the panel is still open.
            if (!m_poll.isActive())
                QTimer::singleShot(kPollInterval / 2, this, &RewSession::refresh);
            return;
        }
        m_startedAt.invalidate();
        stop();
        emit failed(tr("REW did not answer. It needs Java 17 (jre17-openjdk) and version 5.40 or later."));
    }
    setMeasurements({});
    setState(findLauncher().isEmpty() ? "absent" : "stopped");
}

void RewSession::open() {
    if (m_state == "ready" || m_state == "starting")
        return;
    QProcess process;
    process.setProgram(findLauncher());
    process.setArguments(launchArguments());
    process.setProcessEnvironment(launchEnvironment());
    process.setWorkingDirectory(QDir::homePath());
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    if (process.program().isEmpty() || !process.startDetached()) {
        emit failed(tr("Could not start REW."));
        return;
    }
    m_startedAt.start();
    setState("starting");
    refresh();
}

void RewSession::startHeadless() {
    if (m_state == "ready" || m_state == "starting" || m_child.state() != QProcess::NotRunning)
        return;
    const QString launcher = findLauncher();
    if (launcher.isEmpty()) {
        setState("absent");
        return;
    }
    m_startedAt.start();
    setState("starting");
    m_child.setProcessEnvironment(launchEnvironment());
    m_child.setWorkingDirectory(QDir::homePath());
    m_child.start(launcher, launchArguments() << "-nogui");
    refresh();
}

void RewSession::stop() {
    if (m_child.state() == QProcess::NotRunning)
        return;

    // Ask first, so REW can write its preferences.
    if (m_state == "ready") {
        QNetworkRequest request(QUrl(QStringLiteral("http://127.0.0.1:%1/application/command").arg(m_port)));
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        request.setTransferTimeout(kRequestTimeout);
        QNetworkReply *reply = m_network.post(request, R"({"command":"Shutdown"})");
        QEventLoop loop;
        connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        loop.exec(QEventLoop::ExcludeUserInputEvents);
        reply->deleteLater();
        if (m_child.waitForFinished(5000))
            return;
    }

#ifdef Q_OS_WIN
    m_child.kill();
    m_child.waitForFinished(1000);
#else
    const qint64 pid = m_child.processId();
    if (pid <= 0)
        return;
    ::kill(-static_cast<pid_t>(pid), SIGTERM);
    if (!m_child.waitForFinished(3000)) {
        ::kill(-static_cast<pid_t>(pid), SIGKILL);
        m_child.waitForFinished(1000);
    }
#endif
}

void RewSession::importFilters(const QString &uuid, const QString &title) {
    get(QStringLiteral("/measurements/%1/filters").arg(uuid),
        [this, title](int status, const QJsonDocument &body) {
            if (status != 200 || !body.isArray()) {
                emit failed(tr("REW did not return any filters for %1.").arg(title));
                return;
            }
            const RewResult result = bandsFromRewFilters(body.array());
            if (!result.ok) {
                emit failed(result.error);
                return;
            }
            emit filtersReady(title, result);
        });
}

void RewSession::setState(const QString &state) {
    if (m_state == state)
        return;
    m_state = state;
    if (state != "ready")
        m_version.clear();
    emit stateChanged();
}

void RewSession::setMeasurements(const QVariantList &measurements) {
    if (m_measurements == measurements)
        return;
    m_measurements = measurements;
    emit measurementsChanged();
}
