#include "devices.h"

#include "measurer.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>

namespace {

QByteArray ask(const QString &program, const QStringList &arguments) {
    QProcess process;
    process.start(program, arguments);
    if (!process.waitForFinished(1000)) {
        process.kill();
        process.waitForFinished(200);
        return {};
    }
    return process.readAllStandardOutput();
}

} // namespace

QVariantList Measurer::devicesFromJson(const QByteArray &json, bool sinks) {
    QVariantList devices;
    for (const QJsonValue &value : QJsonDocument::fromJson(json).array()) {
        const QJsonObject device = value.toObject();
        const QString name = device.value("name").toString();
        // Hardware only: a sweep through Recurve's own sink, or any other
        // processor, would measure that as well as the room.
        const bool real = sinks ? name.startsWith("alsa_output.") || name.startsWith("bluez_output.")
                                : name.startsWith("alsa_input.") && !name.endsWith(".monitor");
        if (!real)
            continue;
        const QString description = device.value("description").toString().simplified();
        devices.append(QVariantMap{{"name", name}, {"description", description.isEmpty() ? name : description}});
    }
    return devices;
}

AudioDevices audioDevices() {
    return {Measurer::devicesFromJson(ask("pactl", {"--format=json", "list", "sinks"}), true),
            Measurer::devicesFromJson(ask("pactl", {"--format=json", "list", "sources"}), false),
            QString::fromUtf8(ask("recurve-output", {"target"})).trimmed()};
}
