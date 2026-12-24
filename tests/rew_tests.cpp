// The REW connection: what its API answers, and the life of a session. The
// last test drives a real REW and runs only when RECURVE_REW_LIVE names one.
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

#include <complex>

#include "dsp.h"
#include "rewapi.h"
#include "rewsession.h"

namespace {

QJsonObject filter(const QString &type, double freq, double gain, double q = 0.0, bool enabled = true) {
    QJsonObject object{{"type", type}, {"enabled", enabled}, {"isAuto", false},
                       {"frequency", freq}, {"gaindB", gain}};
    if (q > 0.0)
        object.insert("q", q);
    return object;
}

// Just enough HTTP to stand in for REW.
class FakeRew : public QTcpServer {
public:
    int notReadyFor = 0; // how many requests get the start-up 404
    QHash<QString, QByteArray> pages;
    QStringList seen;

    FakeRew() {
        pages["/version"] = R"({"message":"5.40 Beta 157 API 0.9.9"})";
        pages["/measurements"] = "{}";
        connect(this, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *socket = nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                const QString path = QString::fromLatin1(socket->readAll().split(' ').value(1));
                seen.append(path);
                const bool found = notReadyFor-- <= 0 && pages.contains(path);
                const QByteArray body = found ? pages[path] : "<html><body><h2>404 Not found</h2></body></html>";
                socket->write((found ? "HTTP/1.1 200 OK" : "HTTP/1.1 404 Not Found")
                              + QByteArray("\r\nConnection: close\r\nContent-Length: ")
                              + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        });
    }
};

quint16 freePort() {
    QTcpServer server;
    server.listen(QHostAddress::LocalHost);
    return server.serverPort();
}

} // namespace

class RewTests : public QObject {
    Q_OBJECT

private slots:
    void cleanup() { qunsetenv("RECURVE_REW"); }

    void readsEachFilterType();
    void plainShelvesInTextUseSlopeOne();
    void reportsWhatItCannotRun();
    void explainsAMeasurementWithoutFilters();
    void keepsTheStrongestSixteenInOrder();
    void preampCoversTheHighestPoint();
    void floatsMatchRewsOwnExample();
    void measurementsSortByNumber();

    void waitsOutTheStartUp404();
    void ignoresAnotherServerOnThePort();
    void importsFromAMeasurement();
    void reportsAMissingRew();
    void noticesALauncherThatQuits();
    void neverStopsARewItDidNotStart();
    void killsAHeadlessRewAndItsChildren();

    void matchesARealRew();
};

void RewTests::readsEachFilterType() {
    const RewResult result = bandsFromRewFilters({
        filter("PK", 66.5, -8.3, 9.1), filter("LS", 60, 5), filter("HS", 8000, -4),
        filter("LS Q", 50, 3, 0.9), filter("HS Q", 5000, 3, 0.6),
        filter("PK", 200, -3, 1, false), filter("PK", 300, 0, 1),
        QJsonObject{{"type", "None"}, {"enabled", true}},
    });
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.bands.size(), 5);
    QCOMPARE(result.bands[0].type, BandType::Peaking);
    QCOMPARE(result.bands[0].q, 9.1);
    QCOMPARE(result.bands[1].type, BandType::LowShelf);
    QCOMPARE(result.bands[1].q, kShelfQ);
    QCOMPARE(result.bands[2].type, BandType::HighShelf);
    QCOMPARE(result.bands[2].q, kShelfQ);
    QCOMPARE(result.bands[3].q, 0.9);
    QCOMPARE(result.bands[4].type, BandType::HighShelf);
    QVERIFY(result.warnings.isEmpty());
}

void RewTests::plainShelvesInTextUseSlopeOne() {
    const RewResult result = parseRewText("Filter  1: ON  LS       Fc    60.0 Hz  Gain   5.0 dB\n"
                                          "Filter  2: ON  LS Q     Fc    50.0 Hz  Gain   3.0 dB  Q  0.900\n");
    QCOMPARE(result.bands.size(), 2);
    QCOMPARE(result.bands[0].q, kShelfQ);
    QCOMPARE(result.bands[1].type, BandType::LowShelf);
    QCOMPARE(result.bands[1].q, 0.9);
}

void RewTests::reportsWhatItCannotRun() {
    const RewResult result = bandsFromRewFilters({filter("PK", 100, -3, 2), filter("LP", 9000, 0),
                                                  filter("Modal", 45, -5)});
    QVERIFY(result.ok);
    QCOMPARE(result.bands.size(), 1);
    QCOMPARE(result.unsupported, 2);
    QVERIFY(result.warnings.first().contains("LP, Modal"));
}

void RewTests::explainsAMeasurementWithoutFilters() {
    const RewResult result = bandsFromRewFilters({QJsonObject{{"type", "None"}, {"enabled", true}}});
    QVERIFY(!result.ok);
    QVERIFY(result.error.contains("Match target"));
}

void RewTests::keepsTheStrongestSixteenInOrder() {
    QJsonArray filters{filter("LS", 40, 2)};
    for (int i = 0; i < 21; ++i)
        filters.append(filter("PK", 100 + i * 50, i % 4 == 0 ? -0.5 : -6.0, 4));
    const RewResult result = bandsFromRewFilters(filters);
    QCOMPARE(result.bands.size(), kMaxBands);
    QCOMPARE(result.bands[0].type, BandType::LowShelf);
    for (int i = 1; i < result.bands.size(); ++i) {
        QCOMPARE(result.bands[i].gain, -6.0);
        QVERIFY(i == 1 || result.bands[i].freq > result.bands[i - 1].freq);
    }
    QVERIFY(result.warnings.first().contains("22"));
}

void RewTests::preampCoversTheHighestPoint() {
    QCOMPARE(safePreamp(bandsFromRewFilters({filter("PK", 45, -8, 4)}).bands), 0.0);
    // Narrow enough to fall between the points of any plot.
    const auto bands = bandsFromRewFilters({filter("PK", 1003.3, 6, 20), filter("PK", 1003.3, 3, 20)}).bands;
    const double preamp = safePreamp(bands);
    QVERIFY(preamp <= -9.0 && preamp >= -9.1);
}

void RewTests::floatsMatchRewsOwnExample() {
    const QVector<float> values{0.125f, 0.25f, 0.375f, 0.5f};
    QCOMPARE(encodeRewFloats(values), QByteArray("PgAAAD6AAAA+wAAAPwAAAA=="));
    QCOMPARE(decodeRewFloats("PgAAAD6AAAA+wAAAPwAAAA=="), values);
}

void RewTests::measurementsSortByNumber() {
    QJsonObject object;
    for (int i = 1; i <= 11; ++i)
        object.insert(QString::number(i), QJsonObject{{"uuid", QString::number(i)}, {"title", "m"}});
    const auto measurements = measurementsFromJson(object);
    QCOMPARE(measurements.size(), 11);
    QCOMPARE(measurements[1].uuid, QString("2"));
    QCOMPARE(measurements[10].uuid, QString("11"));
}

void RewTests::waitsOutTheStartUp404() {
    qputenv("RECURVE_REW", "/bin/true");
    FakeRew server;
    server.notReadyFor = 2;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    RewSession session(nullptr, server.serverPort());
    session.refresh();
    QTRY_COMPARE(server.seen.size(), 1);
    QTest::qWait(50);
    QCOMPARE(session.state(), QString("stopped"));
    session.setWatching(true);
    QTRY_COMPARE(session.state(), QString("ready"));
    QVERIFY(session.version().contains("5.40"));
}

void RewTests::ignoresAnotherServerOnThePort() {
    qputenv("RECURVE_REW", "/bin/true");
    FakeRew server;
    server.pages["/version"] = R"({"message":"something else"})";
    QVERIFY(server.listen(QHostAddress::LocalHost));
    RewSession session(nullptr, server.serverPort());
    session.refresh();
    QTRY_COMPARE(server.seen.size(), 1);
    QTest::qWait(50);
    QCOMPARE(session.state(), QString("stopped"));
}

void RewTests::importsFromAMeasurement() {
    FakeRew server;
    server.pages["/measurements"] = R"({"1":{"uuid":"abc","title":"Sofa","date":"today"}})";
    server.pages["/measurements/abc/filters"] =
        QJsonDocument(QJsonArray{filter("PK", 45, -6, 4)}).toJson();
    QVERIFY(server.listen(QHostAddress::LocalHost));
    RewSession session(nullptr, server.serverPort());
    session.refresh();
    QTRY_COMPARE(session.measurements().size(), 1);

    QString name;
    RewResult result;
    connect(&session, &RewSession::filtersReady, this, [&](const QString &n, const RewResult &r) {
        name = n;
        result = r;
    });
    session.importFilters("abc", "Sofa");
    QTRY_COMPARE(name, QString("Sofa"));
    QCOMPARE(result.bands.size(), 1);

    QSignalSpy failures(&session, &RewSession::failed);
    session.importFilters("gone", "Old");
    QTRY_COMPARE(failures.size(), 1);
}

void RewTests::reportsAMissingRew() {
    qputenv("RECURVE_REW", "/nonexistent/rew");
    RewSession session(nullptr, freePort());
    session.refresh();
    QTRY_COMPARE(session.state(), QString("absent"));
}

void RewTests::noticesALauncherThatQuits() {
    qputenv("RECURVE_REW", "/bin/false");
    RewSession session(nullptr, freePort());
    QSignalSpy failures(&session, &RewSession::failed);
    session.startHeadless();
    QTRY_COMPARE(failures.size(), 1);
    QCOMPARE(session.state(), QString("stopped"));
}

void RewTests::neverStopsARewItDidNotStart() {
    FakeRew server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    {
        RewSession session(nullptr, server.serverPort());
        session.refresh();
        QTRY_COMPARE(session.state(), QString("ready"));
        session.startHeadless();
        session.stop();
    }
    QTest::qWait(50);
    QVERIFY(!server.seen.contains("/application/command"));
}

void RewTests::killsAHeadlessRewAndItsChildren() {
    QTemporaryDir directory;
    const QString script = directory.filePath("rew");
    const QString pidFile = directory.filePath("pid");
    QFile file(script);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("#!/bin/sh\nsleep 60 &\necho $! > '" + pidFile.toUtf8() + "'\nwait\n");
    file.close();
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);

    qputenv("RECURVE_REW", script.toUtf8());
    RewSession session(nullptr, freePort());
    session.startHeadless();
    QTRY_VERIFY(QFileInfo(pidFile).size() > 0);
    QFile pid(pidFile);
    QVERIFY(pid.open(QIODevice::ReadOnly));
    const QString process = "/proc/" + QString::fromLatin1(pid.readAll()).trimmed();
    QVERIFY(QFileInfo::exists(process));
    session.stop();
    QTRY_VERIFY(!QFileInfo::exists(process));
}

void RewTests::matchesARealRew() {
    const QByteArray launcher = qgetenv("RECURVE_REW_LIVE");
    if (launcher.isEmpty())
        QSKIP("Set RECURVE_REW_LIVE to a REW 5.40 launcher to run this");
    qputenv("RECURVE_REW", launcher);

    const quint16 port = freePort();
    RewSession session(nullptr, port);
    QSignalSpy failures(&session, &RewSession::failed);
    session.startHeadless();
    QTRY_COMPARE_WITH_TIMEOUT(session.state(), QString("ready"), 40000);

    QNetworkAccessManager network;
    const auto send = [&](const QByteArray &verb, const QString &path, const QJsonDocument &body = {}) {
        QNetworkRequest request(QUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(port).arg(path)));
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        QNetworkReply *reply = network.sendCustomRequest(request, verb, body.isNull() ? QByteArray() : body.toJson());
        QSignalSpy(reply, &QNetworkReply::finished).wait(10000);
        const QByteArray answer = reply->readAll();
        reply->deleteLater();
        return QJsonDocument::fromJson(answer);
    };

    // A silent stand-in for a measurement: a single impulse, nothing is played.
    QVector<float> impulse(65536, 0.0f);
    impulse[4800] = 1.0f;
    send("POST", "/import/impulse-response-data",
         QJsonDocument(QJsonObject{{"identifier", "impulse"}, {"startTime", -0.1}, {"sampleRate", 48000},
                                   {"splOffset", 75}, {"applyCal", false},
                                   {"data", QString::fromLatin1(encodeRewFloats(impulse))}}));
    session.setWatching(true);
    QTRY_COMPARE_WITH_TIMEOUT(session.measurements().size(), 1, 10000);
    const QString uuid = session.measurements().first().toMap().value("uuid").toString();

    QJsonArray filters{filter("PK", 66.5, -8.33, 9.11), filter("LS", 60, 5), filter("HS", 8000, -4),
                       filter("LS Q", 40, 3, 0.9), filter("PK", 1100, 4, 2)};
    for (int i = 0; i < filters.size(); ++i) {
        QJsonObject one = filters[i].toObject();
        one.insert("index", i + 1);
        send("PUT", "/measurements/" + uuid + "/filters", QJsonDocument(one));
    }

    RewResult result;
    connect(&session, &RewSession::filtersReady, this, [&](const QString &, const RewResult &r) { result = r; });
    session.importFilters(uuid, "impulse");
    QTRY_VERIFY(result.ok);
    QCOMPARE(result.bands.size(), 5);

    // REW's impulse response of those same filters, against our own curve.
    const auto answer = send("GET", "/measurements/" + uuid + "/filters-impulse-response?samplerate=48000&length=65536");
    const QVector<float> response = decodeRewFloats(answer.object().value("data").toString().toLatin1());
    QVERIFY(response.size() >= 32768);
    const auto rewDb = [&](double freq) {
        std::complex<double> sum = 0;
        for (int n = 0; n < response.size(); ++n)
            sum += double(response[n]) * std::polar(1.0, -2.0 * M_PI * freq * n / 48000.0);
        return 20.0 * std::log10(std::abs(sum));
    };
    const double reference = rewDb(300) - responseDb(result.bands, 0, false, 48000, 300);
    const auto worstAgainst = [&](const QVector<Band> &bands) {
        double worst = 0;
        for (double freq = 20; freq < 20000; freq *= 1.06) {
            const double difference = rewDb(freq) - reference - responseDb(bands, 0, false, 48000, freq);
            if (!std::isfinite(difference))
                return 999.0;
            worst = std::max(worst, std::abs(difference));
        }
        return worst;
    };
    const double worst = worstAgainst(result.bands);
    // The comparison has to be able to fail: a slightly wrong shelf must show.
    QVector<Band> wrong = result.bands;
    wrong[1].q = 1.0;
    const double worstWrong = worstAgainst(wrong);
    qInfo("largest difference from REW: %.6f dB; with one shelf at Q 1.0: %.3f dB", worst, worstWrong);
    QVERIFY(worst < 0.05);
    QVERIFY(worstWrong > 0.3);

    session.stop();
    QCOMPARE(failures.size(), 0);
}

QTEST_GUILESS_MAIN(RewTests)

#include "rew_tests.moc"
