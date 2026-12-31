#include "filepicker.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCall>
#include <QDBusPendingReply>
#include <QVariantMap>

// The portal wants a(sa(us)): each filter is a name and its rules, and each
// rule is a kind (0 for a glob) and a pattern. Plain variants go out as "av",
// which it refuses.
struct FilterRule {
    uint kind = 0;
    QString pattern;
};

struct ChooserFilter {
    QString name;
    QList<FilterRule> rules;
};

Q_DECLARE_METATYPE(FilterRule)
Q_DECLARE_METATYPE(ChooserFilter)

QDBusArgument &operator<<(QDBusArgument &out, const FilterRule &rule) {
    out.beginStructure();
    out << rule.kind << rule.pattern;
    out.endStructure();
    return out;
}

const QDBusArgument &operator>>(const QDBusArgument &in, FilterRule &rule) {
    in.beginStructure();
    in >> rule.kind >> rule.pattern;
    in.endStructure();
    return in;
}

QDBusArgument &operator<<(QDBusArgument &out, const ChooserFilter &filter) {
    out.beginStructure();
    out << filter.name << filter.rules;
    out.endStructure();
    return out;
}

const QDBusArgument &operator>>(const QDBusArgument &in, ChooserFilter &filter) {
    in.beginStructure();
    in >> filter.name >> filter.rules;
    in.endStructure();
    return in;
}

QVariant chooserFilters() {
    qDBusRegisterMetaType<FilterRule>();
    qDBusRegisterMetaType<QList<FilterRule>>();
    qDBusRegisterMetaType<ChooserFilter>();
    qDBusRegisterMetaType<QList<ChooserFilter>>();

    return QVariant::fromValue(QList<ChooserFilter>{
        {FilePicker::tr("Filters and calibrations"), {{0, "*.txt"}, {0, "*.TXT"}, {0, "*.json"}, {0, "*.csv"}, {0, "*.cal"}, {0, "*.CAL"},
                                         {0, "*.omn"}, {0, "*.OMN"}, {0, "*.omm"}, {0, "*.OMM"}, {0, "*.frd"}}},
        {FilePicker::tr("All files"), {{0, "*"}}},
    });
}

FilePicker::FilePicker(QObject *parent) : QObject(parent) {}

void FilePicker::open(const QString &title) {
    m_saving = false;
    ask("OpenFile", title.isEmpty() ? tr("Import REW filters") : title, {{"multiple", false}, {"filters", chooserFilters()}});
}

void FilePicker::save(const QString &title, const QString &name) {
    m_saving = true;
    ask("SaveFile", title, {{"current_name", name}});
}

void FilePicker::ask(const char *method, const QString &title, QVariantMap options) {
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

    const QDBusMessage reply = portal.call(QString(method), QString(), title, options);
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
    if (m_saving)
        emit placed(QUrl(uris.first()));
    else
        emit picked(QUrl(uris.first()));
}
