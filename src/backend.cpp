#include "backend.h"

#include "dsp.h"
#include "engine.h"
#include "rew.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kBandCount = kMaxBands;
constexpr double kMinFreq = 10.0;
constexpr double kMaxFreq = 20000.0;
constexpr double kMinQ = 0.10;
constexpr double kMaxQ = 20.0;
constexpr double kMinGain = -30.0;
constexpr double kMaxGain = 24.0;
// The filter chain follows the sink's rate now (see 60-recurve.conf), so the
// rate in play is whatever the engine last reported in m_sampleRate. This
// constant is only the fallback for "not connected yet".
constexpr double kSampleRate = 48000.0;

double clampValue(double value, double low, double high) {
    return std::max(low, std::min(high, value));
}

} // namespace

BandModel::BandModel(QObject *parent) : QAbstractListModel(parent) {}

int BandModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_bands.size();
}

QVariant BandModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_bands.size())
        return {};
    const Band &band = m_bands[index.row()];
    switch (role) {
    case EnabledRole: return band.enabled;
    case TypeRole: return static_cast<int>(band.type);
    case FreqRole: return band.freq;
    case GainRole: return band.gain;
    case QRole: return band.q;
    case ActiveRole: return band.enabled && !Band::qFuzzyZero(band.gain);
    case NumberRole: return index.row() + 1;
    default: break;
    }
    return {};
}

bool BandModel::setData(const QModelIndex &index, const QVariant &value, int role) {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_bands.size())
        return false;

    Band &band = m_bands[index.row()];
    switch (role) {
    case EnabledRole: band.enabled = value.toBool(); break;
    case TypeRole: band.type = static_cast<BandType>(value.toInt()); break;
    case FreqRole: band.freq = clampValue(value.toDouble(), kMinFreq, kMaxFreq); break;
    case GainRole: band.gain = clampValue(value.toDouble(), kMinGain, kMaxGain); break;
    case QRole: band.q = clampValue(value.toDouble(), kMinQ, kMaxQ); break;
    default: return false;
    }

    emit dataChanged(index, index, {role, ActiveRole});
    emit edited();
    return true;
}

QHash<int, QByteArray> BandModel::roleNames() const {
    return {
        {EnabledRole, "bandEnabled"},
        {TypeRole, "bandType"},
        {FreqRole, "bandFreq"},
        {GainRole, "bandGain"},
        {QRole, "bandQ"},
        {ActiveRole, "bandActive"},
        {NumberRole, "bandNumber"},
    };
}

void BandModel::setBands(QVector<Band> bands) {
    beginResetModel();
    m_bands = std::move(bands);
    endResetModel();
}

void BandModel::resetAll() {
    for (int i = 0; i < m_bands.size(); ++i) {
        m_bands[i].enabled = false;
        m_bands[i].gain = 0.0;
    }
    if (!m_bands.isEmpty())
        emit dataChanged(index(0), index(m_bands.size() - 1));
    emit edited();
}

void BandModel::clearGains() {
    for (auto &band : m_bands)
        band.gain = 0.0;
    if (!m_bands.isEmpty())
        emit dataChanged(index(0), index(m_bands.size() - 1));
    emit edited();
}

Backend::Backend(QObject *parent, QString configDirectory)
    : QObject(parent), m_store(std::move(configDirectory)) {
    connect(&m_model, &BandModel::edited, this, [this] {
        ++m_revision;
        emit revisionChanged();
        scheduleApply();
        schedulePersist();
    });

    m_applyTimer.setSingleShot(true);
    m_applyTimer.setInterval(15);
    connect(&m_applyTimer, &QTimer::timeout, this, &Backend::applyNow);

    m_persistTimer.setSingleShot(true);
    m_persistTimer.setInterval(600);
    connect(&m_persistTimer, &QTimer::timeout, this, &Backend::persistNow);

    m_defaultTimer.setInterval(2500);
    connect(&m_defaultTimer, &QTimer::timeout, this, &Backend::refreshDefaultSink);
    m_defaultTimer.start();

    m_reconnectTimer.setInterval(3000);
    connect(&m_reconnectTimer, &QTimer::timeout, this, &Backend::reconnect);
    m_reconnectTimer.start();

    m_engine = new PipewireEngine(this);
    connect(m_engine, &PipewireEngine::sinkFound, this, [this] {
        setEngineState("live");
        if (m_follow) {
            Preset state;
            if (m_store.loadState(&state, &m_bypass))
                adoptBands(state.bands, state.name, state.preamp, true, state.right);
        }
        m_engine->requestControls();
        scheduleApply();
    });
    connect(m_engine, &PipewireEngine::controlsRead, this, [this](const QVariantMap &values) {
        if (!values.contains("pre:Gain") || m_engineSplit == values.contains("rpre:Gain"))
            return;
        m_engineSplit = !m_engineSplit;
        emit needsRestartChanged();
    });
    connect(this, &Backend::revisionChanged, this, &Backend::needsRestartChanged);
    connect(this, &Backend::engineStateChanged, this, &Backend::needsRestartChanged);
    connect(m_engine, &PipewireEngine::sinkLost, this, [this] { setEngineState("missing"); });
    connect(m_engine, &PipewireEngine::rateChanged, this, [this](int rate) {
        // The drawn curve is computed from the running rate, so a rate switch
        // is a visible change even when not a single band moved.
        m_sampleRate = rate;
        ++m_revision;
        emit revisionChanged();
    });
    connect(m_engine, &PipewireEngine::failed, this, [this](const QString &error) {
        setEngineState("offline");
        showMessage(error);
        // A restarted daemon leaves a dead connection behind; rebuild it once
        // the old one is torn down.
        QTimer::singleShot(300, this, [this] {
            m_engine->stop();
            reconnect();
            scheduleApply();
        });
    });

    bootstrap();
}

Backend::~Backend() {
    persistNow();
    m_engine->stop();
}

void Backend::bootstrap() {
    // First run: install the correction this app was built around, so the
    // window opens on a real EQ rather than sixteen flat bands.
    if (m_store.names().isEmpty()) {
        QFile bundled(QStringLiteral(":/presets/rew-harman-13-sep.json"));
        if (bundled.open(QIODevice::ReadOnly)) {
            const auto object = QJsonDocument::fromJson(bundled.readAll()).object();
            Preset preset;
            preset.name = object.value("name").toString();
            preset.preamp = object.value("preamp").toDouble(0.0);
            for (const auto &value : object.value("bands").toArray())
                preset.bands.append(bandFromJson(value.toObject()));
            if (!preset.bands.isEmpty())
                m_store.save(preset);
        }
    }

    Preset state;
    bool bypass = false;
    if (m_store.loadState(&state, &bypass)) {
        m_bypass = bypass;
        adoptBands(state.bands, state.name, state.preamp, true, state.right);
        emit bypassChanged();
    } else {
        Preset first;
        if (m_store.load(QStringLiteral("REW Harman 13 Sep"), &first))
            adoptBands(first.bands, first.name, first.preamp, true);
        else
            adoptBands(defaultBands(), {}, 0.0, false);
    }

    refreshDefaultSink();
    reconnect();
}

QVector<Band> Backend::defaultBands() {
    QVector<Band> bands;
    for (int i = 0; i < kBandCount; ++i) {
        Band band;
        band.enabled = false;
        band.type = BandType::Peaking;
        band.q = 1.4;
        band.gain = 0.0;
        // Spread the starting points evenly across the audible range so a new
        // band lands somewhere useful rather than on top of another.
        const double t = kBandCount > 1 ? double(i) / (kBandCount - 1) : 0.0;
        band.freq = 25.0 * std::pow(16000.0 / 25.0, t);
        band.freq = std::round(band.freq);
        bands.append(band);
    }
    return bands;
}

void Backend::adoptBands(const QVector<Band> &bands, const QString &name, double preamp, bool hasPreamp,
                         const QVector<Band> &right) {
    const auto padded = [](const QVector<Band> &bands) {
        QVector<Band> full = bands.mid(0, kBandCount);
        const auto defaults = defaultBands();
        while (full.size() < kBandCount)
            full.append(defaults[full.size()]);
        return full;
    };
    m_model.setBands(padded(bands));
    m_split = !right.isEmpty();
    m_other = m_split ? padded(right) : QVector<Band>();
    m_side = 0;
    if (hasPreamp)
        m_preamp = clampValue(preamp, kMinGain, kMaxGain);
    m_presetName = name;
    ++m_revision;

    emit preampChanged();
    emit presetChanged();
    emit revisionChanged();
    scheduleApply();
    schedulePersist();
}

void Backend::setPreamp(double preamp) {
    const double value = clampValue(preamp, kMinGain, kMaxGain);
    if (qFuzzyCompare(value + 1.0, m_preamp + 1.0))
        return;
    m_preamp = value;
    ++m_revision;
    emit preampChanged();
    emit revisionChanged();
    scheduleApply();
    schedulePersist();
}

namespace {

constexpr double kBassHz = 105.0;
constexpr double kTrebleHz = 4000.0;
constexpr double kToneRange = 9.0;

double toneHz(BandType type) { return type == BandType::LowShelf ? kBassHz : kTrebleHz; }

// The band a tone slider moves, or -1 when the slider is at rest.
int toneRow(const QVector<Band> &bands, BandType type) {
    for (int i = 0; i < bands.size(); ++i) {
        const Band &band = bands[i];
        if (band.enabled && band.type == type && std::abs(band.freq - toneHz(type)) < 0.5
            && std::abs(band.q - kShelfQ) < 0.01)
            return i;
    }
    return -1;
}

// False when every band is taken.
bool setToneIn(QVector<Band> &bands, const QVector<Band> &defaults, BandType type, double gain) {
    int row = toneRow(bands, type);
    if (Band::qFuzzyZero(gain)) {
        if (row >= 0)
            bands[row] = defaults[row];
        return true;
    }
    for (int i = 0; row < 0 && i < bands.size(); ++i) {
        if (bands[i].flat())
            row = i;
    }
    if (row < 0)
        return false;
    bands[row] = {true, type, toneHz(type), gain, kShelfQ};
    return true;
}

} // namespace

QString Backend::side() const {
    if (!m_split)
        return QStringLiteral("both");
    return m_side == 0 ? QStringLiteral("left") : QStringLiteral("right");
}

void Backend::setSide(const QString &side) {
    if (side == this->side())
        return;
    if (side == QLatin1String("both")) {
        m_split = false;
        if (m_other != m_model.bands())
            showMessage(m_side == 0
                            ? tr("Both speakers now use the left bands. Press Left or Right to split them again.")
                            : tr("Both speakers now use the right bands. Press Left or Right to split them again."));
    } else {
        if (!m_split && m_other.size() != kBandCount)
            m_other = m_model.bands();
        m_split = true;
        const int wanted = side == QLatin1String("right") ? 1 : 0;
        if (m_side != wanted) {
            const QVector<Band> shown = m_model.bands();
            m_model.setBands(m_other);
            m_other = shown;
            m_side = wanted;
        }
    }
    ++m_revision;
    emit revisionChanged();
    scheduleApply();
    schedulePersist();
}

double Backend::tone(BandType type) const {
    const int row = toneRow(m_model.bands(), type);
    return row < 0 ? 0.0 : m_model.bands()[row].gain;
}

void Backend::setTone(BandType type, double gain) {
    const double value = std::round(clampValue(gain, -kToneRange, kToneRange) * 10.0) / 10.0;
    if (qFuzzyCompare(value + 100.0, tone(type) + 100.0))
        return;
    // Tone is taste, not correction, so both speakers get it.
    QVector<Band> shown = m_model.bands(), other = m_other;
    if (!setToneIn(shown, defaultBands(), type, value)
        || (m_split && !setToneIn(other, defaultBands(), type, value))) {
        showMessage(tr("All %1 bands are in use. Turn one off first.").arg(kBandCount));
        emit revisionChanged(); // put the slider back
        return;
    }
    m_model.setBands(shown);
    if (m_split)
        m_other = other;
    ++m_revision;
    emit revisionChanged();
    scheduleApply();
    schedulePersist();
}

double Backend::peakDb() const {
    double peak = -200.0;
    for (const QVector<Band> *bands : {&leftBands(), &rightBands()}) {
        const auto consider = [&](double freq) {
            peak = std::max(peak, responseDb(*bands, m_preamp, false, m_sampleRate, freq));
        };
        for (int i = 0; i <= 240; ++i)
            consider(20.0 * std::pow(1000.0, i / 240.0));
        for (const Band &band : *bands) {
            if (!band.flat())
                consider(band.freq);
        }
        if (!m_split)
            break;
    }
    return peak;
}

void Backend::setBypass(bool bypass) {
    if (m_bypass == bypass)
        return;
    m_bypass = bypass;
    ++m_revision;
    emit bypassChanged();
    emit revisionChanged();
    scheduleApply();
    schedulePersist();
}

// The delegate lives in its own QML file, where model roles are properties and
// there is no model object to assign to, so edits come back through here.
void Backend::setBand(int row, const QString &field, const QVariant &value) {
    int role = -1;
    if (field == QLatin1String("enabled"))
        role = BandModel::EnabledRole;
    else if (field == QLatin1String("type"))
        role = BandModel::TypeRole;
    else if (field == QLatin1String("freq"))
        role = BandModel::FreqRole;
    else if (field == QLatin1String("gain"))
        role = BandModel::GainRole;
    else if (field == QLatin1String("q"))
        role = BandModel::QRole;
    if (role >= 0)
        m_model.setData(m_model.index(row), value, role);
}

QVariantList Backend::curve(int points) const {
    QVariantList values;
    if (points < 2)
        points = 2;
    values.reserve(points);
    for (int i = 0; i < points; ++i) {
        const double t = double(i) / (points - 1);
        const double freq = 20.0 * std::pow(1000.0, t); // 20 Hz .. 20 kHz
        values.append(responseDb(m_model.bands(), m_preamp, m_bypass, m_sampleRate, freq));
    }
    return values;
}

QVariantList Backend::otherCurve(int points) const {
    QVariantList values;
    for (int i = 0; m_split && i < points; ++i)
        values.append(responseDb(m_other, m_preamp, m_bypass, m_sampleRate,
                                 20.0 * std::pow(1000.0, double(i) / (points - 1))));
    return values;
}

double Backend::responseAt(double hz) const {
    return responseDb(m_model.bands(), m_preamp, m_bypass, m_sampleRate, hz);
}

// Where the curve has a handle: one entry per enabled, audible band.
QVariantList Backend::bandMarks() const {
    QVariantList marks;
    const auto &bands = m_model.bands();
    for (int i = 0; i < bands.size(); ++i) {
        const Band &band = bands[i];
        if (!band.enabled || Band::qFuzzyZero(band.gain))
            continue;
        QVariantMap mark;
        mark.insert("index", i + 1);
        mark.insert("freq", band.freq);
        mark.insert("gain", band.gain);
        mark.insert("y", responseDb(bands, m_preamp, m_bypass, m_sampleRate, band.freq));
        mark.insert("type", bandTypeCode(band.type));
        marks.append(mark);
    }
    return marks;
}

bool Backend::importFile(const QUrl &url) {
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        showMessage(tr("Cannot read %1").arg(path));
        return false;
    }
    return importText(QString::fromUtf8(file.readAll()), QFileInfo(path).completeBaseName());
}

bool Backend::importText(const QString &text, const QString &name) {
    const RewResult result = parseRewText(text);
    if (!result.ok) {
        showMessage(result.error);
        return false;
    }

    QString warning = result.warnings.join(QStringLiteral("; "));
    QVector<Band> bands = result.bands;
    if (bands.size() > kBandCount) {
        const int dropped = bands.size() - kBandCount;
        warning = tr("Used %1 of %2 filters; %3 did not fit.").arg(kBandCount).arg(bands.size()).arg(dropped);
        bands = bands.mid(0, kBandCount);
    }

    adoptBands(bands, name, result.preamp, result.hasPreamp);
    if (warning.isEmpty())
        warning = tr("Imported %1 filters.").arg(bands.size());
    showMessage(warning);
    emit imported(name, warning);
    return true;
}

void Backend::adoptRewFilters(const QString &name, const RewResult &result) {
    adoptBands(result.bands, name, result.preamp, result.hasPreamp);
    QStringList notes{tr("Imported %1 filters.").arg(result.bands.size())};
    if (result.preamp < 0.0)
        notes.append(tr("Preamp set to %1 dB so boosts cannot clip.").arg(result.preamp, 0, 'f', 1));
    showMessage((notes + result.warnings).join(' '));
    emit imported(name, m_message);
}

void Backend::adoptCorrection(const QString &name, const QVector<Band> &bands,
                              const QVector<Band> &right, double preamp) {
    const QStringList taken = m_store.names();
    QString free = name;
    for (int i = 2; taken.contains(PresetStore::slug(free)); ++i)
        free = QStringLiteral("%1 %2").arg(name).arg(i);
    adoptBands(bands, free, preamp, true, right);
    setBypass(false);
    if (savePreset(free))
        showMessage(tr("Now playing through %1, saved as a preset.").arg(free));
}

bool Backend::loadPreset(const QString &name) {
    Preset preset;
    QString error;
    if (!m_store.load(name, &preset, &error)) {
        showMessage(error);
        return false;
    }
    adoptBands(preset.bands, preset.name, preset.preamp, true, preset.right);
    showMessage(tr("Loaded %1.").arg(preset.name));
    return true;
}

bool Backend::savePreset(const QString &name) {
    if (name.trimmed().isEmpty()) {
        showMessage(tr("Give the preset a name first."));
        return false;
    }
    Preset preset = currentPreset();
    preset.name = name.trimmed();
    QString error;
    if (!m_store.save(preset, &error)) {
        showMessage(tr("Could not save: %1").arg(error));
        return false;
    }
    m_presetName = preset.name;
    emit presetChanged();
    emit presetListChanged();
    persistNow();
    showMessage(tr("Saved %1.").arg(preset.name));
    return true;
}

bool Backend::deletePreset(const QString &name) {
    QString error;
    if (!m_store.remove(name, &error)) {
        showMessage(tr("Could not delete: %1").arg(error));
        return false;
    }
    emit presetListChanged();
    showMessage(tr("Deleted %1.").arg(name));
    return true;
}

void Backend::resetFlat() {
    m_split = false;
    m_other.clear();
    m_side = 0;
    m_model.resetAll();
    m_preamp = 0.0;
    m_presetName.clear();
    ++m_revision;
    emit preampChanged();
    emit presetChanged();
    emit revisionChanged();
    scheduleApply();
    schedulePersist();
    showMessage(tr("Flat. Nothing is being corrected."));
}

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

void Backend::clearMessage() {
    if (m_message.isEmpty())
        return;
    m_message.clear();
    emit messageChanged();
}

void Backend::scheduleApply() {
    if (!m_applyTimer.isActive())
        m_applyTimer.start();
}

void Backend::applyNow() {
    if (!m_engine->hasSink())
        return;

    QVector<QPair<QString, double>> controls;
    controls.reserve(2 * (kBandCount * 9 + 1));
    // An engine from before the speakers were separate has only the left
    // names, plays them on both sides and ignores the rest.
    const auto side = [&](const QVector<Band> &bands, const QString &prefix, const QString &preamp) {
        for (int i = 0; i < bands.size(); ++i) {
            const Band &band = bands[i];
            const double freq = clampValue(band.freq, kMinFreq, kMaxFreq);
            const double q = clampValue(band.q, kMinQ, kMaxQ);
            const QString base = prefix + QString::number(i);

            // Every band owns a low shelf, a peak and a high shelf node, always
            // in the chain. A type with zero gain is transparent, so switching
            // type is just a matter of which one carries the gain.
            const bool on = band.enabled && !m_bypass;
            const auto node = [&](const char *name, BandType type) {
                controls.append({base + name + ":Freq", freq});
                controls.append({base + name + ":Q", q});
                controls.append({base + name + ":Gain", on && band.type == type ? band.gain : 0.0});
            };
            node("ls", BandType::LowShelf);
            node("pk", BandType::Peaking);
            node("hs", BandType::HighShelf);
        }
        // A high shelf at DC is a pure gain, which is exactly what a preamp is.
        controls.append({preamp + ":Gain", m_bypass ? 0.0 : m_preamp});
    };
    side(leftBands(), QStringLiteral("b"), QStringLiteral("pre"));
    side(rightBands(), QStringLiteral("r"), QStringLiteral("rpre"));

    m_engine->pushControls(controls);
}

void Backend::schedulePersist() {
    if (!m_persistTimer.isActive())
        m_persistTimer.start();
}

void Backend::persistNow() {
    if (!m_follow)
        m_store.saveState(currentPreset(), m_bypass);
}

Preset Backend::currentPreset() const {
    Preset preset;
    preset.name = m_presetName;
    preset.preamp = m_preamp;
    preset.bands = leftBands();
    if (m_split)
        preset.right = rightBands();
    return preset;
}

void Backend::setEngineState(const QString &state) {
    if (m_engineState == state)
        return;
    m_engineState = state;
    emit engineStateChanged();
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

void Backend::showMessage(const QString &message) {
    m_message = message;
    emit messageChanged();
}

void Backend::reconnect() {
    if (!m_engine->connected() && !m_engine->start()) {
        setEngineState("offline");
        return;
    }
    if (m_engine->hasSink()) {
        setEngineState("live");
        return;
    }
    // The daemon is up but the sink is not there: the engine config is not
    // installed, or PipeWire started before it was.
    setEngineState("missing");
}
