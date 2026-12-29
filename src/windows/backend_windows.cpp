// The parts of Backend that are about Windows: getting Equalizer APO in place
// and playing Recurve through it.
#include "backend.h"

#include "apoconfig.h"
#include "com.h"
#include "engine.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QTimer>
#include <QUrl>

#include <shellapi.h>

namespace {

constexpr auto kDownload = "https://sourceforge.net/projects/equalizerapo/files/latest/download";

QString registryValue(const char *name) {
    const QSettings registry("HKEY_LOCAL_MACHINE\\SOFTWARE\\EqualizerAPO", QSettings::Registry64Format);
    return registry.value(name).toString();
}

// Through the shell, so Windows can ask for administrator rights. In its own
// folder, because Equalizer APO's programs look for their Qt files from there.
bool launch(const QString &path) {
    const std::wstring file = QDir::toNativeSeparators(path).toStdWString();
    const std::wstring folder = QDir::toNativeSeparators(QFileInfo(path).absolutePath()).toStdWString();
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", file.c_str(), nullptr, folder.c_str(), SW_SHOWNORMAL)) > 32;
}

QString bundledInstaller() {
    const QDir folder(QCoreApplication::applicationDirPath());
    const QStringList found = folder.entryList({"EqualizerAPO-x64-*.exe"}, QDir::Files);
    return found.isEmpty() ? QString() : folder.filePath(found.last());
}

QString readable(const QString &path) { return QDir::toNativeSeparators(path); }

// Keeps every earlier config.txt.
bool replaceConfig(const QByteArray &text, QString *backup) {
    const QString config = registryValue("ConfigPath") + "/config.txt";
    if (QFile::exists(config)) {
        QString copy = registryValue("ConfigPath") + "/config-before-recurve.txt";
        for (int i = 2; QFile::exists(copy); ++i)
            copy = registryValue("ConfigPath") + QStringLiteral("/config-before-recurve-%1.txt").arg(i);
        if (!QFile::copy(config, copy))
            return false;
        *backup = copy;
    }
    QFile file(config);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(text) == text.size();
}

} // namespace

// The bundled preset corrects somebody else's room.
QString Backend::firstPreset() { return {}; }

QVariantMap Backend::engineHelp() const {
    if (m_engineState == "live")
        return {{"badge", tr("engine live")}};
    if (m_engineState == "device")
        return {{"badge", tr("output not set up")},
                {"title", tr("Equalizer APO is not on this output yet")},
                {"text", tr("Open its device list, tick the output you listen to (your DAC), press OK and restart Windows.")},
                {"action", tr("Open the device list (E)")}};
    if (m_engineState == "fresh")
        return {{"badge", tr("not in use")},
                {"title", tr("Equalizer APO is installed")},
                {"text", tr("Its sample settings are playing now. Recurve can take over; the sample settings are kept as a copy.")},
                {"action", tr("Use Recurve (E)")}};
    if (m_engineState == "theirs")
        return {{"badge", tr("not in use")},
                {"title", tr("Equalizer APO already has settings")},
                {"text", tr("They come from you or another program, such as Peace. Two corrections at once rarely sound right, so Recurve should usually play alone. Your settings are kept as a copy either way.")},
                {"action", tr("Use only Recurve (E)")},
                {"other", tr("Play both")}};
    return {{"badge", tr("engine not installed")},
            {"title", tr("Recurve needs Equalizer APO")},
            {"text", tr("It is a free program that applies the correction to everything Windows plays. In its installer, tick the output you listen to (your DAC) when it shows the device list, then restart Windows and open Recurve again.")},
            {"action", bundledInstaller().isEmpty() ? tr("Download Equalizer APO (E)")
                                                    : tr("Install Equalizer APO (E)")}};
}

void Backend::startEngine() {
    if (m_engineState == "missing") {
        const QString installer = bundledInstaller();
        if (installer.isEmpty() ? !QDesktopServices::openUrl(QUrl(kDownload)) : !launch(installer))
            showMessage(tr("Could not start the installer."));
        return;
    }
    if (m_engineState == "device" || m_engineState == "live") {
        const QString folder = registryValue("InstallPath");
        // Called Configurator before version 1.4.
        if (!launch(folder + "/DeviceSelector.exe") && !launch(folder + "/Configurator.exe"))
            showMessage(tr("Could not open the device list."));
        return;
    }
    QString backup;
    if (!replaceConfig(apoOnlyRecurve(), &backup)) {
        showMessage(tr("Could not change Equalizer APO's settings."));
        return;
    }
    if (!backup.isEmpty())
        showMessage(tr("The earlier settings are in %1").arg(readable(backup)));
    m_engine->start(); // looks again
    reconnect();
    applyNow();
}

void Backend::keepOtherSettings() {
    QFile file(registryValue("ConfigPath") + "/config.txt");
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QByteArray config = file.readAll();
    file.close();
    QString backup;
    if (!replaceConfig(apoWithRecurve(config), &backup)) {
        showMessage(tr("Could not change Equalizer APO's settings."));
        return;
    }
    m_engine->start(); // looks again
    reconnect();
    applyNow();
}

// Windows chooses the output, and Equalizer APO follows it.
void Backend::makeDefault() {}
QVariantList Backend::availableOutputs() { return {}; }
bool Backend::routeTo(const QString &) { return false; }

void Backend::refreshDefaultSink() {
    if (m_isDefaultSink)
        return;
    m_isDefaultSink = true;
    emit defaultSinkChanged();
}
