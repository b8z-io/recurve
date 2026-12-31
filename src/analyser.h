// The sound as it plays, in third-octave bars like those on an old graphic
// equaliser. It only listens; nothing here touches what is heard.
#pragma once

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>

#include <array>
#include <atomic>
#include <memory>
#include <vector>

class Analyser : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ running WRITE setRunning NOTIFY runningChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    // Which graph the window shows: "curve", "seat" or "live". Remembered.
    Q_PROPERTY(QString view READ view WRITE setView NOTIFY viewChanged)
    // From 0 to 1, lowest note first.
    Q_PROPERTY(QList<qreal> levels READ levels NOTIFY moved)
    Q_PROPERTY(QList<qreal> peaks READ peaks NOTIFY moved)
    // The middle of each bar, in Hz.
    Q_PROPERTY(QList<qreal> notes READ notes CONSTANT)

public:
    static constexpr int kBars = 31; // 20 Hz to 20 kHz
    static constexpr int kLong = 8192;  // tells low notes apart
    static constexpr int kShort = 2048; // follows quick high ones

    // Where the sound comes from. The audio thread only calls hear().
    struct Tap {
        static constexpr int kKept = 4 * kLong;
        std::atomic<int> rate{48000};
        std::atomic<bool> failed{false}; // gone; worth opening another
        std::atomic<quint64> heard{0};

        virtual ~Tap() = default;
        virtual void open() = 0;

        void hear(float left, float right) {
            const quint64 at = heard.load(std::memory_order_relaxed);
            lefts[at % kKept].store(left, std::memory_order_relaxed);
            rights[at % kKept].store(right, std::memory_order_relaxed);
            heard.store(at + 1, std::memory_order_release);
        }

        std::array<std::atomic<float>, kKept> lefts{}, rights{};
    };
    using MakeTap = std::unique_ptr<Tap> (*)();
    static std::unique_ptr<Tap> makeTap(); // the platform's

    // `file` is where to remember; without one nothing is.
    explicit Analyser(QObject *parent = nullptr, const QString &file = {}, MakeTap make = makeTap);
    ~Analyser() override;

    bool running() const { return m_timer.isActive(); }
    void setRunning(bool running);
    QString view() const { return m_view; }
    void setView(const QString &view);
    bool playing() const { return m_playing; }
    QList<qreal> levels() const { return m_levels; }
    QList<qreal> peaks() const { return m_peaks; }
    static QList<qreal> notes();

    // Each bar in dB, where 0 is a full-scale sine in both channels. Takes the
    // last kLong samples of each.
    static std::vector<double> measure(const std::vector<float> &left, const std::vector<float> &right, int rate);

signals:
    void runningChanged();
    void viewChanged();
    void playingChanged();
    void moved();

private:
    void listen();
    void step(const std::vector<double> &now, double seconds);

    QString m_file;
    MakeTap m_make;
    std::unique_ptr<Tap> m_tap;
    QTimer m_timer;
    QElapsedTimer m_clock, m_sinceSound, m_sinceOpened;
    quint64 m_seen = 0;
    QString m_view = QStringLiteral("curve");
    bool m_playing = false;
    double m_top = 0.0;
    std::vector<double> m_db, m_peakDb, m_held;
    QList<qreal> m_levels, m_peaks;
};
