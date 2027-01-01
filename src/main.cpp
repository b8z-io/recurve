// Recurve — a system-wide parametric equalizer for PipeWire, fed from REW.

#include <QGuiApplication>
#include <QFileInfo>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include "analyser.h"
#include "backend.h"
#include "engine.h"
#include "filepicker.h"
#include "measurer.h"
#include "rewsession.h"
#include "theme.h"
#include "translator.h"

int main(int argc, char *argv[]) {
    // `recurve --apply` pushes the saved curve and exits; `--apply --watch`
    // stays connected and pushes it again whenever PipeWire restarts, which is
    // what the login service runs. Neither opens a window.
    const QStringList arguments(argv, argv + argc);
    const bool applyOnly = arguments.contains("--apply");
    const bool watch = arguments.contains("--watch");
    if (applyOnly)
        qputenv("QT_QPA_PLATFORM", "offscreen");

    QGuiApplication app(argc, argv);
    app.setApplicationName("recurve");
    app.setApplicationVersion("0.15.0");

    // Matches the window to recurve.desktop, so the compositor (Wayland
    // app_id) and the launcher pick up the installed icon.
    app.setDesktopFileName("recurve");
    app.setWindowIcon(QIcon::fromTheme("recurve"));

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend;
    FilePicker picker;

    if (applyOnly) {
        backend.followState();
        // A one-shot still needs a moment for the sink to appear after a cold
        // boot; the watched service simply lives on and retries by itself.
        if (!watch)
            QTimer::singleShot(3000, &app, &QCoreApplication::quit);
        return app.exec();
    }

    RewSession rew;
    Measurer measurer;
    measurer.setCanTime(AudioEngine::alignsTime());
    FilePicker calibrationPicker;
    Analyser analyser(nullptr, QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
                                   + "/window.ini");

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    QObject::connect(&picker, &FilePicker::picked, &backend, &Backend::importFile);
    QObject::connect(&picker, &FilePicker::failed, &backend, &Backend::note);
    QObject::connect(&rew, &RewSession::filtersReady, &backend, &Backend::adoptRewFilters);
    QObject::connect(&rew, &RewSession::failed, &backend, &Backend::note);
    QObject::connect(&calibrationPicker, &FilePicker::picked, &measurer, &Measurer::loadCalibration);
    QObject::connect(&calibrationPicker, &FilePicker::failed, &backend, &Backend::note);
    FilePicker roomPicker;
    QObject::connect(&roomPicker, &FilePicker::picked, &measurer, &Measurer::openRoom);
    QObject::connect(&roomPicker, &FilePicker::placed, &measurer, &Measurer::saveRoom);
    // Beside the buttons, not in the window behind them.
    QObject::connect(&roomPicker, &FilePicker::failed, &measurer, &Measurer::roomFileFailed);
    QObject::connect(&measurer, &Measurer::ready, &backend, &Backend::adoptCorrection);
    engine.rootContext()->setContextProperty("rew", &rew);
    engine.rootContext()->setContextProperty("measurer", &measurer);
    engine.rootContext()->setContextProperty("calibrationPicker", &calibrationPicker);
    engine.rootContext()->setContextProperty("roomPicker", &roomPicker);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("analyser", &analyser);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("picker", &picker);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    // `recurve filters.txt` imports at startup, which is handy from a
    // terminal right after REW writes the file.
    for (int i = 1; i < arguments.size(); ++i) {
        const QString argument = arguments.at(i);
        if (argument.startsWith('-') || !QFileInfo::exists(argument))
            continue;
        QTimer::singleShot(0, &backend, [&backend, argument] {
            backend.importFile(QUrl::fromLocalFile(argument));
        });
        break;
    }

    return app.exec();
}
