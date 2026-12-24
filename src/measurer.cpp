#include "measurer.h"

#include "dsp.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kRate = 48000;
constexpr int kBetweenSides = 600;
constexpr int kMostPositions = 20;
// The bass needs this much over the noise to be corrected with confidence.
constexpr double kClearBassDb = 15.0;
constexpr double kErrorFromHz = 32.0;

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

QJsonObject toJson(const Response &response) {
    QJsonArray db, clear;
    for (const ResponsePoint &point : response) {
        db.append(std::round(point.db * 100.0) / 100.0);
        clear.append(std::round(point.clearDb * 10.0) / 10.0);
    }
    return {{"db", db}, {"clear", clear}};
}

// Empty when it is not on the grid measuredResponse() uses.
Response fromJson(const QJsonObject &object) {
    const QVector<double> grid = responseGrid();
    const QJsonArray db = object.value("db").toArray(), clear = object.value("clear").toArray();
    if (db.size() != grid.size() || clear.size() != grid.size())
        return {};
    Response response;
    for (int i = 0; i < grid.size(); ++i)
        response.append({grid[i], db[i].toDouble(-200.0), clear[i].toDouble(0.0)});
    return response;
}

double medianClear(const Response &response, double from, double to) {
    QVector<double> values;
    for (const ResponsePoint &point : response) {
        if (point.freq >= from && point.freq <= to)
            values.append(point.clearDb);
    }
    std::nth_element(values.begin(), values.begin() + values.size() / 2, values.end());
    return values[values.size() / 2];
}

} // namespace

Measurer::Measurer(QObject *parent, QString file)
    : QObject(parent)
    , m_file(file.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
                                  + "/measurement.json"
                            : file) {
    m_settings.target = {Target::Shape::Flat, 6.6};

    m_wait.setSingleShot(true);
    connect(&m_wait, &QTimer::timeout, this, &Measurer::playNext);
    // Dragging a slider asks for this many times a second.
    m_workOut.setSingleShot(true);
    m_workOut.setInterval(80);
    connect(&m_workOut, &QTimer::timeout, this, [this] {
        workOut();
        save();
    });
    connect(&m_recorder, &SweepRecorder::finished, this, &Measurer::onFinished);
    connect(&m_recorder, &SweepRecorder::failed, this,
            [this](const QString &message) { setState("idle", message); });
    connect(&m_recorder, &SweepRecorder::progressed, this, [this](double progress, double) {
        m_progress = progress;
        emit progressChanged();
    });
    load();
    workOut();
}

void Measurer::setOutput(const QString &name) {
    if (busy() || name == m_output)
        return;
    m_output = name;
    emit setupChanged();
    save();
}

void Measurer::setMicrophone(const QString &name) {
    if (busy() || name == m_microphone)
        return;
    m_microphone = name;
    emit setupChanged();
    save();
}

QString Measurer::calibrationName() const {
    return m_calibration.ok ? QFileInfo(m_calibrationPath).fileName() : QString();
}

void Measurer::setLevelDb(double level) {
    const double value = std::clamp(std::round(level), kQuietestDb, kLoudestDb);
    if (busy() || value == m_levelDb)
        return;
    m_levelDb = value;
    emit setupChanged();
    save();
}

QString Measurer::target() const {
    return m_settings.target.shape == Target::Shape::Harman ? QStringLiteral("harman") : QStringLiteral("flat");
}

void Measurer::setTarget(const QString &target) {
    if (target == this->target())
        return;
    m_settings.target.shape = target == QLatin1String("harman") ? Target::Shape::Harman : Target::Shape::Flat;
    emit targetChanged();
    m_workOut.start();
}

void Measurer::setBassDb(double gain) {
    m_settings.target.bassDb = std::clamp(gain, 0.0, 10.0);
    emit targetChanged();
    m_workOut.start();
}

void Measurer::setTrebleDb(double gain) {
    m_settings.trebleDb = std::clamp(gain, 0.0, m_settings.maxBoostDb);
    emit targetChanged();
    m_workOut.start();
}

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

void Measurer::refreshDevices() {
    if (busy())
        return;
    m_outputs = devicesFromJson(ask("pactl", {"--format=json", "list", "sinks"}), true);
    m_microphones = devicesFromJson(ask("pactl", {"--format=json", "list", "sources"}), false);
    emit devicesChanged();

    const auto has = [](const QVariantList &devices, const QString &name) {
        return std::any_of(devices.begin(), devices.end(),
                           [&](const QVariant &device) { return device.toMap().value("name") == name; });
    };
    if (!has(m_outputs, m_output)) {
        // What Recurve feeds now is what is worth correcting. With neither,
        // choose nothing: guessing could play into headphones.
        const QString fed = QString::fromUtf8(ask("recurve-output", {"target"})).trimmed();
        m_output = has(m_outputs, fed) ? fed : QString();
    }
    if (!has(m_microphones, m_microphone)) {
        m_microphone.clear();
        for (const QVariant &device : std::as_const(m_microphones)) {
            if (device.toMap().value("name").toString().contains("umik", Qt::CaseInsensitive))
                m_microphone = device.toMap().value("name").toString();
        }
    }
    emit setupChanged();
}

void Measurer::loadCalibration(const QUrl &url) {
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setState(m_state, tr("Cannot read %1").arg(path));
        return;
    }
    const MicCalibration calibration = parseMicCalibration(QString::fromUtf8(file.read(1 << 20)));
    if (!calibration.ok) {
        setState(m_state, calibration.error);
        return;
    }
    m_calibration = calibration;
    m_calibrationPath = path;
    setState(m_state);
    emit setupChanged();
    workOut();
    save();
}

void Measurer::clearCalibration() {
    m_calibration = {};
    m_calibrationPath.clear();
    emit setupChanged();
    workOut();
    save();
}

void Measurer::setState(const QString &state, const QString &error) {
    m_state = state;
    m_error = error;
    if (state != "left" && state != "right")
        m_progress = 0.0;
    emit stateChanged();
    emit progressChanged();
}

void Measurer::measure() {
    if (busy())
        return;
    if (m_output.isEmpty() || m_microphone.isEmpty()) {
        setState("idle", tr("Choose an output and a microphone first."));
        return;
    }
    if (m_positions.size() >= kMostPositions) {
        setState("idle", tr("That is plenty of positions. Remove one to add another."));
        return;
    }
    m_spec.rate = kRate;
    m_spec.levelDb = m_levelDb;
    m_left = {};
    setState("waiting");
    m_wait.start(m_startDelay);
}

void Measurer::stop() {
    m_wait.stop();
    m_recorder.cancel();
    if (busy())
        setState("idle");
}

void Measurer::playNext() {
    const bool right = m_left.ok;
    // Before start(): that may already report a failure.
    setState(right ? "right" : "left");
    m_recorder.start({m_output, m_microphone,
                      right ? SweepRecorder::Channel::Right : SweepRecorder::Channel::Left, kRate,
                      makeSweep(m_spec)});
}

void Measurer::onFinished(const QVector<float> &recording, int lead) {
    const bool right = m_state == "right";
    const SweepResult sweep = analyseSweep(recording, lead, m_spec);
    if (!sweep.ok) {
        setState("idle", (right ? tr("Right speaker: %1") : tr("Left speaker: %1")).arg(sweep.error));
        return;
    }
    if (!right) {
        m_left = sweep;
        m_wait.start(kBetweenSides);
        return;
    }
    setState("idle");
    addPosition(m_left, sweep);
}

void Measurer::addPosition(const SweepResult &left, const SweepResult &right) {
    const Position position{measuredResponse(left, kRate, {}), measuredResponse(right, kRate, {})};
    m_positions.append(position);
    const double bass = std::min(medianClear(position.left, 40.0, 120.0), medianClear(position.right, 40.0, 120.0));
    m_advice = bass < kClearBassDb
                   ? tr("Usable, but the bass is close to the room's noise. Raise the sweep level a little if you can.")
                   : tr("Clean recording.");
    workOut();
    save();
}

void Measurer::removeLast() {
    if (busy() || m_positions.isEmpty())
        return;
    m_positions.removeLast();
    m_advice.clear();
    workOut();
    save();
}

void Measurer::startOver() {
    if (busy())
        return;
    m_positions.clear();
    m_advice.clear();
    workOut();
    save();
}

void Measurer::setSeparate(bool separate) {
    if (separate == m_separate)
        return;
    m_separate = separate;
    emit targetChanged();
    m_workOut.start();
}

void Measurer::workOut() {
    m_workOut.stop();
    m_correction = {};
    m_right = {};
    m_result = {};
    if (m_positions.isEmpty()) {
        emit resultChanged();
        return;
    }

    double before = 0.0, after = 0.0;
    int count = 0;
    const auto correct = [&](const QVector<Response> &sweeps, Correction *correction) {
        Response room = averageResponses(sweeps);
        for (ResponsePoint &point : room)
            point.db -= m_calibration.at(point.freq);
        *correction = correctRoom(room, m_settings, kRate);

        QVariantList measured, wanted, corrected;
        for (const ResponsePoint &point : std::as_const(room)) {
            const double now = point.db - correction->levelDb;
            const double goal = targetDb(m_settings.target, point.freq);
            const double then = now + responseDb(correction->bands, 0.0, false, kRate, point.freq);
            measured.append(now);
            wanted.append(goal);
            corrected.append(then);
            if (point.freq >= std::max(kErrorFromHz, correction->lowestHz) && point.freq <= m_settings.highestHz) {
                before += std::pow(now - goal, 2);
                after += std::pow(then - goal, 2);
                ++count;
            }
        }
        return QVariantMap{{"measured", measured}, {"wanted", wanted}, {"corrected", corrected}};
    };

    QVector<Response> left, right;
    for (const Position &position : std::as_const(m_positions)) {
        left << position.left;
        right << position.right;
    }
    QVariantMap curves;
    if (m_separate) {
        curves.insert("left", correct(left, &m_correction));
        curves.insert("right", correct(right, &m_right));
    } else {
        curves.insert("both", correct(left + right, &m_correction));
    }
    const bool ok = m_correction.ok && (!m_separate || m_right.ok);
    m_result = {{"ok", ok},
                {"error", m_correction.ok ? m_right.error : m_correction.error},
                {"bands", int(std::max(m_correction.bands.size(), m_right.bands.size()))},
                // One preamp for both, or the balance would shift.
                {"preamp", std::min(m_correction.preamp, m_right.preamp)},
                {"before", std::sqrt(before / std::max(count, 1))},
                {"after", std::sqrt(after / std::max(count, 1))},
                {"curves", curves}};
    emit resultChanged();
}

void Measurer::apply() {
    // A slider may have moved a moment ago.
    if (m_workOut.isActive())
        workOut();
    if (busy() || !m_result.value("ok").toBool())
        return;
    QString name = m_settings.target.shape == Target::Shape::Harman ? tr("Room Harman") : tr("Room Flat");
    if (m_separate)
        name = tr("%1 L/R", "each speaker corrected by itself").arg(name);
    emit ready(name, m_correction.bands, m_right.bands, m_result.value("preamp").toDouble());
}

void Measurer::load() {
    QFile file(m_file);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
    m_output = object.value("output").toString();
    m_microphone = object.value("microphone").toString();
    m_levelDb = std::clamp(object.value("level").toDouble(m_levelDb), kQuietestDb, kLoudestDb);
    m_settings.target.shape = object.value("target").toString() == "harman" ? Target::Shape::Harman
                                                                             : Target::Shape::Flat;
    m_settings.target.bassDb = std::clamp(object.value("bass").toDouble(6.6), 0.0, 10.0);
    m_settings.trebleDb = std::clamp(object.value("treble").toDouble(0.0), 0.0, m_settings.maxBoostDb);
    m_separate = object.value("separate").toBool(true);
    // Kept as text, so a calibration file that is moved still applies.
    m_calibrationPath = object.value("calibration").toString();
    m_calibration = parseMicCalibration(object.value("calibrationText").toString());
    for (const QJsonValue &value : object.value("positions").toArray()) {
        const Position position{fromJson(value.toObject().value("left").toObject()),
                                fromJson(value.toObject().value("right").toObject())};
        if (!position.left.isEmpty() && !position.right.isEmpty() && m_positions.size() < kMostPositions)
            m_positions.append(position);
    }
}

void Measurer::save() const {
    if (!QDir().mkpath(QFileInfo(m_file).absolutePath()))
        return;
    QJsonArray positions;
    for (const Position &position : m_positions)
        positions.append(QJsonObject{{"left", toJson(position.left)}, {"right", toJson(position.right)}});
    QString calibration;
    for (const MicCalibration::Point &point : m_calibration.points)
        calibration += QString("%1 %2\n").arg(point.freq).arg(point.db);
    const QJsonObject object{{"output", m_output},
                             {"microphone", m_microphone},
                             {"level", m_levelDb},
                             {"target", target()},
                             {"bass", m_settings.target.bassDb},
                             {"treble", m_settings.trebleDb},
                             {"separate", m_separate},
                             {"calibration", m_calibrationPath},
                             {"calibrationText", calibration},
                             {"positions", positions}};
    QSaveFile file(m_file);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
    file.commit();
}
