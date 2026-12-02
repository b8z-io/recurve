#include "presets.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

PresetStore::PresetStore(QString directory)
    : m_directory(directory.isEmpty()
                      ? QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/presets"
                      : directory) {
    m_statePath = QFileInfo(m_directory).absolutePath() + "/state.json";
}

QStringList PresetStore::names() const {
    QStringList result;
    const QDir dir(m_directory);
    for (const auto &entry : dir.entryInfoList({"*.json"}, QDir::Files, QDir::Name))
        result.append(entry.completeBaseName());
    return result;
}

QString PresetStore::slug(const QString &name) {
    QString slug = name.trimmed().toLower();
    slug.replace(QRegularExpression(QStringLiteral("[^a-z0-9._-]+")), "-");
    slug.remove(QRegularExpression(QStringLiteral("^-+|-+$")));
    return slug.isEmpty() ? QStringLiteral("preset") : slug;
}

bool PresetStore::save(const Preset &preset, QString *error) const {
    if (!QDir().mkpath(m_directory)) {
        if (error)
            *error = QStringLiteral("Cannot create %1").arg(m_directory);
        return false;
    }

    QJsonArray bands;
    for (const auto &band : preset.bands)
        bands.append(bandToJson(band));

    QJsonObject object;
    object.insert("name", preset.name);
    object.insert("preamp", preset.preamp);
    object.insert("bands", bands);

    QSaveFile file(m_directory + "/" + slug(preset.name) + ".json");
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    file.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}

bool PresetStore::load(const QString &name, Preset *preset, QString *error) const {
    QFile file(m_directory + "/" + slug(name) + ".json");
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("No preset named %1").arg(name);
        return false;
    }
    const auto document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject()) {
        if (error)
            *error = QStringLiteral("%1 is not a preset").arg(name);
        return false;
    }
    const auto object = document.object();
    preset->name = object.value("name").toString(name);
    preset->preamp = object.value("preamp").toDouble(0.0);
    preset->bands.clear();
    for (const auto &value : object.value("bands").toArray())
        preset->bands.append(bandFromJson(value.toObject()));
    return true;
}

bool PresetStore::remove(const QString &name, QString *error) {
    QFile file(m_directory + "/" + slug(name) + ".json");
    if (!file.remove()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}

bool PresetStore::saveState(const Preset &preset, bool bypass) const {
    if (!QDir().mkpath(QFileInfo(m_statePath).absolutePath()))
        return false;

    QJsonArray bands;
    for (const auto &band : preset.bands)
        bands.append(bandToJson(band));
    QJsonObject object;
    object.insert("name", preset.name);
    object.insert("preamp", preset.preamp);
    object.insert("bypass", bypass);
    object.insert("bands", bands);

    QSaveFile file(m_statePath);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
    return file.commit();
}

bool PresetStore::loadState(Preset *preset, bool *bypass) const {
    QFile file(m_statePath);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const auto document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject())
        return false;
    const auto object = document.object();
    preset->name = object.value("name").toString();
    preset->preamp = object.value("preamp").toDouble(0.0);
    if (bypass)
        *bypass = object.value("bypass").toBool(false);
    preset->bands.clear();
    for (const auto &value : object.value("bands").toArray())
        preset->bands.append(bandFromJson(value.toObject()));
    return !preset->bands.isEmpty();
}
