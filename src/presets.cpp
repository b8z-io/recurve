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

namespace {

void insertBands(QJsonObject *object, const Preset &preset) {
    const auto toArray = [](const QVector<Band> &bands) {
        QJsonArray array;
        for (const Band &band : bands)
            array.append(bandToJson(band));
        return array;
    };
    object->insert("bands", toArray(preset.bands));
    if (!preset.right.isEmpty())
        object->insert("right", toArray(preset.right));
    if (!preset.timing.none())
        object->insert("timing", timingToJson(preset.timing));
}

QVector<Band> readBands(const QJsonValue &value) {
    QVector<Band> bands;
    for (const auto &item : value.toArray())
        bands.append(bandFromJson(item.toObject()));
    return bands;
}

} // namespace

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

QVector<PresetStore::Entry> PresetStore::list() const {
    QVector<Entry> entries;
    for (const auto &info : QDir(m_directory).entryInfoList({"*.json"}, QDir::Files, QDir::Time)) {
        const QString file = info.completeBaseName();
        Kept kept;
        entries.append({file, keep(file, &kept) ? kept.name : file, info.lastModified()});
    }
    return entries;
}

bool PresetStore::keep(const QString &name, Kept *kept, QString *error) const {
    QFile file(m_directory + "/" + slug(name) + ".json");
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("No preset named %1").arg(name);
        return false;
    }
    kept->file = slug(name);
    kept->bytes = file.readAll();
    kept->name = QJsonDocument::fromJson(kept->bytes).object().value("name").toString(kept->file);
    kept->saved = QFileInfo(file).lastModified();
    return true;
}

bool PresetStore::putBack(const Kept &kept, QString *error) const {
    const QString path = m_directory + "/" + kept.file + ".json";
    if (QFile::exists(path)) {
        if (error)
            *error = QStringLiteral("There is already a preset named %1").arg(kept.name);
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(kept.bytes) != kept.bytes.size() || !file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    QFile dated(path);
    if (dated.open(QIODevice::ReadWrite))
        dated.setFileTime(kept.saved, QFileDevice::FileModificationTime);
    return true;
}

bool PresetStore::rename(const QString &name, const QString &to, QString *error) const {
    Kept kept;
    if (!keep(name, &kept, error))
        return false;
    const QString from = m_directory + "/" + kept.file + ".json";
    QJsonObject object = QJsonDocument::fromJson(kept.bytes).object();
    object.insert("name", to.trimmed());
    const bool same = slug(to) == kept.file;
    const Kept renamed{slug(to), to.trimmed(), QJsonDocument(object).toJson(QJsonDocument::Indented), kept.saved};
    // Only the capitals or the spaces changed: the file is its own replacement.
    if (same && !QFile::remove(from)) {
        if (error)
            *error = QStringLiteral("Cannot replace %1").arg(from);
        return false;
    }
    if (!putBack(renamed, error)) {
        if (same)
            putBack(kept);
        return false;
    }
    return same || QFile::remove(from);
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


    QJsonObject object;
    object.insert("name", preset.name);
    object.insert("preamp", preset.preamp);
    insertBands(&object, preset);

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
    preset->bands = readBands(object.value("bands"));
    preset->right = readBands(object.value("right"));
    preset->timing = timingFromJson(object.value("timing").toObject());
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

bool PresetStore::saveState(const Preset &preset, bool bypass, bool fair, bool timed) const {
    if (!QDir().mkpath(QFileInfo(m_statePath).absolutePath()))
        return false;

    QJsonObject object;
    object.insert("name", preset.name);
    object.insert("preamp", preset.preamp);
    object.insert("bypass", bypass);
    object.insert("fair", fair);
    object.insert("timed", timed);
    insertBands(&object, preset);

    QSaveFile file(m_statePath);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
    return file.commit();
}

bool PresetStore::loadState(Preset *preset, bool *bypass, bool *fair, bool *timed) const {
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
    if (fair)
        *fair = object.value("fair").toBool(true);
    if (timed)
        *timed = object.value("timed").toBool(true);
    preset->bands = readBands(object.value("bands"));
    preset->right = readBands(object.value("right"));
    preset->timing = timingFromJson(object.value("timing").toObject());
    return !preset->bands.isEmpty();
}
