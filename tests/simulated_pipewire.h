// A private PipeWire with no hardware in it, for tests that play and record.
// Nothing here can reach the PipeWire that is playing the user's music.
#pragma once

#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

class SimulatedPipewire {
public:
    // modules are extra context.modules entries: the simulated rooms.
    bool start(const QByteArray &modules) {
        const QByteArray runtime = m_home.path().toUtf8();
        QFile config(m_home.filePath("room.conf"));
        if (!config.open(QIODevice::WriteOnly))
            return false;
        config.write(R"(
context.properties = { core.daemon = true core.name = pipewire-0 default.clock.rate = 48000 support.dbus = false }
context.spa-libs = { audio.convert.* = audioconvert/libspa-audioconvert support.* = support/libspa-support }
context.modules = [
    { name = libpipewire-module-protocol-native }
    { name = libpipewire-module-metadata }
    { name = libpipewire-module-spa-node-factory }
    { name = libpipewire-module-client-node }
    { name = libpipewire-module-access }
    { name = libpipewire-module-adapter }
    { name = libpipewire-module-link-factory }
    { name = libpipewire-module-session-manager }
)" + modules + R"(
]
context.objects = [
    { factory = metadata args = { metadata.name = default } }
    { factory = spa-node-factory args = { factory.name = support.node.driver node.name = Dummy-Driver
        node.group = pipewire.dummy priority.driver = 20000 } }
]
)");
        config.close();

        // For the daemons and for our own client alike.
        qputenv("PIPEWIRE_RUNTIME_DIR", runtime);
        qputenv("XDG_RUNTIME_DIR", runtime);
        qunsetenv("PIPEWIRE_REMOTE");
        qputenv("PULSE_SERVER", "none");
        for (const char *name : {"HOME", "XDG_CONFIG_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME"})
            qputenv(name, runtime);
        qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent");

        for (QProcess *process : {&m_pipewire, &m_wireplumber})
            process->setProcessChannelMode(QProcess::MergedChannels);
        m_pipewire.start("pipewire", {"-c", config.fileName()});
        if (!m_pipewire.waitForStarted(2000))
            return false;
        if (!QTest::qWaitFor([&] { return QFileInfo::exists(m_home.filePath("pipewire-0")); }, 5000))
            return false;
        m_wireplumber.start("wireplumber", {"-p", "policy"});
        if (!m_wireplumber.waitForStarted(2000))
            return false;
        // Up once it has published its default nodes.
        QTest::qWait(1500);
        if (m_pipewire.state() != QProcess::Running || m_wireplumber.state() != QProcess::Running) {
            qWarning().noquote() << m_pipewire.readAll() << m_wireplumber.readAll();
            return false;
        }
        return true;
    }

    ~SimulatedPipewire() {
        for (QProcess *process : {&m_wireplumber, &m_pipewire}) {
            if (process->state() == QProcess::NotRunning)
                continue;
            process->terminate();
            if (!process->waitForFinished(3000))
                process->kill();
            process->waitForFinished(1000);
        }
    }

private:
    QTemporaryDir m_home;
    QProcess m_pipewire, m_wireplumber;
};
