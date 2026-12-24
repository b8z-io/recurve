// Loads the real window. A QML mistake compiles fine and only shows when the
// app opens, so open it. Cut off from PipeWire and the user's own settings:
// a Backend that could reach the sink would retune it.
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "filepicker.h"
#include "rewsession.h"
#include "theme.h"
#include "translator.h"

class WindowTests : public QObject {
    Q_OBJECT

private slots:
    void opensWithItsRewPanel();
    void toneSlidersAreBands();
    void toneNeedsAFreeBand();
    void reportsThePeak();
};

void WindowTests::opensWithItsRewPanel() {
    Translator translator;
    Theme theme;
    Backend backend;
    FilePicker picker;
    // Port 1: nothing answers there, whatever REW is doing on this machine.
    RewSession rew(nullptr, 1);

    QQmlApplicationEngine engine;
    QStringList warnings;
    connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
        for (const QQmlError &error : errors)
            warnings.append(error.toString());
    });
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("picker", &picker);
    engine.rootContext()->setContextProperty("rew", &rew);
    engine.load(QUrl("qrc:/Main.qml"));
    QVERIFY2(!engine.rootObjects().isEmpty(), qPrintable(warnings.join('\n')));

    QObject *panel = nullptr;
    for (QObject *object : engine.rootObjects().first()->findChildren<QObject *>()) {
        if (QByteArray(object->metaObject()->className()).startsWith("RewPopup"))
            panel = object;
    }
    QVERIFY(panel);
    QMetaObject::invokeMethod(panel, "open");
    QTRY_VERIFY(rew.watching());
    QMetaObject::invokeMethod(panel, "close");
    QTRY_VERIFY(!rew.watching());
    QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
}

void WindowTests::toneSlidersAreBands() {
    Backend backend;
    backend.resetFlat();
    backend.setBand(0, "enabled", true);
    backend.setBand(0, "gain", -4.0);
    const double before = backend.responseAt(1000);

    backend.setTreble(3.0);
    backend.setBass(5.0);
    QCOMPARE(backend.treble(), 3.0);
    QCOMPARE(backend.bass(), 5.0);
    QVERIFY(std::abs(backend.responseAt(16000) - 3.0) < 0.3);
    QVERIFY(std::abs(backend.responseAt(1000) - before) < 0.3);

    // Moving a slider reuses its band; the correction's own band is untouched.
    backend.setTreble(-2.0);
    QCOMPARE(backend.treble(), -2.0);
    QCOMPARE(backend.bandMarks().size(), 3);
    QCOMPARE(backend.bandMarks().first().toMap().value("gain").toDouble(), -4.0);

    backend.setTreble(0.0);
    backend.setBass(0.0);
    QCOMPARE(backend.bandMarks().size(), 1);
    QCOMPARE(backend.treble(), 0.0);

    // They come back with a preset.
    backend.setTreble(4.0);
    QVERIFY(backend.savePreset("Tone"));
    backend.resetFlat();
    QCOMPARE(backend.treble(), 0.0);
    QVERIFY(backend.loadPreset("Tone"));
    QCOMPARE(backend.treble(), 4.0);
}

void WindowTests::toneNeedsAFreeBand() {
    Backend backend;
    backend.resetFlat();
    for (int i = 0; i < backend.bandCount(); ++i) {
        backend.setBand(i, "enabled", true);
        backend.setBand(i, "gain", 1.0);
    }
    backend.setBass(3.0);
    QCOMPARE(backend.bass(), 0.0);
    QVERIFY(!backend.message().isEmpty());
}

void WindowTests::reportsThePeak() {
    Backend backend;
    backend.resetFlat();
    backend.setPreamp(-6.0);
    QVERIFY(std::abs(backend.peakDb() + 6.0) < 0.01);
    backend.setTreble(6.0);
    QVERIFY(std::abs(backend.peakDb()) < 0.1);
    backend.setBypass(true);
    QVERIFY(std::abs(backend.peakDb()) < 0.1);
}

int main(int argc, char *argv[]) {
    QTemporaryDir home;
    for (const char *name : {"XDG_CONFIG_HOME", "XDG_CACHE_HOME"})
        qputenv(name, home.path().toUtf8());
    for (const char *name : {"PIPEWIRE_RUNTIME_DIR", "PULSE_RUNTIME_PATH"})
        qputenv(name, "/nonexistent");
    qputenv("PIPEWIRE_REMOTE", "none");
    qputenv("PULSE_SERVER", "none");

    QGuiApplication app(argc, argv);
    app.setApplicationName("recurve");
    QQuickStyle::setStyle("Material");
    WindowTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "window_tests.moc"
