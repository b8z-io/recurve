#include "backend.h"

#include "correction.h"
#include "dsp.h"
#include "engine.h"
#include "rew.h"

#include <QDir>
#include <QDateTime>
#include <QFile>
#include <QLocale>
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

    m_engine = new AudioEngine(this);
    connect(m_engine, &AudioEngine::sinkFound, this, [this] {
        setEngineState("live");
        if (m_follow) {
            Preset state;
            if (m_store.loadState(&state, &m_bypass, &m_fair, &m_timed))
                adoptBands(state.bands, state.name, state.preamp, true, state.right, state.timing);
        }
        m_engine->requestControls();
        scheduleApply();
    });
    connect(m_engine, &AudioEngine::controlsRead, this, [this](const QVariantMap &values) {
        if (!values.contains("pre:Gain") || m_engineSplit == values.contains("rpre:Gain"))
            return;
        m_engineSplit = !m_engineSplit;
        emit needsRestartChanged();
    });
    connect(this, &Backend::revisionChanged, this, &Backend::needsRestartChanged);
    connect(this, &Backend::presetChanged, this, &Backend::presetListChanged); // which one is in use
    connect(this, &Backend::engineStateChanged, this, &Backend::needsRestartChanged);
    connect(m_engine, &AudioEngine::sinkLost, this, [this] { setEngineState(m_engine->state()); });
    connect(m_engine, &AudioEngine::rateChanged, this, [this](int rate) {
        // The drawn curve is computed from the running rate, so a rate switch
        // is a visible change even when not a single band moved.
        m_sampleRate = rate;
        ++m_revision;
        emit revisionChanged();
    });
    connect(m_engine, &AudioEngine::failed, this, [this](const QString &error) {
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
    if (m_store.loadState(&state, &bypass, &m_fair, &m_timed)) {
        m_bypass = bypass;
        adoptBands(state.bands, state.name, state.preamp, true, state.right, state.timing);
        emit bypassChanged();
    } else {
        Preset first;
        if (!firstPreset().isEmpty() && m_store.load(firstPreset(), &first))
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
                         const QVector<Band> &right, const Timing &timing) {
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
    m_timing = timing;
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
    // An empty band first. One that is only switched off may be wanted again, so
    // it goes last.
    for (int i = 0; row < 0 && i < bands.size(); ++i) {
        if (Band::qFuzzyZero(bands[i].gain))
            row = i;
    }
    for (int i = 0; row < 0 && i < bands.size(); ++i) {
        if (!bands[i].enabled)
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

void Backend::setFair(bool fair) {
    if (m_fair == fair)
        return;
    m_fair = fair;
    emit bypassChanged();
    scheduleApply();
    schedulePersist();
}

// How much louder or quieter the correction makes music, which has about the
// same energy in every octave, for an ear that hears less of the deep bass and
// more of the upper midrange (the curve ITU-R BS.1770 uses, roughly).
double Backend::bypassDb() const {
    if (!m_fair)
        return 0.0;
    double before = 0.0, after = 0.0;
    for (const bool right : {false, true}) {
        const QVector<Band> &bands = right ? rightBands() : leftBands();
        const double trim = m_timed ? (right ? m_timing.rightTrimDb : m_timing.leftTrimDb) : 0.0;
        for (double freq = 30.0; freq < 15000.0; freq *= 1.06) {
            const double low = std::pow(freq / 60.0, 4.0);
            const double weight = low / (1.0 + low) * (freq > 1500.0 ? 2.5 : 1.0);
            before += weight;
            after += weight * std::pow(10.0, (trim + responseDb(bands, m_preamp, false, m_sampleRate, freq)) / 10.0);
        }
    }
    // Never up: that could clip.
    return std::min(0.0, std::round(100.0 * std::log10(after / before)) / 10.0);
}

void Backend::setTimed(bool timed) {
    if (m_timed == timed)
        return;
    m_timed = timed;
    emit presetChanged();
    scheduleApply();
    schedulePersist();
}

QString Backend::timingText() const {
    if (m_timing.none())
        return {};
    QStringList parts;
    if (m_timing.phase())
        parts << tr("Lows, mids and highs lined up. Everything plays %1 ms later.").arg(phaseLatencyMs(m_timing));
    const double left = m_timing.leftDelayMs, right = m_timing.rightDelayMs;
    if (std::abs(left - right) >= 0.005)
        parts << (left > right ? tr("Left speaker held back %1 ms.") : tr("Right speaker held back %1 ms."))
                     .arg(std::abs(left - right), 0, 'f', 2);
    if (m_timing.leftTrimDb < 0.0 || m_timing.rightTrimDb < 0.0)
        parts << (m_timing.leftTrimDb < 0.0 ? tr("Left speaker turned down %1 dB.") : tr("Right speaker turned down %1 dB."))
                     .arg(-std::min(m_timing.leftTrimDb, m_timing.rightTrimDb), 0, 'f', 1);
    return parts.join(' ');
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

QVariantList Backend::change() const {
    QVariantList values;
    for (const double freq : responseGrid())
        values.append(m_bypass ? 0.0 : responseDb(m_model.bands(), 0.0, false, m_sampleRate, freq));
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
                              const QVector<Band> &right, double preamp, const Timing &timing) {
    // Dated, as a row of numbered ones says nothing about which is which.
    const QStringList taken = m_store.names();
    const QString dated = QStringLiteral("%1 %2").arg(name, QLocale().toString(QDateTime::currentDateTime(), "d MMM HH:mm"));
    QString free = dated;
    for (int i = 2; taken.contains(PresetStore::slug(free)); ++i)
        free = QStringLiteral("%1 (%2)").arg(dated).arg(i);
    m_timed = true;
    adoptBands(bands, free, preamp, true, right, timing);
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
    adoptBands(preset.bands, preset.name, preset.preamp, true, preset.right, preset.timing);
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

QVariantList Backend::presets() const {
    QVariantList list;
    const QString current = m_presetName.isEmpty() ? QString() : PresetStore::slug(m_presetName);
    for (const PresetStore::Entry &entry : m_store.list()) {
        list.append(QVariantMap{{"file", entry.file},
                                {"name", entry.name},
                                {"saved", QLocale().toString(entry.saved, "d MMM yyyy, HH:mm")},
                                {"current", entry.file == current}});
    }
    return list;
}

bool Backend::deletePreset(const QString &name) {
    QString error;
    PresetStore::Kept kept;
    if (!m_store.keep(name, &kept, &error) || !m_store.remove(name, &error)) {
        showMessage(tr("Could not delete: %1").arg(error));
        return false;
    }
    m_deleted.append(kept);
    emit presetListChanged();
    showMessage(tr("Deleted %1.").arg(kept.name));
    return true;
}

bool Backend::undoDeletePreset() {
    if (m_deleted.isEmpty())
        return false;
    QString error;
    if (!m_store.putBack(m_deleted.last(), &error)) {
        showMessage(tr("Could not put it back: %1").arg(error));
        return false;
    }
    showMessage(tr("%1 is back.").arg(m_deleted.takeLast().name));
    emit presetListChanged();
    return true;
}

bool Backend::renamePreset(const QString &name, const QString &to) {
    if (to.trimmed().isEmpty()) {
        showMessage(tr("Give the preset a name first."));
        return false;
    }
    QString error;
    const bool current = !m_presetName.isEmpty() && PresetStore::slug(m_presetName) == PresetStore::slug(name);
    if (!m_store.rename(name, to, &error)) {
        showMessage(tr("Could not rename: %1").arg(error));
        return false;
    }
    if (current) {
        m_presetName = to.trimmed();
        emit presetChanged();
        persistNow();
    }
    emit presetListChanged();
    return true;
}

void Backend::resetFlat() {
    m_split = false;
    m_other.clear();
    m_side = 0;
    m_model.resetAll();
    m_timing = {};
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

    const auto playable = [this](QVector<Band> bands) {
        for (Band &band : bands) {
            band.freq = clampValue(band.freq, kMinFreq, kMaxFreq);
            band.q = clampValue(band.q, kMinQ, kMaxQ);
            band.enabled = band.enabled && !m_bypass;
        }
        return bands;
    };
    m_engine->play(playable(leftBands()), playable(rightBands()), m_bypass ? bypassDb() : m_preamp,
                   m_bypass || !m_timed ? Timing() : m_timing);
}

void Backend::schedulePersist() {
    if (!m_persistTimer.isActive())
        m_persistTimer.start();
}

void Backend::persistNow() {
    if (!m_follow)
        m_store.saveState(currentPreset(), m_bypass, m_fair, m_timed);
}

Preset Backend::currentPreset() const {
    Preset preset;
    preset.name = m_presetName;
    preset.preamp = m_preamp;
    preset.bands = leftBands();
    if (m_split)
        preset.right = rightBands();
    preset.timing = m_timing;
    return preset;
}

void Backend::setEngineState(const QString &state) {
    if (m_engineState == state)
        return;
    m_engineState = state;
    emit engineStateChanged();
}

void Backend::showMessage(const QString &message) {
    m_message = message;
    emit messageChanged();
}

void Backend::reconnect() {
    if (!m_engine->connected())
        m_engine->start();
    setEngineState(m_engine->state());
}
