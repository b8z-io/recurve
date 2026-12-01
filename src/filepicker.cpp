#include "filepicker.h"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCall>
#include <QDBusPendingReply>
#include <QVariantMap>

FilePicker::FilePicker(QObject *parent) : QObject(parent) {}

void FilePicker::open(const QString &title) {
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        emit failed(tr("No session bus, so the file chooser cannot open."));
        return;
    }

    QDBusInterface portal(QStringLiteral("org.freedesktop.portal.Desktop"),
                          QStringLiteral("/org/freedesktop/portal/desktop"),
                          QStringLiteral("org.freedesktop.portal.FileChooser"), bus);
    if (!portal.isValid()) {
        emit failed(tr("xdg-desktop-portal is not running. Drag the file into the window instead."));
        return;
    }

    QVariantMap options;
    options.insert("multiple", false);
    options.insert("filters", QVariantList{
        QVariantMap{{"name", tr("REW filter text")}, {"patterns", QStringList{"*.txt", "*.json", "*.csv"}}},
        QVariantMap{{"name", tr("All files")}, {"patterns", QStringList{"*"}}},
    });

    const QDBusMessage reply = portal.call(QStringLiteral("OpenFile"), QString(),
                                           title.isEmpty() ? tr("Import REW filters") : title, options);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        emit failed(tr("The file chooser did not open: %1").arg(reply.errorMessage()));
        return;
    }

    const QString handle = reply.arguments().first().value<QDBusObjectPath>().path();
    if (handle.isEmpty()) {
        emit failed(tr("The file chooser did not return a request handle."));
        return;
    }
    m_requestPath = handle;

    // The portal answers on a Request object, one signal, then it is gone.
    const bool connected = bus.connect(QStringLiteral("org.freedesktop.portal.Desktop"), handle,
                                       QStringLiteral("org.freedesktop.portal.Request"),
                                       QStringLiteral("Response"), this,
                                       SLOT(onResponse(uint, QVariantMap)));
    if (!connected)
        emit failed(tr("Could not listen for the file chooser's answer."));
}

void FilePicker::onResponse(uint response, const QVariantMap &results) {
    QDBusConnection::sessionBus().disconnect(QStringLiteral("org.freedesktop.portal.Desktop"), m_requestPath,
                                             QStringLiteral("org.freedesktop.portal.Request"),
                                             QStringLiteral("Response"), this,
                                             SLOT(onResponse(uint, QVariantMap)));
    m_requestPath.clear();

    if (response != 0) {
        if (response != 1) // 1 is the user closing the dialog
            emit failed(tr("The file chooser was refused (%1).").arg(response));
        return;
    }

    const QStringList uris = results.value("uris").toStringList();
    if (uris.isEmpty()) {
        emit failed(tr("No file was chosen."));
        return;
    }
    emit picked(QUrl(uris.first()));
}
