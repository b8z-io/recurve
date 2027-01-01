#include "measurer.h"

#include "analysis.h"
#include "devices.h"
#include "dsp.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCoreApplication>
#include <QDateTime>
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
// Fewer positions than this cannot tell the speaker from the room.
constexpr int kPositionsForPhase = 3;
// Lining up has to help by at least this much to be worth its latency.
constexpr double kWorthLining = 0.9;
// Changing the timing can make peaks a little higher.
constexpr double kPhaseHeadroomDb = 1.5;
constexpr double kMostTrimDb = 6.0;

QVector<float> kept(const SweepResult &sweep) {
    QVector<float> impulse = sweep.impulse.mid(std::max(0, sweep.peakIndex - kKeptBefore), kKeptLength);
    impulse.resize(kKeptLength);
    return impulse;
}

QString packed(const QVector<float> &values) {
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(values.constData()),
                                          values.size() * qsizetype(sizeof(float))).toBase64());
}

QVector<float> unpacked(const QJsonValue &value) {
    const QByteArray raw = QByteArray::fromBase64(value.toString().toLatin1());
    if (raw.size() != kKeptLength * qsizetype(sizeof(float)))
        return {};
    QVector<float> values(kKeptLength);
    std::copy(raw.begin(), raw.end(), reinterpret_cast<char *>(values.data()));
    return values;
}

QVariantList numbers(const QVector<double> &values) {
    QVariantList list;
    for (const double value : values)
        list.append(value);
    return list;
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
            [this](const QString &message) {
                if (m_state == "timing") {
                    // The position itself is fine.
                    setState("idle");
                    setGap({});
                    review(m_left, m_rightSweep);
                    return;
                }
                setState("idle", message);
            });
    connect(&m_recorder, &SweepRecorder::progressed, this, [this](double progress, double) {
        m_progress = progress;
        emit progressChanged();
    });
    m_saveSoon.setSingleShot(true);
    m_saveSoon.setInterval(400);
    connect(&m_saveSoon, &QTimer::timeout, this, [this] { save(); });
    load();
    workOutTiming();
    workOut();
}

Measurer::~Measurer() {
    if (m_saveSoon.isActive())
        save();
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
    const MicFile file = m_calibrations.value(m_microphone);
    return file.calibration.ok ? QFileInfo(file.path).fileName() : QString();
}

// Of the microphone that did the measuring, whichever is chosen now.
const MicCalibration Measurer::calibration() const {
    return m_calibrations.value(m_measuredWith.isEmpty() ? m_microphone : m_measuredWith).calibration;
}

bool Measurer::readyToMeasure() {
    if (m_output.isEmpty() || m_microphone.isEmpty()) {
        setState("idle", tr("Choose an output and a microphone first."));
        return false;
    }
    if (!m_measuredWith.isEmpty() && m_measuredWith != m_microphone) {
        setState("idle", tr("So far another microphone did the measuring. Choose that one again, or start over."));
        return false;
    }
    return true;
}

void Measurer::setShowFft(bool show) {
    if (show == m_showFft)
        return;
    m_showFft = show;
    emit targetChanged();
    save();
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
    return m_settings.target.shape == Target::Shape::Harman ? QStringLiteral("harman")
           : m_settings.target.shape == Target::Shape::Warm ? QStringLiteral("warm")
                                                            : QStringLiteral("flat");
}

void Measurer::setTarget(const QString &target) {
    if (target == this->target())
        return;
    m_settings.target.shape = target == QLatin1String("harman") ? Target::Shape::Harman
                              : target == QLatin1String("warm") ? Target::Shape::Warm
                                                                : Target::Shape::Flat;
    m_settings.target.bassDb = m_settings.target.shape == Target::Shape::Warm ? m_warmBass : m_harmanBass;
    emit targetChanged();
    m_workOut.start();
}

void Measurer::setBassDb(double gain) {
    m_settings.target.bassDb = std::clamp(gain, 0.0, 10.0);
    (m_settings.target.shape == Target::Shape::Warm ? m_warmBass : m_harmanBass) = m_settings.target.bassDb;
    emit targetChanged();
    m_workOut.start();
}

void Measurer::setTrebleDb(double gain) {
    m_settings.trebleDb = std::clamp(gain, 0.0, m_settings.maxBoostDb);
    emit targetChanged();
    m_workOut.start();
}

void Measurer::setSoftenDb(double cut) {
    m_settings.softenDb = std::clamp(cut, 0.0, 6.0);
    emit targetChanged();
    m_workOut.start();
}

void Measurer::setStrength(double percent) {
    m_settings.strength = std::clamp(percent / 100.0, 0.0, 1.0);
    emit targetChanged();
    m_workOut.start();
}

void Measurer::setFullRange(bool full) {
    if (full == m_fullRange)
        return;
    m_fullRange = full;
    emit targetChanged();
    m_workOut.start();
}

void Measurer::setTiming(const QString &mode) {
    if (mode == m_timingMode || (mode != "off" && mode != "align" && mode != "full"))
        return;
    m_timingMode = mode;
    emit targetChanged();
    m_workOut.start();
}

QString Measurer::questionHint() const {
    if (m_question.isEmpty())
        return {};
    if (m_askedLeft.slipped || m_askedRight.slipped)
        return tr("No room does that. Measure again, with other programs closed.");
    // Echoes come after the sound. Early is what a hole in the sweep looks like.
    return m_question.contains(tr("early")) ? tr("Early can mean that some sound was lost. Best measure again.")
                                            : tr("Usually just the room's echo. If you heard the tone stutter, measure again.");
}

void Measurer::refreshDevices() {
    if (busy())
        return;
    const AudioDevices devices = audioDevices();
    m_outputs = devices.outputs;
    m_microphones = devices.microphones;
    emit devicesChanged();

    const auto has = [](const QVariantList &devices, const QString &name) {
        return std::any_of(devices.begin(), devices.end(),
                           [&](const QVariant &device) { return device.toMap().value("name") == name; });
    };
    if (!has(m_outputs, m_output)) {
        // What Recurve feeds now is what is worth correcting. With neither,
        // choose nothing: guessing could play into headphones.
        m_output = has(m_outputs, devices.current) ? devices.current : QString();
    }
    if (!has(m_microphones, m_microphone)) {
        m_microphone.clear();
        for (const QVariant &device : std::as_const(m_microphones)) {
            // The usual measurement microphones, and any that has been set up here.
            const QString name = device.toMap().value("name").toString();
            const QString description = device.toMap().value("description").toString().remove('-').remove(' ');
            bool known = m_calibrations.contains(name);
            for (const char *usual : {"umik", "omnimic", "umm6", "imm6"})
                known = known || description.contains(QLatin1String(usual), Qt::CaseInsensitive);
            if (known && (m_microphone.isEmpty() || name == m_measuredWith))
                m_microphone = name;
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
    m_calibrations.insert(m_microphone, {path, calibration});
    setState(m_state);
    emit setupChanged();
    workOut();
    save();
}

void Measurer::clearCalibration() {
    m_calibrations.remove(m_microphone);
    emit setupChanged();
    workOut();
    save();
}

void Measurer::setState(const QString &state, const QString &error) {
    m_state = state;
    m_error = error;
    if (state != "left" && state != "right" && state != "timing")
        m_progress = 0.0;
    emit stateChanged();
    emit progressChanged();
}

void Measurer::measure() {
    if (busy())
        return;
    if (!readyToMeasure())
        return;
    if (m_positions.size() >= kMostPositions) {
        setState("idle", tr("That is plenty of positions. Remove one to add another."));
        return;
    }
    begin(Job::Position);
}

void Measurer::begin(Job job) {
    m_job = job;
    m_spec.rate = kRate;
    m_spec.levelDb = m_levelDb;
    m_left = {};
    ask({});
    setState("waiting");
    m_wait.start(m_startDelay);
}

void Measurer::measureClose(const QString &side) {
    if (busy())
        return;
    if (!readyToMeasure())
        return;
    m_closeSide = side == QLatin1String("right") ? 1 : 0;
    begin(Job::Close);
}

void Measurer::check() {
    if (m_workOut.isActive())
        workOut();
    if (busy() || !m_result.value("ok").toBool())
        return;
    if (!readyToMeasure())
        return;
    begin(Job::Check);
}

QVector<float> Measurer::corrected(const QVector<float> &sound, bool right) const {
    const QVector<Band> &bands = right && m_separate ? m_right.bands : m_correction.bands;
    const double gain = std::pow(10.0, (m_result.value("preamp").toDouble()
                                        + (right ? m_timing.rightTrimDb : m_timing.leftTrimDb)) / 20.0);
    QVector<float> out = m_timing.phase() ? convolved(sound, phaseFilter(right ? m_timing.right : m_timing.left, kRate, phaseLatencyMs(m_timing)))
                                          : sound;
    for (const Band &band : bands) {
        if (band.flat())
            continue;
        const Biquad b = makeBiquad(band.type, kRate, band.freq, band.q, band.gain);
        double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        for (float &value : out) {
            const double y = b.b0 * value + b.b1 * x1 + b.b2 * x2 - b.a1 * y1 - b.a2 * y2;
            x2 = x1;
            x1 = value;
            y2 = y1;
            y1 = y;
            value = float(y);
        }
    }
    for (float &value : out)
        value = float(value * gain);
    return out;
}

void Measurer::stop() {
    m_wait.stop();
    m_recorder.cancel();
    ask({});
    if (busy())
        setState("idle");
}

void Measurer::playNext() {
    if (m_state == "right") {
        // After both sweeps at the seat: which speaker is nearer?
        setState("timing");
        const Turns turns = makeTurns(kRate, m_levelDb);
        SweepRecorder::Request request{m_output, m_microphone, SweepRecorder::Channel::Turns, kRate, turns.sound};
        request.rightFrom = turns.rightFrom;
        request.rightTo = turns.rightTo;
        m_recorder.start(request);
        return;
    }
    const bool right = m_job == Job::Close ? m_closeSide == 1 : m_left.ok;
    // Before start(): that may already report a failure.
    setState(right ? "right" : "left");
    const QVector<float> sweep = makeSweep(m_spec);
    m_recorder.start({m_output, m_microphone,
                      right ? SweepRecorder::Channel::Right : SweepRecorder::Channel::Left, kRate,
                      m_job == Job::Check ? corrected(sweep, right) : sweep});
}

void Measurer::onFinished(const QVector<float> &recording, int lead) {
    if (m_state == "timing") {
        const Gap gap = analyseTurns(recording, lead, kRate);
        setState("idle");
        setGap(gap);
        review(m_left, m_rightSweep);
        return;
    }
    const bool right = m_state == "right";
    const SweepResult sweep = analyseSweep(recording, lead, m_spec);
    if (!sweep.ok) {
        setState("idle", (right ? tr("Right speaker: %1") : tr("Left speaker: %1")).arg(sweep.error));
        return;
    }
    if (m_job == Job::Close) {
        setState("idle");
        addClose(m_closeSide, sweep);
        return;
    }
    if (!right) {
        m_left = sweep;
        m_wait.start(kBetweenSides);
        return;
    }
    if (m_job == Job::Check) {
        setState("idle");
        addCheck(m_left, sweep);
        return;
    }
    if (m_positions.isEmpty()) {
        m_rightSweep = sweep;
        m_wait.start(kBetweenSides);
        return;
    }
    setState("idle");
    review(m_left, sweep);
}

void Measurer::addClose(int side, const SweepResult &sweep) {
    const QVector<float> impulse = kept(sweep);
    m_measuredWith = m_microphone;
    m_close[side] = speakerResponse(impulse, firstArrival(impulse, kRate), kRate);
    m_advice = side == 0 ? tr("Left speaker done. Now the right one, from the same distance.") : tr("Right speaker done.");
    if (leftClose() && rightClose())
        m_advice = m_fullRange ? tr("Both speakers known. The whole range is corrected now.")
                               : tr("Both speakers known. Set Range to Full to correct them too.");
    workOut();
    save();
}

void Measurer::addCheck(const SweepResult &left, const SweepResult &right) {
    const double preamp = m_result.value("preamp").toDouble();
    for (const bool side : {false, true}) {
        const SweepResult &sweep = side ? right : left;
        m_checked[side] = measuredResponse(sweep, kRate, {});
        // At the level of the room, so that the curves lie on one another.
        for (ResponsePoint &point : m_checked[side])
            point.db -= preamp + (side ? m_timing.rightTrimDb : m_timing.leftTrimDb);
        m_checkedLate[side] = lateness({kept(sweep)}, kRate);
    }
    m_advice = tr("Checked. See Explain, Check for what the correction really does.");
    workOut();
}

void Measurer::setGap(const Gap &gap) {
    m_gap = gap;
    m_workOut.start();
}

void Measurer::ask(const QString &question) {
    if (question.isEmpty())
        m_askedLeft = m_askedRight = {};
    if (question == m_question)
        return;
    m_question = question;
    emit questionChanged();
}

void Measurer::review(const SweepResult &left, const SweepResult &right) {
    QStringList doubts;
    if (!left.doubt.isEmpty())
        doubts << tr("Left speaker: %1").arg(left.doubt);
    if (!right.doubt.isEmpty())
        doubts << tr("Right speaker: %1").arg(right.doubt);
    // Whatever was kept before, a slip is worth asking about.
    if (doubts.isEmpty() || (m_keepsDoubts && !left.slipped && !right.slipped)) {
        addPosition(left, right);
        // Kept without asking, so at least say it.
        if (!doubts.isEmpty()) {
            m_advice = tr("Kept. %1").arg(doubts.join(' '));
            emit resultChanged();
        }
        return;
    }
    m_askedLeft = left;
    m_askedRight = right;
    ask(doubts.join(' '));
}

void Measurer::keep() {
    if (busy() || m_question.isEmpty())
        return;
    SweepResult left = m_askedLeft, right = m_askedRight;
    if (!left.slipped && !right.slipped)
        m_keepsDoubts = true;
    const QString doubts = m_question;
    ask({});
    addPosition(left, right);
    m_advice = tr("Kept. %1").arg(doubts);
    emit resultChanged();
}

void Measurer::addPosition(const SweepResult &left, const SweepResult &right) {
    const Position position{measuredResponse(left, kRate, {}), measuredResponse(right, kRate, {}), kept(left), kept(right)};
    m_positions.append(position);
    m_measuredWith = m_microphone;
    const double bass = std::min(medianClear(position.left, 40.0, 120.0), medianClear(position.right, 40.0, 120.0));
    m_advice = bass < kClearBassDb
                   ? tr("Usable, but the bass is close to the room's noise. Raise the sweep level a little if you can.")
                   : tr("Clean recording.");
    forgetCheck();
    workOutTiming();
    workOut();
    save();
    saveImpulses();
}

void Measurer::removeLast() {
    if (busy() || m_positions.isEmpty())
        return;
    m_positions.removeLast();
    m_advice.clear();
    if (m_positions.isEmpty())
        m_gap = {};
    if (m_positions.isEmpty() && !leftClose() && !rightClose())
        m_measuredWith.clear();
    forgetCheck();
    workOutTiming();
    workOut();
    save();
    saveImpulses();
}

void Measurer::startOver() {
    if (busy())
        return;
    m_positions.clear();
    m_keepsDoubts = false;
    ask({});
    m_advice.clear();
    m_close[0].clear();
    m_close[1].clear();
    m_measuredWith.clear();
    m_gap = {};
    forgetCheck();
    workOutTiming();
    workOut();
    save();
    saveImpulses();
}

void Measurer::forgetCheck() {
    for (const int side : {0, 1}) {
        m_checked[side].clear();
        m_checkedLate[side] = {};
    }
}

Response Measurer::calibrated(Response response) const {
    const MicCalibration microphone = calibration();
    for (ResponsePoint &point : response)
        point.db -= microphone.at(point.freq);
    return response;
}

// Only when the positions change: this takes a moment.
void Measurer::workOutTiming() {
    QVector<QVector<float>> impulses[2], all;
    QVector<Response> responses;
    for (const Position &position : std::as_const(m_positions)) {
        responses << position.left << position.right;
        for (const int side : {0, 1}) {
            const QVector<float> &impulse = side ? position.rightImpulse : position.leftImpulse;
            if (!impulse.isEmpty())
                impulses[side] << impulse;
        }
    }
    all = impulses[0] + impulses[1];
    m_lined[0] = m_lined[1] = {};
    if (impulses[0].isEmpty() || impulses[1].isEmpty())
        return;
    // One filter for both. They share the bass, often through one subwoofer,
    // and held back differently it would cancel itself.
    const Correction bass = correctRoom(averageResponses(responses), CorrectionSettings{}, kRate);
    const Lateness together = lateness(all, kRate);
    const double lowestHz = bass.ok ? bass.lowestHz : 60.0;
    Timing timing;
    timing.left = timing.right = undoLateness(together, lowestHz);
    const double latencyMs = phaseLatencyMs(timing);
    const QVector<float> filter = phaseFilter(timing.left, kRate, latencyMs);
    const int latency = qRound(latencyMs * kRate / 1000.0);
    QVector<QVector<float>> allAfter;
    for (const int side : {0, 1}) {
        Lined &lined = m_lined[side];
        lined.before = lateness(impulses[side], kRate);
        lined.later = timing.left;
        lined.lowestHz = lowestHz;
        QVector<QVector<float>> after;
        for (const QVector<float> &impulse : std::as_const(impulses[side]))
            after << convolved(impulse, filter).mid(latency - kKeptEarly * kRate / 48000, kKeptLength);
        lined.after = lateness(after, kRate);
        allAfter += after;
    }
    // Together, so that an echo at one position cannot speak for the rest.
    const Lateness lined = lateness(allAfter, kRate);
    const double from = spread(together), to = spread(lined);
    const LateBass latest = latestBass(together);
    const double latestAfter = latest.ms > 0.0 ? lined.ms[qRound(24.0 * std::log2(latest.freq / 20.0))] : 0.0;
    for (Lined &lined : m_lined) {
        lined.from = from;
        lined.to = to;
        lined.latest = latest;
        lined.latestAfter = latestAfter;
        lined.worth = m_positions.size() >= kPositionsForPhase && to < kWorthLining * from;
    }
}

// What a drum is made of, lowest first: how late each part is by itself, how
// long the filter holds it back, and when it arrives with it.
QVariantList Measurer::drumHit(bool right) const {
    const Lined &lined = m_lined[right];
    QVariantList parts;
    if (lined.before.ms.isEmpty())
        return parts;
    const double latencyMs = m_timing.phase() ? phaseLatencyMs(m_timing) : 0.0;
    const int notes[] = {45, 60, 120, 3000};
    for (int part = 0; part < 4; ++part) {
        const int i = qRound(24.0 * std::log2(notes[part] / 20.0));
        // Nothing to say about a note that is not played, or that the
        // positions do not agree on.
        if (part < 3 && (notes[part] < lined.lowestHz || lined.before.steady[i] < 0.65))
            continue;
        QVariantMap one{{"part", part}, {"freq", notes[part]}, {"late", lined.before.ms[i]}};
        if (m_timing.phase()) {
            // What the filter does, not what it was asked for: it is too short
            // to follow every turn of the curve.
            one.insert("held", latencyMs + lined.after.ms[i] - lined.before.ms[i]);
            one.insert("after", latencyMs + lined.after.ms[i]);
        }
        parts.append(one);
    }
    return parts;
}

QVariantMap Measurer::explain(bool right, const Correction &correction, const CorrectionSettings &settings) const {
    Heard heard;
    for (const Position &position : m_positions)
        heard.positions << calibrated(right ? position.right : position.left);
    heard.average = averageResponses(heard.positions);
    // Shown even when it is not corrected, and each side its own.
    if (!m_close[right].isEmpty())
        heard.speaker = calibrated(m_close[right]);
    heard.speakerCorrected = !settings.speaker.isEmpty();
    heard.impulse = right ? m_positions.first().rightImpulse : m_positions.first().leftImpulse;
    heard.correction = correction;
    heard.target = settings.target;
    heard.strength = settings.strength;

    QVariantMap map{{"hints", explainRoom(heard, kRate)}, {"filters", explainBands(heard, settings)}};
    QVariantList parts;
    for (const Band &band : correction.bands) {
        QVariantList part;
        for (const double freq : responseGrid())
            part.append(bandMagnitudeDb(band, kRate, freq));
        parts.append(QVariant(part));
    }
    map.insert("parts", parts);
    if (!heard.speaker.isEmpty()) {
        double middle = 0.0;
        int count = 0;
        for (const ResponsePoint &point : heard.speaker) {
            if (point.freq >= 500.0 && point.freq <= 5000.0) {
                middle += point.db;
                ++count;
            }
        }
        QVariantList now, then;
        for (const ResponsePoint &point : heard.speaker) {
            now.append(point.db - middle / count);
            then.append(point.db - middle / count + responseDb(correction.bands, 0.0, false, kRate, point.freq));
        }
        map.insert("speaker", now);
        map.insert("speakerAfter", then);
        map.insert("speakerCorrected", heard.speakerCorrected);
    }
    QVariantList reflections;
    if (!heard.impulse.isEmpty()) {
        const MicCalibration microphone = calibration();
        const FineSpectrum fine = fineSpectrum(heard.impulse, kKeptBefore, kRate);
        QVariantList low, high, lowAfter, highAfter;
        for (int i = 0; i < fine.low.size(); ++i) {
            const double freq = 20.0 * std::pow(2.0, i / 96.0);
            const double down = correction.levelDb + microphone.at(freq);
            const double change = responseDb(correction.bands, 0.0, false, kRate, freq);
            low.append(fine.low[i] - down);
            high.append(fine.high[i] - down);
            lowAfter.append(fine.low[i] - down + change);
            highAfter.append(fine.high[i] - down + change);
        }
        map.insert("fft", QVariantMap{{"low", low}, {"high", high}, {"lowAfter", lowAfter}, {"highAfter", highAfter}});
        QVariantList slices;
        for (const QVector<double> &slice : decaySlices(heard.impulse, kKeptBefore, kRate)) {
            QVariantList points;
            for (int i = 0; i < slice.size(); ++i)
                points.append(slice[i] - correction.levelDb - microphone.at(20.0 * std::pow(2.0, i / 24.0)));
            slices.append(QVariant(points));
        }
        map.insert("decay", slices);
        QVariantList noise;
        for (const ResponsePoint &point : heard.positions.first())
            noise.append(point.db - point.clearDb - correction.levelDb);
        map.insert("noise", noise);
        for (const Echo &echo : echoes(heard.impulse, kRate))
            reflections.append(QVariantMap{{"ms", echo.ms}, {"db", echo.db}, {"metres", echo.ms * 0.343}});
    }
    map.insert("echoes", reflections);
    map.insert("slippedMs", slippedMs(heard.impulse, kRate));
    const Lined &lined = m_lined[right];
    map.insert("late", numbers(lined.before.ms));
    map.insert("steady", numbers(lined.before.steady));
    if (m_timing.phase())
        map.insert("lateAfter", numbers(lined.after.ms));
    map.insert("hit", drumHit(right));
    if (!m_checked[right].isEmpty()) {
        QVariantList before, after;
        const Response seat = calibrated(right ? m_positions.first().right : m_positions.first().left);
        const Response now = calibrated(m_checked[right]);
        for (int i = 0; i < seat.size(); ++i) {
            before.append(seat[i].db - correction.levelDb);
            after.append(now[i].db - correction.levelDb);
        }
        map.insert("checkBefore", before);
        map.insert("checkAfter", after);
        map.insert("checkLate", numbers(m_checkedLate[right].ms));
    }
    return map;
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
        workOutPlace();
        emit resultChanged();
        return;
    }

    double before = 0.0, after = 0.0;
    int count = 0;
    // Both or neither, or the speakers would no longer match.
    const bool full = m_fullRange && leftClose() && rightClose();
    CorrectionSettings used[2] = {m_settings, m_settings};
    if (full) {
        used[0].speaker = calibrated(m_close[0]);
        used[1].speaker = calibrated(m_close[1]);
        if (!m_separate)
            used[0].speaker = averageResponses({used[0].speaker, used[1].speaker});
    }
    const auto correct = [&](const QVector<Response> &sweeps, Correction *correction, const CorrectionSettings &settings) {
        const Response room = calibrated(averageResponses(sweeps));
        *correction = correctRoom(room, settings, kRate);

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
        curves.insert("left", correct(left, &m_correction, used[0]));
        curves.insert("right", correct(right, &m_right, used[1]));
    } else {
        curves.insert("both", correct(left + right, &m_correction, used[0]));
    }

    // Timing. Without it, or on a system that cannot, only words remain.
    m_timing = {};
    const bool align = m_canTime && m_timingMode != "off" && m_gap.ok;
    if (align) {
        m_timing.leftDelayMs = std::max(0.0, m_gap.rightLaterMs);
        m_timing.rightDelayMs = std::max(0.0, -m_gap.rightLaterMs);
    }
    if (m_canTime && m_timingMode == "full" && m_lined[0].worth && m_lined[1].worth) {
        m_timing.left = m_lined[0].later;
        m_timing.right = m_lined[1].later;
    }
    // The louder speaker comes down to the other. Measured with the same sweep.
    double louder = 0.0;
    if (m_separate && m_correction.ok && m_right.ok && m_timingMode != "off") {
        louder = std::clamp(m_right.levelDb - m_correction.levelDb, -kMostTrimDb, kMostTrimDb);
        louder = std::abs(louder) < 0.3 ? 0.0 : std::round(louder * 10.0) / 10.0;
        m_timing.leftTrimDb = std::min(0.0, louder);
        m_timing.rightTrimDb = -std::max(0.0, louder);
    }
    for (const QString &side : {QStringLiteral("left"), QStringLiteral("right")}) {
        const bool right = side == "right";
        const Correction &correction = right && m_separate ? m_right : m_correction;
        if (!correction.ok)
            continue;
        // Shared, the curve is one and the explanation still has two sides.
        QVariantMap curve = curves.value(m_separate ? side : "both").toMap();
        curve.insert(explain(right, correction, used[right && m_separate]));
        curves.insert(m_separate ? side : side + "Shared", curve);
    }
    QStringList said;
    if (m_gap.ok) {
        const double gap = std::abs(m_gap.rightLaterMs);
        said << (gap < 0.02 ? tr("Both speakers arrive together.")
                            : (m_gap.rightLaterMs > 0 ? tr("The right speaker arrives %1 ms later (%2 cm further).")
                                                      : tr("The left speaker arrives %1 ms later (%2 cm further)."))
                                  .arg(gap, 0, 'f', 2).arg(gap * 34.3, 0, 'f', 1));
        if (m_gap.inverted)
            said << tr("The speakers look wired opposite ways round. Check + and − on one of them, then start over.");
    } else {
        said << tr("Left and right were not timed. Start over to measure that at the seat.");
    }
    if (std::abs(louder) > 0.0)
        said << (louder > 0 ? tr("The right speaker is %1 dB louder.") : tr("The left speaker is %1 dB louder."))
                    .arg(std::abs(louder), 0, 'f', 1);
    int withImpulses = 0;
    for (const Position &position : std::as_const(m_positions))
        withImpulses += !position.leftImpulse.isEmpty();
    if (!m_canTime)
        said << tr("Correcting time needs PipeWire 1.6 or later.");
    else if (withImpulses < kPositionsForPhase)
        said << tr("Lining up lows and highs needs at least three positions.");
    else if (!m_lined[0].worth || !m_lined[1].worth)
        said << (m_lined[0].latest.ms > 5.0
                     ? tr("The bass near %1 Hz comes %2 ms late, but a filter would not make it much better.")
                           .arg(qRound(m_lined[0].latest.freq)).arg(qRound(m_lined[0].latest.ms))
                     : tr("Lows and highs are already lined up well."));
    else
        said << tr("Lining up lows and highs makes the timing %1 % tighter, for %2 ms of delay.")
                    .arg(qRound(100.0 * (1.0 - (m_lined[0].to + m_lined[1].to) / (m_lined[0].from + m_lined[1].from))))
                    .arg(phaseLatencyMs({0, 0, 0, 0, m_lined[0].later, m_lined[1].later}));
    // Named, since it is the part that can be heard.
    if (withImpulses >= kPositionsForPhase && m_lined[0].worth && m_lined[1].worth && m_lined[0].latest.ms > 5.0)
        said << tr("The bass near %1 Hz comes %2 ms late now, and about %3 ms with it.")
                    .arg(qRound(m_lined[0].latest.freq)).arg(qRound(m_lined[0].latest.ms))
                    .arg(std::max(0, qRound(m_lined[0].latestAfter)));
    const bool ok = m_correction.ok && (!m_separate || m_right.ok);
    m_result = {{"ok", ok},
                {"error", m_correction.ok ? m_right.error : m_correction.error},
                {"bands", int(std::max(m_correction.bands.size(), m_right.bands.size()))},
                // One preamp for both, or the balance would shift.
                {"preamp", std::min(m_correction.preamp, m_right.preamp) - (m_timing.phase() ? kPhaseHeadroomDb : 0.0)},
                {"timing", said.join(' ')},
                {"lined", m_timing.phase()},
                {"full", full},
                {"checked", !m_checked[0].isEmpty()},
                {"before", std::sqrt(before / std::max(count, 1))},
                {"after", std::sqrt(after / std::max(count, 1))},
                {"curves", curves}};
    workOutPlace();
    emit resultChanged();
}

void Measurer::workOutPlace() {
    m_seat.clear();
    if (!m_positions.isEmpty()) {
        QVector<Response> left, right;
        for (const Position &position : std::as_const(m_positions)) {
            left << position.left;
            right << position.right;
        }
        const auto level = [this](const QVector<Response> &sweeps) {
            const Response room = calibrated(averageResponses(sweeps));
            QVariantList values;
            double level = 0.0;
            if (roomLevel(room, m_settings.target, &level)) {
                for (const ResponsePoint &point : room)
                    values.append(point.db - level);
            }
            return values;
        };
        QVariantList wanted;
        for (const double freq : responseGrid())
            wanted.append(targetDb(m_settings.target, freq));
        m_seat = {{"left", level(left)}, {"right", level(right)}, {"both", level(left + right)}, {"wanted", wanted}};
    }
    m_place = explainPlace(m_room, m_result.value("curves").toMap(), m_gap.ok, m_gap.rightLaterMs);
    emit roomChanged();
}

void Measurer::setRoom(const QString &json) {
    m_room = roomFromJson(QJsonDocument::fromJson(json.toUtf8()).object());
    if (m_room.use)
        m_roomBefore.reset();
    workOutPlace();
    m_saveSoon.start();
}

void Measurer::openRoom(const QUrl &url) {
    QFile file(url.toLocalFile());
    QString error;
    Room room;
    if (!file.open(QIODevice::ReadOnly))
        error = tr("The room file cannot be read: %1").arg(file.errorString());
    else
        room = roomFromFile(file.read(1 << 20), &error);
    if (!error.isEmpty()) {
        emit roomFileFailed(error);
        return;
    }
    // Two files in a row: the user's own room is still the one from before the first.
    if (!m_roomBefore)
        m_roomBefore = m_room;
    m_room = room;
    workOutPlace();
    m_saveSoon.start();
}

void Measurer::undoRoom() {
    if (!m_roomBefore)
        return;
    m_room = *m_roomBefore;
    m_roomBefore.reset();
    workOutPlace();
    m_saveSoon.start();
}

void Measurer::saveRoom(const QUrl &url) {
    QSaveFile file(url.toLocalFile());
    if (!file.open(QIODevice::WriteOnly) || file.write(roomToFile(m_room)) < 0 || !file.commit())
        emit roomFileFailed(tr("The room could not be saved: %1").arg(file.errorString()));
}

void Measurer::apply() {
    // A slider may have moved a moment ago.
    if (m_workOut.isActive())
        workOut();
    if (busy() || !m_result.value("ok").toBool())
        return;
    QString name = m_settings.target.shape == Target::Shape::Harman ? tr("Room Harman")
                   : m_settings.target.shape == Target::Shape::Warm ? tr("Room Warm")
                                                                    : tr("Room Flat");
    if (m_separate)
        name = tr("%1 L/R", "each speaker corrected by itself").arg(name);
    emit ready(name, m_correction.bands, m_right.bands, m_result.value("preamp").toDouble(), m_timing);
}

void Measurer::load() {
    QFile file(m_file);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
    m_output = object.value("output").toString();
    m_microphone = object.value("microphone").toString();
    m_levelDb = std::clamp(object.value("level").toDouble(m_levelDb), kQuietestDb, kLoudestDb);
    const QString target = object.value("target").toString();
    m_settings.target.shape = target == "harman" ? Target::Shape::Harman
                              : target == "warm" ? Target::Shape::Warm
                                                 : Target::Shape::Flat;
    m_harmanBass = std::clamp(object.value("bass").toDouble(6.6), 0.0, 10.0);
    m_warmBass = std::clamp(object.value("warmBass").toDouble(3.5), 0.0, 10.0);
    m_settings.target.bassDb = target == "warm" ? m_warmBass : m_harmanBass;
    m_settings.softenDb = std::clamp(object.value("soften").toDouble(0.0), 0.0, 6.0);
    m_settings.strength = std::clamp(object.value("strength").toDouble(1.0), 0.0, 1.0);
    m_fullRange = object.value("fullRange").toBool(true);
    const QString timing = object.value("timing").toString();
    m_timingMode = timing == "off" || timing == "align" ? timing : QStringLiteral("full");
    m_close[0] = fromJson(object.value("closeLeft").toObject());
    m_close[1] = fromJson(object.value("closeRight").toObject());
    const QJsonObject gap = object.value("gap").toObject();
    m_gap.ok = gap.value("ok").toBool();
    m_gap.rightLaterMs = std::clamp(gap.value("rightLater").toDouble(), -12.0, 12.0);
    m_gap.driftPpm = gap.value("drift").toDouble();
    m_gap.inverted = gap.value("inverted").toBool();
    m_settings.trebleDb = std::clamp(object.value("treble").toDouble(0.0), 0.0, m_settings.maxBoostDb);
    m_separate = object.value("separate").toBool(true);
    // Kept as text, so a calibration file that is moved still applies.
    const auto remember = [this](const QString &microphone, const QString &path, const QString &text) {
        const MicCalibration calibration = parseMicCalibration(text);
        if (calibration.ok)
            m_calibrations.insert(microphone, {path, calibration});
    };
    // Before 0.7 there was one, whatever the microphone.
    remember(m_microphone, object.value("calibration").toString(), object.value("calibrationText").toString());
    const QJsonObject files = object.value("calibrations").toObject();
    for (auto file = files.begin(); file != files.end(); ++file)
        remember(file.key(), file->toObject().value("path").toString(), file->toObject().value("text").toString());
    m_measuredWith = object.value("measuredWith").toString();
    m_showFft = object.value("showFft").toBool(false);
    m_room = roomFromJson(object.value("room").toObject());
    for (const QJsonValue &value : object.value("positions").toArray()) {
        const Position position{fromJson(value.toObject().value("left").toObject()),
                                fromJson(value.toObject().value("right").toObject()), {}, {}};
        if (!position.left.isEmpty() && !position.right.isEmpty() && m_positions.size() < kMostPositions)
            m_positions.append(position);
    }
    if (m_measuredWith.isEmpty() && (!m_positions.isEmpty() || leftClose() || rightClose()))
        m_measuredWith = m_microphone;
    QFile sounds(impulseFile());
    if (!sounds.open(QIODevice::ReadOnly))
        return;
    const QJsonArray impulses = QJsonDocument::fromJson(sounds.readAll()).array();
    for (int i = 0; impulses.size() == m_positions.size() && i < m_positions.size(); ++i) {
        const QVector<float> left = unpacked(impulses[i].toObject().value("left"));
        const QVector<float> right = unpacked(impulses[i].toObject().value("right"));
        if (!left.isEmpty() && !right.isEmpty()) {
            m_positions[i].leftImpulse = left;
            m_positions[i].rightImpulse = right;
        }
    }
}

// Apart from the settings, which are saved at every touch of a slider.
void Measurer::saveImpulses() const {
    QJsonArray impulses;
    for (const Position &position : m_positions)
        impulses.append(QJsonObject{{"left", packed(position.leftImpulse)}, {"right", packed(position.rightImpulse)}});
    QSaveFile file(impulseFile());
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(impulses).toJson(QJsonDocument::Compact));
    file.commit();
}

QString Measurer::saveReport(const QString &folder) {
    const QString place = folder.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) : folder;
    const QString path = place + "/Recurve report " + QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm") + ".json";
    QJsonArray impulses;
    for (const Position &position : std::as_const(m_positions))
        impulses.append(QJsonObject{{"left", packed(position.leftImpulse)}, {"right", packed(position.rightImpulse)}});
    QJsonObject report{{"recurve", QCoreApplication::applicationVersion()},
                       {"rate", kRate},
                       {"measurement", toJson()},
                       {"impulses", impulses},
                       {"timing", timingToJson(m_timing)},
                       {"result", QJsonObject::fromVariantMap(m_result)}};
    QSaveFile file(path);
    if (!QDir().mkpath(place) || !file.open(QIODevice::WriteOnly)
        || file.write(QJsonDocument(report).toJson(QJsonDocument::Compact)) < 0 || !file.commit())
        return tr("Could not write %1").arg(QDir::toNativeSeparators(path));
    return tr("Saved %1").arg(QDir::toNativeSeparators(path));
}

QJsonObject Measurer::toJson() const {
    QJsonArray positions;
    for (const Position &position : m_positions)
        positions.append(QJsonObject{{"left", ::toJson(position.left)}, {"right", ::toJson(position.right)}});
    QJsonObject calibrations;
    for (auto file = m_calibrations.begin(); file != m_calibrations.end(); ++file) {
        QString text;
        for (const MicCalibration::Point &point : file->calibration.points)
            text += QString("%1 %2\n").arg(point.freq).arg(point.db);
        calibrations.insert(file.key(), QJsonObject{{"path", file->path}, {"text", text}});
    }
    return {{"output", m_output},
                             {"microphone", m_microphone},
                             {"level", m_levelDb},
                             {"target", target()},
                             {"bass", m_harmanBass},
                             {"warmBass", m_warmBass},
                             {"soften", m_settings.softenDb},
                             {"strength", m_settings.strength},
                             {"fullRange", m_fullRange},
                             {"timing", m_timingMode},
                             {"closeLeft", ::toJson(m_close[0])},
                             {"closeRight", ::toJson(m_close[1])},
                             {"gap", QJsonObject{{"ok", m_gap.ok}, {"rightLater", m_gap.rightLaterMs},
                                                 {"drift", m_gap.driftPpm}, {"inverted", m_gap.inverted}}},
                             {"treble", m_settings.trebleDb},
                             {"separate", m_separate},
                             {"calibrations", calibrations},
                             {"measuredWith", m_measuredWith},
                             {"showFft", m_showFft},
                             {"room", roomToJson(m_room)},
                             {"positions", positions}};
}

void Measurer::save() const {
    if (!QDir().mkpath(QFileInfo(m_file).absolutePath()))
        return;
    QSaveFile file(m_file);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(toJson()).toJson(QJsonDocument::Compact));
    file.commit();
}
