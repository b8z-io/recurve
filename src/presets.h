// Presets and the remembered live state, one JSON file each.
#pragma once

#include "band.h"
#include "timing.h"

#include <QString>
#include <QStringList>
#include <QVector>

struct Preset {
    QString name;
    double preamp = 0.0;
    QVector<Band> bands;
    // The right speaker, when it differs; then bands is the left one alone.
    QVector<Band> right;
    Timing timing;
};

class PresetStore {
public:
    explicit PresetStore(QString directory = {});

    QString directory() const { return m_directory; }
    QStringList names() const;

    bool save(const Preset &preset, QString *error = nullptr) const;
    bool load(const QString &name, Preset *preset, QString *error = nullptr) const;
    bool remove(const QString &name, QString *error = nullptr);

    bool saveState(const Preset &preset, bool bypass = false, bool fair = true, bool timed = true) const;
    bool loadState(Preset *preset, bool *bypass = nullptr, bool *fair = nullptr, bool *timed = nullptr) const;

    // A preset name is also a file name, so keep it to something a shell and a
    // file system both like.
    static QString slug(const QString &name);

private:
    QString m_directory;
    QString m_statePath;
};
