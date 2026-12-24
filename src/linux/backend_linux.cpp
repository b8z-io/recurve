// The parts of Backend that are about PipeWire: setting the engine up, and
// what it plays through.
#include "backend.h"

#include "engine.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>

QString Backend::firstPreset() { return QStringLiteral("REW Harman 13 Sep"); }

QVariantMap Backend::engineHelp() const {
    if (m_engineState == "live")
        return {{"badge", tr("engine live")}};
    if (m_engineState == "missing")
        return {{"badge", tr("engine not loaded")},
                {"title", tr("The Recurve output is not running")},
                {"text", tr("Install the audio engine once, then restart PipeWire. After that the equalizer runs in the background, even when this window is closed.")},
                {"action", tr("Set up the engine (E)")}};
    return {{"badge", tr("PipeWire offline")},
            {"title", tr("PipeWire is not reachable")},
            {"text", tr("Start the PipeWire user service, then press E to try again.")}};
}

void Backend::keepOtherSettings() {}

void Backend::startEngine() {
    const QString userConf = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
                             + "/pipewire/pipewire.conf.d/60-recurve.conf";
    const QString systemConf = QStringLiteral("/etc/pipewire/pipewire.conf.d/60-recurve.conf");

    if (!QFile::exists(userConf) && !QFile::exists(systemConf)) {
        if (!QDir().mkpath(QFileInfo(userConf).absolutePath())
            || !QFile::copy(":/engine/60-recurve.conf", userConf)) {
            showMessage(tr("Could not install the audio engine config in %1").arg(userConf));
            return;
        }
    }

    showMessage(tr("Restarting PipeWire; sound blinks for a second."));
    QProcess process;
    process.start("systemctl", {"--user", "restart", "pipewire"});
    if (!process.waitForFinished(5000) || process.exitCode() != 0) {
        showMessage(tr("Could not restart PipeWire. Run: systemctl --user restart pipewire"));
        return;
    }

    // Reconnect our own client once the daemon is back.
    m_engine->stop();
    QTimer::singleShot(800, this, [this] {
        setEngineState("offline");
        reconnect();
    });
}

void Backend::makeDefault() {
    const int id = m_engine->sinkId();
    if (id <= 0) {
        showMessage(tr("The Recurve output is not running yet."));
        return;
    }

    // Remember the hardware output so the bar can offer a way back to it.
    QProcess current;
    current.start("pactl", {"get-default-sink"});
    if (current.waitForFinished(400)) {
        const QString name = QString::fromUtf8(current.readAllStandardOutput()).trimmed();
        if (!name.isEmpty() && name != "recurve.sink") {
            const QString cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
            QDir().mkpath(cache);
            QFile file(cache + "/previous-sink");
            if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
                file.write(name.toUtf8());
        }
    }
    if (QProcess::execute("wpctl", {"set-default", QString::number(id)}) != 0) {
        showMessage(tr("Could not switch the default output."));
        return;
    }
    QTimer::singleShot(500, this, &Backend::refreshDefaultSink);
    showMessage(tr("Recurve is now the default output."));
}

QVariantList Backend::availableOutputs() {
    QVariantList outputs;
    QProcess process;
    process.start("recurve-output", {"list"});
    if (!process.waitForFinished(800)) {
        process.kill();
        process.waitForFinished(200);
        return outputs;
    }
    const QList<QByteArray> lines = process.readAllStandardOutput().split('\n');
    for (const QByteArray &line : lines) {
        if (line.trimmed().isEmpty())
            continue;
        const QList<QByteArray> fields = line.split('\t');
        const QString name = QString::fromUtf8(fields.value(0)).trimmed();
        if (name.isEmpty())
            continue;
        // Only real output hardware; skip another processor and this sink.
        if (!(name.startsWith("alsa_output.") || name.startsWith("bluez_output.")))
            continue;
        QString description = QString::fromUtf8(fields.value(1)).trimmed();
        if (description.isEmpty())
            description = name;
        QVariantMap entry;
        entry.insert("name", name);
        entry.insert("description", description);
        outputs.append(entry);
    }
    return outputs;
}

bool Backend::routeTo(const QString &sink) {
    if (sink.isEmpty())
        return false;
    QProcess process;
    process.start("recurve-output", {"route", sink});
    if (!process.waitForFinished(2000)) {
        process.kill();
        process.waitForFinished(200);
        showMessage(tr("Timed out switching the output."));
        return false;
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        showMessage(tr("Could not switch the output."));
        return false;
    }
    QTimer::singleShot(400, this, &Backend::refreshDefaultSink);
    showMessage(tr("Recurve now feeds the selected output."));
    return true;
}

void Backend::refreshDefaultSink() {
    QProcess process;
    process.start("pactl", {"get-default-sink"});
    if (!process.waitForFinished(400))
        return;
    const QString name = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
    const bool isDefault = name == "recurve.sink";
    if (isDefault != m_isDefaultSink) {
        m_isDefaultSink = isDefault;
        emit defaultSinkChanged();
    }
}
