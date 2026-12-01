// eqOmarchy — a system-wide parametric equalizer for PipeWire, fed from REW.

#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QTimer>
#include <QUrl>

#include "backend.h"
#include "filepicker.h"
#include "theme.h"
#include "translator.h"

int main(int argc, char *argv[]) {
    // `eqomarchy --apply` pushes the saved curve and exits, which lets a login
    // service restore the EQ after a reboot.
    const bool applyOnly = QStringList(argv, argv + argc).contains("--apply");
    if (applyOnly)
        qputenv("QT_QPA_PLATFORM", "offscreen");

    QGuiApplication app(argc, argv);
    app.setApplicationName("eqomarchy");
    app.setApplicationVersion("0.1.0");

    // Matches the window to eqomarchy.desktop, so the compositor (Wayland
    // app_id) and the launcher pick up the installed icon.
    app.setDesktopFileName("eqomarchy");
    app.setWindowIcon(QIcon::fromTheme("eqomarchy"));

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend;
    FilePicker picker;

    if (applyOnly) {
        QTimer::singleShot(2000, &app, &QCoreApplication::quit);
        return app.exec();
    }

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    QObject::connect(&picker, &FilePicker::picked, &backend, &Backend::importFile);
    QObject::connect(&picker, &FilePicker::failed, &backend, &Backend::note);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("picker", &picker);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    // `eqomarchy filters.txt` imports at startup, which is handy from a
    // terminal right after REW writes the file.
    const QStringList arguments = app.arguments();
    if (arguments.size() > 1) {
        const QString path = arguments.at(1);
        QTimer::singleShot(0, &backend, [&backend, path] { backend.importFile(QUrl::fromLocalFile(path)); });
    }

    return app.exec();
}
