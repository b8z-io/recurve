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
