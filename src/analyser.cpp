#include "analyser.h"

#include <QSettings>

#include <algorithm>
#include <cmath>
#include <complex>

#include "sweep.h"

namespace {

constexpr double kSilence = -120.0;
constexpr double kShownDb = 48.0;     // from the bottom of a bar to its top
constexpr double kHeadroomDb = 8.0;   // above the loudest bar
constexpr double kLowestTopDb = -42.0; // or silence would be blown up to fill it
constexpr double kFallDb = 40.0;      // a second
constexpr double kPeakFallDb = 18.0;
constexpr double kHoldSeconds = 0.8;
constexpr double kShortFromHz = 350.0;

double middle(int bar) { return 1000.0 * std::pow(10.0, (bar - 17) / 10.0); }

// The power in every bin, the mean of both channels. All bins together make the
// mean square of the sound.
std::vector<double> powers(const std::vector<float> &left, const std::vector<float> &right, int size) {
    std::vector<std::complex<double>> x(static_cast<size_t>(size));
    double weight = 0.0;
    for (int i = 0; i < size; ++i) {
        const double window = 0.5 - 0.5 * std::cos(2.0 * M_PI * i / size);
        weight += window * window;
        // Two real channels fit in one complex transform.
        x[size_t(i)] = {window * left[left.size() - size_t(size) + size_t(i)],
                        window * right[right.size() - size_t(size) + size_t(i)]};
    }
    transform(x, false);
    std::vector<double> power(static_cast<size_t>(size / 2));
    for (int k = 1; k < size / 2; ++k)
        power[size_t(k)] = (std::norm(x[size_t(k)]) + std::norm(x[size_t(size - k)])) / (2.0 * size * weight);
    return power;
}

} // namespace

Analyser::Analyser(QObject *parent, const QString &file, MakeTap make)
    : QObject(parent), m_file(file), m_make(make), m_db(kBars, kSilence), m_peakDb(kBars, kSilence), m_held(kBars, 0.0),
      m_levels(kBars, 0.0), m_peaks(kBars, 0.0) {
    m_timer.setInterval(33);
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, &Analyser::listen);
    if (!m_file.isEmpty()) {
        const QSettings kept(m_file, QSettings::IniFormat);
        // Before 0.14 there were only two.
        const QString view = kept.value("view", kept.value("live").toBool() ? "live" : "curve").toString();
        if (view == "seat" || view == "live")
            m_view = view;
    }
}

Analyser::~Analyser() = default;

QList<qreal> Analyser::notes() {
    QList<qreal> list;
    for (int bar = 0; bar < kBars; ++bar)
        list.append(middle(bar));
    return list;
}

void Analyser::setView(const QString &view) {
    if (view == m_view)
        return;
    m_view = view;
    if (!m_file.isEmpty())
        QSettings(m_file, QSettings::IniFormat).setValue("view", view);
    emit viewChanged();
}

void Analyser::setRunning(bool running) {
    if (running == m_timer.isActive())
        return;
    if (running) {
        m_top = kLowestTopDb;
        m_sinceOpened.invalidate();
        m_clock.start();
        m_timer.start();
    } else {
        m_timer.stop();
        m_tap.reset();
        std::fill(m_db.begin(), m_db.end(), kSilence);
        std::fill(m_peakDb.begin(), m_peakDb.end(), kSilence);
        m_levels.fill(0.0);
        m_peaks.fill(0.0);
        if (m_playing) {
            m_playing = false;
            emit playingChanged();
        }
        emit moved();
    }
    emit runningChanged();
}

std::vector<double> Analyser::measure(const std::vector<float> &left, const std::vector<float> &right, int rate) {
    const std::vector<double> fine = powers(left, right, kLong), quick = powers(left, right, kShort);
    std::vector<double> bars(kBars, kSilence);
    for (int bar = 0; bar < kBars; ++bar) {
        const double hz = middle(bar);
        const std::vector<double> &power = hz < kShortFromHz ? fine : quick;
        const double bin = double(rate) / (2.0 * double(power.size()));
        const double low = hz * std::pow(10.0, -0.05) / bin, high = hz * std::pow(10.0, 0.05) / bin;
        double sum = 0.0;
        // A bin counts for the part of it that lies inside the bar.
        for (int k = std::max(1, int(low)); k <= int(high) + 1 && k < int(power.size()); ++k)
            sum += power[size_t(k)] * std::max(0.0, std::min(high, k + 0.5) - std::max(low, k - 0.5));
        // Twice, as a full-scale sine's mean square is a half.
        bars[size_t(bar)] = std::max(kSilence, 10.0 * std::log10(2.0 * sum + 1e-12));
    }
    return bars;
}

void Analyser::listen() {
    const double seconds = std::min(0.25, m_clock.restart() / 1000.0);
    if (!m_tap || m_tap->failed.load()) {
        // The output can come and go. Not at every step.
        if (!m_sinceOpened.isValid() || m_sinceOpened.elapsed() > 1500) {
            m_tap.reset();
            m_tap = m_make();
            m_seen = 0;
            m_tap->open();
            m_sinceOpened.start();
        }
    }
    const quint64 heard = m_tap->heard.load(std::memory_order_acquire);
    if (heard != m_seen) {
        m_seen = heard;
        m_sinceSound.start();
    }
    // Nothing arrives at all while nothing plays.
    std::vector<double> now(kBars, kSilence);
    if (heard > 0 && m_sinceSound.isValid() && m_sinceSound.elapsed() < 150) {
        std::vector<float> left(kLong), right(kLong);
        for (int i = 0; i < kLong; ++i) {
            const quint64 back = quint64(kLong - i);
            if (back > heard)
                continue;
            const size_t at = size_t((heard - back) % Tap::kKept);
            left[size_t(i)] = m_tap->lefts[at].load(std::memory_order_relaxed);
            right[size_t(i)] = m_tap->rights[at].load(std::memory_order_relaxed);
        }
        now = measure(left, right, m_tap->rate.load());
    }
    step(now, seconds);
}

void Analyser::step(const std::vector<double> &now, double seconds) {
    const double loudest = *std::max_element(now.begin(), now.end());
    // The scale follows the music slowly, so quiet listening fills it as well
    // and a sudden hit still jumps.
    const double wanted = std::max(kLowestTopDb, loudest + kHeadroomDb);
    const bool playing = loudest > -90.0;
    if (playing && !m_playing)
        m_top = wanted;
    m_top += std::clamp(wanted - m_top, -3.0 * seconds, 24.0 * seconds);
    for (size_t i = 0; i < size_t(kBars); ++i) {
        m_db[i] = std::max(now[i], m_db[i] - kFallDb * seconds);
        if (m_db[i] >= m_peakDb[i]) {
            m_peakDb[i] = m_db[i];
            m_held[i] = 0.0;
        } else if ((m_held[i] += seconds) > kHoldSeconds) {
            m_peakDb[i] = std::max(m_db[i], m_peakDb[i] - kPeakFallDb * seconds);
        }
        const auto shown = [this](double db) { return std::clamp((db - m_top) / kShownDb + 1.0, 0.0, 1.0); };
        m_levels[qsizetype(i)] = shown(m_db[i]);
        m_peaks[qsizetype(i)] = shown(m_peakDb[i]);
    }
    if (playing != m_playing) {
        m_playing = playing;
        emit playingChanged();
    }
    emit moved();
}
