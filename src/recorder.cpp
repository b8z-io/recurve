#include "recorder.h"

#include "recorder_run.h"

namespace {

constexpr int kCheckInterval = 40;
constexpr int kConnectTimeout = 4000;
// How long past its own length a run may take before it counts as stuck.
constexpr int kStallTimeout = 4000;

} // namespace

SweepRecorder::SweepRecorder(QObject *parent) : QObject(parent) {
    m_check.setInterval(kCheckInterval);
    connect(&m_check, &QTimer::timeout, this, &SweepRecorder::check);
}

SweepRecorder::~SweepRecorder() = default;

bool SweepRecorder::start(const Request &request) {
    if (m_run)
        return false;
    if (request.sink.isEmpty() || request.source.isEmpty() || request.sound.isEmpty()) {
        emit failed(tr("Choose an output and a microphone first."));
        return false;
    }

    m_run = makeRun();
    Run *run = m_run.get();
    run->request = request;
    run->lead = int(kLeadSeconds * request.rate);
    run->recording.fill(0.0f, run->lead + request.sound.size() + int(kTailSeconds * request.rate));
    run->recorded = run->recording.data();
    run->recordingSize = run->recording.size();
    run->sound = run->request.sound.constData();
    run->soundSize = run->request.sound.size();
    const QString error = run->open();
    if (!error.isEmpty()) {
        fail(error);
        return false;
    }
    run->clock.start();
    m_check.start();
    return true;
}

void SweepRecorder::cancel() {
    m_check.stop();
    m_run.reset();
}

void SweepRecorder::fail(const QString &message) {
    cancel();
    emit failed(message);
}

void SweepRecorder::check() {
    Run *run = m_run.get();
    if (!run)
        return;
    if (run->clipped.load()) {
        fail(tr("Stopped: the microphone is overloading. Turn the volume down."));
        return;
    }
    if (run->streamFailed.load()) {
        const QString problem = run->problem();
        fail(problem.isEmpty() ? tr("Stopped: the output or the microphone is not available.") : problem);
        return;
    }

    const int captured = run->capturedCount.load(std::memory_order_acquire);
    const qint64 elapsed = run->clock.elapsed();
    if (captured == 0 && elapsed > kConnectTimeout) {
        fail(tr("The output or the microphone did not start. Is it connected?"));
        return;
    }
    if (elapsed > kConnectTimeout + kStallTimeout + qint64(run->recordingSize) * 1000 / run->request.rate) {
        fail(tr("The measurement stalled."));
        return;
    }

    const float peak = run->peak.exchange(0.0f);
    emit progressed(double(captured) / run->recordingSize, 20.0 * std::log10(std::max(peak, 1e-10f)));
    // A slot may have cancelled the run.
    if (m_run.get() != run || captured < run->recordingSize)
        return;

    if (run->playedCount.load(std::memory_order_acquire) < run->soundSize) {
        fail(tr("The output did not start in time."));
        return;
    }
    const QVector<float> recording = run->recording;
    const int lead = run->lead;
    cancel();
    emit finished(recording, lead);
}
