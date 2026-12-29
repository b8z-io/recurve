// Equalizer APO as the engine. It runs inside Windows' own audio service,
// watches its config folder and reloads whenever a file there changes, so
// playing a curve is writing recurve.txt.
#include "engine.h"

#include "apoconfig.h"
#include "devices.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSettings>
#include <QThread>
#include <QTimer>

namespace {

constexpr int kLookInterval = 2000;
constexpr auto kRegistry = "HKEY_LOCAL_MACHINE\\SOFTWARE\\EqualizerAPO";

QString configFolder() {
    const QSettings registry(kRegistry, QSettings::Registry64Format);
    const QString folder = registry.value("ConfigPath").toString();
    return !folder.isEmpty() && QDir(folder).exists() ? folder : QString();
}

// Whether Equalizer APO was switched on for this output in its device list.
bool installedOn(const QString &endpoint) {
    const QString guid = endpoint.mid(endpoint.lastIndexOf('{'));
    const QSettings registry(QString(kRegistry) + "\\Child APOs", QSettings::Registry64Format);
    return registry.childGroups().contains(guid, Qt::CaseInsensitive)
           || registry.childKeys().contains(guid, Qt::CaseInsensitive);
}

QByteArray read(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// In place rather than by renaming: while this is open Equalizer APO waits,
// and while it reads, opening fails for a moment.
bool write(const QString &path, const QByteArray &text) {
    for (int attempt = 0; attempt < 20; ++attempt) {
        QFile file(path);
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return file.write(text) == text.size() && file.flush();
        QThread::msleep(10);
    }
    return false;
}

} // namespace

struct AudioEngine::Private {
    QTimer look;
    QString folder;
    QString state = QStringLiteral("missing");
    QByteArray played;
    QByteArray filters; // the name of the phase filters written last

    QString main() const { return folder + "/config.txt"; }
    QString ours() const { return folder + "/" + kApoFile; }

    QString now() {
        folder = configFolder();
        if (folder.isEmpty())
            return QStringLiteral("missing");
        const ApoConfig kind = apoConfigKind(read(main()));
        if (kind != ApoConfig::Ours)
            return kind == ApoConfig::Fresh ? QStringLiteral("fresh") : QStringLiteral("theirs");
        const QString output = audioDevices().current;
        if (!output.isEmpty() && !installedOn(output))
            return QStringLiteral("device");
        return QStringLiteral("live");
    }
};

AudioEngine::AudioEngine(QObject *parent) : QObject(parent), d(new Private) {
    d->look.setInterval(kLookInterval);
    connect(&d->look, &QTimer::timeout, this, [this] {
        const QString state = d->now();
        if (state == d->state)
            return;
        d->state = state;
        if (state == "live")
            emit sinkFound(0);
        else
            emit sinkLost();
    });
}

AudioEngine::~AudioEngine() { delete d; }

bool AudioEngine::start() {
    d->state = d->now();
    d->look.start();
    return true;
}

void AudioEngine::stop() { d->look.stop(); }

bool AudioEngine::connected() const { return d->look.isActive(); }

// Written even while the output is not set up, so it plays once it is.
bool AudioEngine::hasSink() const { return d->state == "live" || d->state == "device"; }

int AudioEngine::sinkId() const { return hasSink() ? 1 : -1; }

QString AudioEngine::state() const { return d->state; }

bool AudioEngine::alignsTime() { return true; }

void AudioEngine::play(const QVector<Band> &left, const QVector<Band> &right, double preamp, const Timing &timing) {
    if (d->folder.isEmpty())
        return;
    // Named after what is in them, so Equalizer APO never reads half of a new
    // one: the files come first, then the text that asks for them.
    QByteArray name;
    if (timing.phase()) {
        const QByteArray what = QJsonDocument(timingToJson({0, 0, 0, 0, timing.left, timing.right})).toJson(QJsonDocument::Compact);
        name = "recurve-phase-" + QCryptographicHash::hash(what, QCryptographicHash::Sha1).toHex().left(10);
        for (const int rate : kApoRates) {
            for (const bool side : {false, true}) {
                const QString path = d->folder + "/" + apoFilterFile(name, rate, side);
                if (QFile::exists(path) && name == d->filters)
                    continue;
                if (!write(path, wavFile(phaseFilter(side ? timing.right : timing.left, rate), rate))) {
                    emit failed(tr("Could not write %1").arg(QDir::toNativeSeparators(path)));
                    return;
                }
            }
        }
        d->filters = name;
    }
    const QByteArray text = apoCurve(left, right, preamp, timing, name);
    if (text == d->played && QFile::exists(d->ours()))
        return;
    if (write(d->ours(), text)) {
        d->played = text;
        // Those of earlier corrections. The current ones stay, for a quick
        // return from bypass.
        const QDir folder(d->folder);
        for (const QString &old : folder.entryList({"recurve-phase-*.wav"}, QDir::Files)) {
            if (!old.startsWith(QString::fromLatin1(d->filters)) || d->filters.isEmpty())
                QFile::remove(folder.filePath(old));
        }
    } else
        emit failed(tr("Could not write %1").arg(QDir::toNativeSeparators(d->ours())));
}

// Nothing to ask for: the file is all there is.
void AudioEngine::requestControls() {}
