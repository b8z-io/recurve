// Loads the real window. A QML mistake compiles fine and only shows when the
// app opens, so open it. Cut off from PipeWire and the user's own settings:
// a Backend that could reach the sink would retune it.
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QQuickView>
#include <QtTest>

#include <cmath>

#include <algorithm>

#include "analyser.h"
#include "backend.h"
#include "filepicker.h"
#include "measurer.h"
#include "pretend_room.h"
#include "rewsession.h"
#include "theme.h"
#include "translator.h"

// Items a Repeater makes are only reachable through the visual tree.
static QQuickItem *find(QQuickItem *in, const QString &name) {
    if (in->objectName() == name)
        return in;
    for (QQuickItem *child : in->childItems()) {
        if (QQuickItem *found = find(child, name))
            return found;
    }
    return nullptr;
}

// Without fonts, as on a bare Windows runner, every letter is a wide box and no row fits.
static bool hasLetters() {
    const QFontMetricsF font{QGuiApplication::font()};
    return font.horizontalAdvance("iiii") < font.horizontalAdvance("WWWW");
}

static QQuickItem *findShown(QQuickItem *in, const QString &name) {
    if (!in->isVisible())
        return nullptr;
    if (in->objectName() == name)
        return in;
    for (QQuickItem *child : in->childItems()) {
        if (QQuickItem *found = findShown(child, name))
            return found;
    }
    return nullptr;
}

// Plays whatever it is told to, and counts how often it was opened.
struct PretendTap : Analyser::Tap {
    static inline int opened = 0;
    static inline PretendTap *latest = nullptr;
    void open() override { ++opened; latest = this; }
    ~PretendTap() override { if (latest == this) latest = nullptr; }
    static std::unique_ptr<Analyser::Tap> make() { return std::make_unique<PretendTap>(); }

    void play(const std::vector<double> &notes, double loud, int frames = Analyser::kLong) {
        for (int i = 0; i < frames; ++i, ++at) {
            double value = 0.0;
            for (const double hz : notes)
                value += loud * std::sin(2.0 * M_PI * hz * at / 48000.0);
            hear(float(value), float(value));
        }
    }
    qint64 at = 0;
};

class WindowTests : public QObject {
    Q_OBJECT

private slots:
    void opensWithItsPanels();
    void keepsACorrectionAsANewPreset();
    void barsShowTheRightNotes();
    void barsFollowTheMusic();
    void seatFollowsTheSliders();
    void toneSlidersAreBands();
    void toneSparesBandsSwitchedOff();
    void toneNeedsAFreeBand();
    void speakersCanDiffer();
    void reportsThePeak();
    void explainsWhatItHeard();
    void bypassesAtTheSameLoudness();
    void presetsAreRenamedAndDeleted(); // last, as the others need the preset it deletes
};

void WindowTests::opensWithItsPanels() {
    Translator translator;
    Theme theme;
    Analyser analyser(nullptr, {}, PretendTap::make);
    Backend backend;
    FilePicker picker;
    // Port 1: nothing answers there, whatever REW is doing on this machine.
    RewSession rew(nullptr, 1);
    Measurer measurer;
    FilePicker calibrationPicker, roomPicker;

    QQmlApplicationEngine engine;
    QStringList warnings;
    connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
        for (const QQmlError &error : errors)
            warnings.append(error.toString());
    });
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("analyser", &analyser);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("picker", &picker);
    engine.rootContext()->setContextProperty("rew", &rew);
    engine.rootContext()->setContextProperty("measurer", &measurer);
    engine.rootContext()->setContextProperty("calibrationPicker", &calibrationPicker);
    engine.rootContext()->setContextProperty("roomPicker", &roomPicker);
    engine.load(QUrl("qrc:/Main.qml"));
    QVERIFY2(!engine.rootObjects().isEmpty(), qPrintable(warnings.join('\n')));

    QObject *panel = nullptr, *measure = nullptr;
    for (QObject *object : engine.rootObjects().first()->findChildren<QObject *>()) {
        if (QByteArray(object->metaObject()->className()).startsWith("RewPopup"))
            panel = object;
        if (QByteArray(object->metaObject()->className()).startsWith("MeasurePopup"))
            measure = object;
    }
    QVERIFY(panel);
    QMetaObject::invokeMethod(panel, "open");
    QTRY_VERIFY(rew.watching());
    QMetaObject::invokeMethod(panel, "close");
    QTRY_VERIFY(!rew.watching());

    // The measure panel, empty and then with a room in it.
    QVERIFY(measure);
    QMetaObject::invokeMethod(measure, "open");
    QTRY_VERIFY(measure->property("opened").toBool());
    SweepResult sweep;
    sweep.ok = true;
    sweep.impulse.fill(0.0f, 131072);
    sweep.peakIndex = 4800;
    sweep.impulse[4800] = 0.1f;
    sweep.noiseOffset = 52800;
    // An odd one is asked about first.
    SweepResult odd = sweep;
    odd.doubt = "notes near 250 Hz came 20 ms late.";
    QObject *keep = measure->findChild<QObject *>("keepButton");
    QVERIFY(keep && !keep->property("visible").toBool());
    measurer.review(odd, odd);
    QVERIFY(keep->property("visible").toBool());
    if (qEnvironmentVariableIsSet("RECURVE_SHOT")) {
        QTest::qWait(500);
        qobject_cast<QQuickWindow *>(engine.rootObjects().first())->grabWindow().save(qEnvironmentVariable("RECURVE_SHOT"));
    }
    QMetaObject::invokeMethod(keep, "clicked");
    QCOMPARE(measurer.positions(), 1);
    QVERIFY(!keep->property("visible").toBool());
    QObject *use = measure->findChild<QObject *>("useButton");
    QVERIFY(use);
    QTRY_VERIFY(use->property("enabled").toBool());
    QMetaObject::invokeMethod(find(qobject_cast<QQuickWindow *>(engine.rootObjects().first())->contentItem(), "choice-harman"), "clicked");
    QCOMPARE(measurer.target(), QString("harman"));
    // With no devices there is nothing to play through, and it says so.
    measurer.setOutput({});
    QMetaObject::invokeMethod(measure->findChild<QObject *>("measureButton"), "clicked");
    QVERIFY(!measurer.error().isEmpty());
    QVERIFY(!measurer.busy());
    connect(&measurer, &Measurer::ready, &backend, &Backend::adoptCorrection);
    QMetaObject::invokeMethod(use, "clicked");
    QVERIFY(backend.presetName().startsWith("Room Harman L/R "));
    QCOMPARE(backend.side(), QString("left"));
    QTRY_VERIFY(!measure->property("visible").toBool());
    QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
}

void WindowTests::explainsWhatItHeard() {
    Translator translator;
    Theme theme;
    Analyser analyser(nullptr, {}, PretendTap::make);
    Backend backend;
    FilePicker picker, calibrationPicker;
    RewSession rew(nullptr, 1);
    const QTemporaryDir folder;
    Measurer measurer(nullptr, folder.filePath("room.json"));
    measurer.setGap({true, 0.42, 10.0, false});
    for (int i = 0; i < 3; ++i)
        measurer.addPosition(PretendRoom{true, i}.measure(), PretendRoom{true, i}.measure(1.2));
    measurer.addClose(0, PretendRoom{false, 0}.measure());
    measurer.addClose(1, PretendRoom{false, 0}.measure());
    measurer.addCheck(PretendRoom{true, 1}.measure(), PretendRoom{true, 2}.measure());

    QQmlApplicationEngine engine;
    QStringList warnings;
    connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
        for (const QQmlError &error : errors)
            warnings.append(error.toString());
    });
    const auto give = [&](const char *name, QObject *object) { engine.rootContext()->setContextProperty(name, object); };
    give("translator", &translator);
    give("theme", &theme);
    give("analyser", &analyser);
    give("backend", &backend);
    give("picker", &picker);
    give("rew", &rew);
    give("measurer", &measurer);
    give("calibrationPicker", &calibrationPicker);
    engine.load(QUrl("qrc:/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    const QString shots = qEnvironmentVariable("RECURVE_SHOTS");
    const auto shot = [&](const QString &name) {
        QTest::qWait(shots.isEmpty() ? 30 : 500);
        if (!shots.isEmpty())
            window->grabWindow().save(shots + "/" + name + ".png");
    };
    QObject *measure = nullptr;
    for (QObject *object : window->findChildren<QObject *>()) {
        if (QByteArray(object->metaObject()->className()).startsWith("MeasurePopup"))
            measure = object;
    }
    QVERIFY(measure);
    QMetaObject::invokeMethod(measure, "open");
    QTRY_VERIFY(measure->property("opened").toBool());
    shot("measure");
    // It has to fit the smallest window.
    window->resize(860, 600);
    QTRY_VERIFY(measure->property("height").toDouble() <= 600);
    shot("small");
    window->resize(1200, 840);
    QMetaObject::invokeMethod(measure->findChild<QObject *>("explainButton"), "clicked");
    QObject *explain = measure->findChild<QObject *>("explainPopup");
    QVERIFY(explain);
    QTRY_VERIFY(explain->property("opened").toBool());
    for (const char *view : {"fit", "fft", "decay", "filters", "speaker", "timing", "check"}) {
        explain->setProperty("view", view);
        if (QByteArray(view) == "fit" || QByteArray(view) == "filters" || QByteArray(view) == "timing")
            QTRY_VERIFY(!explain->property("rows").toList().isEmpty());
        shot(view);
    }
    // The speakers can be looked at with the range on Bass too.
    measurer.setFullRange(false);
    QTRY_VERIFY(!measurer.result().value("full").toBool());
    explain->setProperty("view", "speaker");
    shot("speaker-bass");
    measurer.setFullRange(true);
    QTRY_VERIFY(measurer.result().value("full").toBool());
    // The room, first as it comes and then with its own sizes.
    explain->setProperty("view", "room");
    shot("room-numbers");
    QObject *numbers = explain->findChild<QObject *>("roomNumbers");
    QVERIFY(numbers && numbers->property("visible").toBool());
    // Empty until something is added, and every kind can be.
    const auto things = [&] { return measurer.room().value("things").toList(); };
    QVERIFY(things().isEmpty());
    for (int i = 0; i < 7; ++i) {
        QQuickItem *add = find(qobject_cast<QQuickItem *>(numbers), QString("addThing%1").arg(i));
        QVERIFY(add);
        QMetaObject::invokeMethod(add, "clicked");
        QCOMPARE(things().size(), i + 1);
    }
    // The first is a hard panel lying flat; make it a soft box.
    const auto pick = [&](const char *name) {
        QQuickItem *option = find(qobject_cast<QQuickItem *>(numbers), name);
        return option && QMetaObject::invokeMethod(option, "clicked");
    };
    QVERIFY(!things()[0].toMap().value("soft").toBool() && things()[0].toMap().value("size").toList()[2].toDouble() == 0.0);
    QVERIFY(pick("choice-soft") && pick("choice-box"));
    QVERIFY(things()[0].toMap().value("soft").toBool() && things()[0].toMap().value("size").toList()[2].toDouble() > 0.0);
    QVERIFY(pick("choice-panel") && pick("choice-0"));
    QCOMPARE(things()[0].toMap().value("size").toList()[0].toDouble(), 0.0);
    QVERIFY(things()[0].toMap().value("size").toList()[2].toDouble() > 0.0);
    shot("room-things");
    // As PretendRoom has it: echoes 0.86, 1.82 and 2.88 m longer.
    measurer.setRoom(R"({"width": 3.4, "length": 4.3, "height": 2.4, "left": [0.75, 0.5, 1.0], "right": [2.6, 0.55, 1.0],
                         "seat": [1.7, 2.6, 1.15], "things": [{"name": "coffee table", "corner": [1.1, 1.3, 0.42], "size": [1.2, 0.6, 0]},
                         {"name": "sofa", "corner": [0.7, 2.3, 0], "size": [2, 0.9, 0.8], "soft": true},
                         {"name": "cabinet", "corner": [1.1, 0, 0], "size": [1.1, 0.4, 0.5]}]})");
    shot("room-numbers-own");
    // The same room through a file: nothing counts until each part is agreed to.
    {
        const QVariantMap mine = measurer.room();
        QTemporaryDir folder;
        const QUrl file = QUrl::fromLocalFile(folder.filePath("room.json"));
        measurer.saveRoom(file);
        measurer.openRoom(QUrl::fromLocalFile(folder.filePath("missing.json")));
        QVERIFY(!numbers->property("failure").toString().isEmpty() && !measurer.canUndoRoom());
        measurer.openRoom(file);
        QVERIFY(numbers->property("failure").toString().isEmpty());
        QCOMPARE(numbers->property("unchecked").toInt(), 7);
        QVERIFY(!numbers->findChild<QObject *>("useRoom")->property("enabled").toBool());
        shot("room-file");
        const QQuickItem *form = findShown(qobject_cast<QQuickItem *>(numbers), "roomForm");
        QVERIFY(form);
        for (const QQuickItem *row : form->childItems())
            QVERIFY(!row->isVisible() || !hasLetters()
                    || row->x() + row->width() <= form->width() + 1); // nothing runs off the side
        measurer.undoRoom();
        QCOMPARE(measurer.room(), mine);
        measurer.openRoom(file);
        for (int left = 7; left > 0; --left) {
            QCOMPARE(numbers->property("unchecked").toInt(), left);
            QQuickItem *agree = findShown(qobject_cast<QQuickItem *>(numbers), "agree");
            QVERIFY(agree);
            QMetaObject::invokeMethod(agree, "clicked");
        }
        QVERIFY(!findShown(qobject_cast<QQuickItem *>(numbers), "agree"));
        QCOMPARE(measurer.room(), mine);
        QVERIFY(numbers->findChild<QObject *>("useRoom")->property("enabled").toBool());
    }
    QMetaObject::invokeMethod(numbers->findChild<QObject *>("useRoom"), "clicked");
    QVERIFY(!numbers->property("visible").toBool());
    QVERIFY(measurer.room().value("use").toBool());
    QTRY_VERIFY(explain->property("rows").toList().size() > 5);
    shot("room");
    for (int i = 0; i < 12; ++i) {
        explain->setProperty("chosen", i);
        shot(QString("room-%1").arg(i));
    }
    // The same in three dimensions.
    explain->setProperty("chosen", -1);
    QQuickItem *solid = find(window->contentItem(), "choice-solid");
    QVERIFY(solid);
    QMetaObject::invokeMethod(solid, "clicked");
    auto *space = qobject_cast<QQuickItem *>(explain->findChild<QObject *>("roomSpace"));
    QVERIFY(space);
    QTRY_VERIFY(space->isVisible() && space->width() > 300);
    const auto at = [&](double x, double y, double z) {
        QVariant spot;
        QMetaObject::invokeMethod(space, "project", Q_RETURN_ARG(QVariant, spot), Q_ARG(QVariant, QVariantList({x, y, z})));
        return spot.toList();
    };
    // Facing the speakers: left is left, up is up, and the seat is nearer than the front wall.
    space->setProperty("turn", 0.0);
    QVERIFY(at(0.75, 0.5, 1)[0].toDouble() < at(2.6, 0.5, 1)[0].toDouble());
    QVERIFY(at(1, 1, 2)[1].toDouble() < at(1, 1, 0)[1].toDouble());
    QVERIFY(at(1, 2.6, 1)[2].toDouble() > at(1, 0, 1)[2].toDouble());
    // However it is turned, no corner leaves the view.
    for (double turn = -3; turn <= 3; turn += 0.5) {
        for (double tilt : {-0.2, 0.3, 0.9, 1.57}) {
            space->setProperty("turn", turn);
            space->setProperty("tilt", tilt);
            for (int corner = 0; corner < 8; ++corner) {
                const QVariantList p = at(corner & 1 ? 3.4 : 0, corner & 2 ? 4.3 : 0, corner & 4 ? 2.4 : 0);
                QVERIFY(p[0].toDouble() >= 0 && p[0].toDouble() <= space->width());
                QVERIFY(p[1].toDouble() >= 0 && p[1].toDouble() <= space->height());
            }
        }
    }
    QMetaObject::invokeMethod(space, "startOver");
    shot("space");
    for (int i : {1, 2, 5, 6}) {
        explain->setProperty("chosen", i);
        shot(QString("space-%1").arg(i));
    }
    // A drag turns it.
    const double before3d = space->property("turn").toDouble();
    const QPoint middle = space->mapToScene(QPointF(space->width() / 2, space->height() / 2)).toPoint();
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, middle);
    QTest::mouseMove(window, middle + QPoint(60, 0));
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, middle + QPoint(60, 0));
    QVERIFY(space->property("turn").toDouble() < before3d - 0.2);
    explain->setProperty("solid", false);
    // A slip is asked about even by someone who keeps every other doubt.
    SweepResult slipped = PretendRoom{true, 1}.measure();
    slipped.doubt = "slipped", slipped.slipped = true;
    const int before = measurer.positions();
    measurer.review(slipped, slipped);
    QCOMPARE(measurer.positions(), before);
    QVERIFY(measurer.questionHint().contains("Measure again"));
    measurer.keep();
    QCOMPARE(measurer.positions(), before + 1);
    measurer.review(slipped, slipped);
    QCOMPARE(measurer.positions(), before + 1);
    measurer.keep();
    measurer.removeLast();
    measurer.removeLast();
    // Only next to the numbers can the seat be dragged, and all is worked out anew.
    explain->setProperty("typing", true);
    auto *plan = explain->findChild<QQuickItem *>("roomPlan");
    QVERIFY(plan);
    const double scale = plan->property("scale_").toDouble();
    const QPointF seat(plan->property("planX").toDouble() + 1.7 * scale, plan->property("planY").toDouble() + 2.6 * scale);
    const auto spot = [&](QPointF p) { return plan->mapToScene(p).toPoint(); };
    QTest::mousePress(window, Qt::LeftButton, {}, spot(seat));
    QTest::mouseMove(window, spot(seat + QPointF(0, 0.5 * scale)));
    QTest::mouseRelease(window, Qt::LeftButton, {}, spot(seat + QPointF(0, 0.5 * scale)));
    QVERIFY(std::abs(measurer.room().value("seat").toList().at(1).toDouble() - 3.1) < 0.03);
    QTRY_VERIFY(numbers->property("visible").toBool());
    window->resize(860, 600);
    shot("room-small-numbers");
    explain->setProperty("typing", false);
    shot("room-small");
    auto *inside = qobject_cast<QQuickItem *>(explain->property("contentItem").value<QObject *>());
    QVERIFY(inside);
    if (hasLetters()) {
        for (QQuickItem *row : inside->childItems().first()->childItems())
            QTRY_VERIFY2(row->width() <= inside->width() + 1, // laid out with the next frame
                         qPrintable(QString("%1 of %2").arg(row->width()).arg(inside->width())));
    }
    window->resize(1200, 840);
    explain->setProperty("view", "timing");
    shot("timing-named");
    // The drum hit: lined up, and as it was.
    auto *hit = explain->findChild<QQuickItem *>("drumHit");
    QVERIFY(hit && hit->isVisible() && hit->property("lined").toBool());
    const QString with = hit->property("says").toString();
    hit->setProperty("on", false);
    QVERIFY(!with.isEmpty() && hit->property("says").toString() != with);
    shot("timing-without");
    hit->setProperty("on", true);
    window->resize(860, 600);
    shot("timing-small");
    window->resize(1200, 840);
    measurer.setTiming("off");
    QTRY_VERIFY(!hit->property("lined").toBool());
    shot("timing-off");
    measurer.setTiming("full");
    QTRY_VERIFY(hit->property("lined").toBool());
    explain->setProperty("view", "fit");
    shot("fit-named");
    measurer.setShowFft(true);
    shot("fit-fft");
    connect(&measurer, &Measurer::ready, &backend, &Backend::adoptCorrection);
    measurer.apply();
    QVERIFY(backend.hasTiming());
    const QString name = backend.presetName();
    backend.resetFlat();
    QVERIFY(!backend.hasTiming());
    QVERIFY(backend.loadPreset(name));
    QVERIFY(backend.hasTiming());
    QVERIFY(backend.timingText().contains("0.42"));
    QMetaObject::invokeMethod(explain, "close");
    QMetaObject::invokeMethod(measure, "close");
    QTRY_VERIFY(!measure->property("visible").toBool());
    shot("main");
    QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
}

void WindowTests::bypassesAtTheSameLoudness() {
    Backend backend;
    backend.adoptCorrection("Quiet", {{true, BandType::Peaking, 60, -9, 4}}, {}, -5.0);
    QVERIFY2(backend.bypassDb() < -4.9 && backend.bypassDb() > -6.5, qPrintable(QString::number(backend.bypassDb())));
    backend.setFair(false);
    QCOMPARE(backend.bypassDb(), 0.0);
    backend.setFair(true);
    // Never louder than the music itself.
    backend.adoptCorrection("Loud", {{true, BandType::HighShelf, 1000, 6, 0.7}}, {}, 0.0);
    QCOMPARE(backend.bypassDb(), 0.0);
}

void WindowTests::keepsACorrectionAsANewPreset() {
    Backend backend;
    backend.setBypass(true);
    const QVector<Band> bands{{true, BandType::Peaking, 180, -9, 5}};
    backend.adoptCorrection("Room Flat", bands, {}, -1.0);
    const QString first = backend.presetName();
    QVERIFY(first.startsWith("Room Flat "));
    QVERIFY(!backend.bypass());
    backend.adoptCorrection("Room Flat", {{true, BandType::Peaking, 90, -4, 5}}, {}, 0.0);
    QVERIFY(backend.presetName().startsWith("Room Flat ") && backend.presetName() != first);
    QVERIFY(backend.loadPreset(first));
    QCOMPARE(backend.bandMarks().first().toMap().value("freq").toDouble(), 180.0);
}

void WindowTests::presetsAreRenamedAndDeleted() {
    Translator translator;
    Theme theme;
    Analyser analyser(nullptr, {}, PretendTap::make);
    Backend backend;
    FilePicker picker, calibrationPicker, roomPicker;
    RewSession rew(nullptr, 1);
    Measurer measurer;
    const auto files = [&] {
        QStringList names;
        for (const QVariant &preset : backend.presets())
            names << preset.toMap().value("file").toString();
        return names;
    };
    for (const QString &file : files())
        QVERIFY(backend.deletePreset(file));
    backend.resetFlat();
    backend.setTreble(2.0);
    QVERIFY(backend.savePreset("Old one"));
    backend.setTreble(5.0);
    QVERIFY(backend.savePreset("Room Flat 5"));

    QQmlApplicationEngine engine;
    QStringList warnings;
    connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
        for (const QQmlError &error : errors)
            warnings.append(error.toString());
    });
    const auto give = [&](const char *name, QObject *object) { engine.rootContext()->setContextProperty(name, object); };
    give("translator", &translator);
    give("theme", &theme);
    give("analyser", &analyser);
    give("backend", &backend);
    give("picker", &picker);
    give("rew", &rew);
    give("measurer", &measurer);
    give("calibrationPicker", &calibrationPicker);
    give("roomPicker", &roomPicker);
    engine.load(QUrl("qrc:/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QObject *popup = nullptr;
    for (QObject *object : window->findChildren<QObject *>()) {
        if (QByteArray(object->metaObject()->className()).startsWith("PresetsPopup"))
            popup = object;
    }
    QVERIFY(popup);
    QMetaObject::invokeMethod(popup, "open");
    QTRY_VERIFY(popup->property("opened").toBool());
    auto *inside = popup->property("contentItem").value<QQuickItem *>();
    const auto click = [&](const char *name) {
        QQuickItem *button = findShown(inside, name);
        return button && QMetaObject::invokeMethod(button, "clicked");
    };
    const QString shots = qEnvironmentVariable("RECURVE_SHOTS");
    const auto shot = [&](const QString &name) {
        if (shots.isEmpty())
            return;
        QTest::qWait(500);
        window->grabWindow().save(shots + "/" + name + ".png");
    };
    shot("presets");

    // The one in use takes its new name with it, and plays on as it was.
    QTRY_VERIFY(findShown(inside, "renameButton-room-flat-5"));
    QVERIFY(click("renameButton-room-flat-5"));
    QTRY_VERIFY(findShown(inside, "rename-room-flat-5"));
    QCOMPARE(findShown(inside, "rename-room-flat-5")->property("text").toString(), QString("Room Flat 5"));
    shot("presets-rename");
    findShown(inside, "rename-room-flat-5")->setProperty("text", "Evening, bright");
    QVERIFY(click("renameButton-room-flat-5"));
    QCOMPARE(backend.presetName(), QString("Evening, bright"));
    QVERIFY(files().contains("evening-bright") && !files().contains("room-flat-5"));
    QCOMPARE(backend.treble(), 5.0);
    // Never over another, nor to nothing; capitals alone are fine.
    QVERIFY(!backend.renamePreset("evening-bright", "Old One"));
    QVERIFY(!backend.renamePreset("evening-bright", "  "));
    QCOMPARE(files().size(), 2);
    QVERIFY(backend.renamePreset("old-one", "OLD one"));
    QCOMPARE(files().size(), 2);

    QTRY_VERIFY(findShown(inside, "deleteButton-old-one"));
    QVERIFY(click("deleteButton-old-one"));
    QCOMPARE(files(), QStringList{"evening-bright"});
    shot("presets-deleted");
    QTRY_VERIFY(findShown(inside, "undoDeleteButton"));
    QVERIFY(click("undoDeleteButton"));
    QCOMPARE(files().size(), 2);
    QVERIFY(backend.loadPreset("OLD one"));
    QCOMPARE(backend.presetName(), QString("OLD one"));
    QCOMPARE(backend.treble(), 2.0);
    QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
}

void WindowTests::barsShowTheRightNotes() {
    const QList<qreal> notes = Analyser::notes();
    QCOMPARE(notes.size(), qsizetype(Analyser::kBars));
    // A note in the middle of a bar, at full scale, reads 0 dB there and
    // nowhere more. In one channel only, half the power.
    for (const int bar : {4, 9, 12, 13, 17, 24, 29}) {
        std::vector<float> sound(Analyser::kLong), none(Analyser::kLong);
        for (size_t i = 0; i < sound.size(); ++i)
            sound[i] = float(std::sin(2.0 * M_PI * notes[bar] * double(i) / 48000.0));
        const std::vector<double> both = Analyser::measure(sound, sound, 48000);
        const std::vector<double> one = Analyser::measure(sound, none, 48000);
        const auto top = std::max_element(both.begin(), both.end()) - both.begin();
        QCOMPARE(int(top), bar);
        QVERIFY2(std::abs(both[size_t(bar)]) < 1.6, qPrintable(QString("%1: %2").arg(bar).arg(both[size_t(bar)])));
        QVERIFY(std::abs(both[size_t(bar)] - one[size_t(bar)] - 3.01) < 0.1);
    }
}

void WindowTests::barsFollowTheMusic() {
    QTemporaryDir folder;
    const QString file = folder.filePath("window.ini");
    {
        Analyser analyser(nullptr, file, PretendTap::make);
        QCOMPARE(analyser.view(), QString("curve"));
        PretendTap::opened = 0;
        analyser.setView("live");
        QCOMPARE(PretendTap::opened, 0); // shown is not yet listening
        analyser.setRunning(true);
        QTRY_VERIFY(PretendTap::latest);
        QVERIFY(!analyser.playing());
        PretendTap::latest->play({1000.0}, 0.3);
        QTRY_VERIFY(analyser.playing());
        QVERIFY(analyser.levels()[17] > 0.5);
        QVERIFY(analyser.levels()[5] < 0.1);
        // The music stops: the bars fall and the lights that mark the peaks
        // stay up a little longer.
        QTRY_VERIFY(!analyser.playing());
        QTRY_VERIFY(analyser.peaks()[17] > analyser.levels()[17] + 0.2);
        QTRY_VERIFY(analyser.levels()[17] < 0.01);
        // The output went away: it is opened again by itself.
        PretendTap::latest->failed.store(true);
        QTRY_COMPARE(PretendTap::opened, 2);
        analyser.setRunning(false);
        QVERIFY(!PretendTap::latest); // nothing listens any more
    }
    QCOMPARE(Analyser(nullptr, file, PretendTap::make).view(), QString("live"));

    Theme theme;
    Analyser analyser(nullptr, {}, PretendTap::make);
    QQuickView view;
    view.rootContext()->setContextProperty("analyser", &analyser);
    view.rootContext()->setContextProperty("theme", &theme);
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.resize(1000, 230);
    view.setSource(QUrl("qrc:/Bars.qml"));
    QVERIFY(view.errors().isEmpty());
    view.show();
    analyser.setRunning(true);
    QTRY_VERIFY(PretendTap::latest);
    PretendTap::latest->play({50.0, 80.0, 100.0, 200.0, 400.0, 1000.0, 3150.0, 8000.0}, 0.05);
    QTRY_VERIFY(analyser.playing());
    const QImage lit = view.grabWindow();
    QCOMPARE(lit.isNull(), false);
    if (const QString shots = qEnvironmentVariable("RECURVE_SHOTS"); !shots.isEmpty())
        lit.save(shots + "/bars.png");
}

void WindowTests::seatFollowsTheSliders() {
    const QTemporaryDir folder;
    Measurer measurer(nullptr, folder.filePath("room.json"));
    Backend backend;
    backend.resetFlat();
    backend.setSide("both");
    Theme theme;
    QQuickView view;
    view.rootContext()->setContextProperty("measurer", &measurer);
    view.rootContext()->setContextProperty("backend", &backend);
    view.rootContext()->setContextProperty("theme", &theme);
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.resize(1000, 230);
    view.setInitialProperties({{"playing", true}, {"side", "both"}});
    view.setSource(QUrl("qrc:/RoomCurve.qml"));
    QVERIFY(view.errors().isEmpty());
    view.show();
    const auto picture = [&] { QTest::qWait(150); return view.grabWindow(); };
    const QImage empty = picture();
    measurer.addPosition(PretendRoom{true, 0}.measure(), PretendRoom{true, 0}.measure(1.2));
    const QImage room = picture();
    QVERIFY(room != empty);

    // A slider moves what is predicted, by as much as it says.
    backend.setBass(5.0);
    QCOMPARE(backend.change().size(), measurer.seat().value("both").toList().size());
    QVERIFY(std::abs(backend.change()[24].toDouble() - 5.0) < 0.3); // 40 Hz
    const QImage bass = picture();
    QVERIFY(bass != room);
    // The preamp only makes it quieter, which is not a matter of tone.
    const double preamp = backend.preamp();
    backend.setPreamp(-6.0);
    QVERIFY(std::abs(backend.change()[24].toDouble() - 5.0) < 0.3);
    // Bypassed, the room is all there is.
    backend.setBypass(true);
    QCOMPARE(backend.change()[24].toDouble(), 0.0);
    QVERIFY(picture() != bass);
    backend.setBypass(false);
    if (const QString shots = qEnvironmentVariable("RECURVE_SHOTS"); !shots.isEmpty())
        picture().save(shots + "/seat.png");
    // As it was, for the next one.
    backend.setPreamp(preamp);
    backend.setBass(0.0);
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

void WindowTests::speakersCanDiffer() {
    Backend backend;
    backend.resetFlat();
    QCOMPARE(backend.side(), QString("both"));
    backend.setBand(0, "enabled", true);
    backend.setBand(0, "freq", 100.0);
    backend.setBand(0, "gain", -4.0);
    QVERIFY(backend.otherCurve().isEmpty());

    // Splitting starts both from what they shared.
    backend.setSide("right");
    QVERIFY(backend.split());
    QVERIFY(std::abs(backend.responseAt(100) + 4.0) < 0.1);
    backend.setBand(0, "gain", -10.0);
    backend.setSide("left");
    QVERIFY(std::abs(backend.responseAt(100) + 4.0) < 0.1);
    QCOMPARE(backend.otherCurve().size(), 240);

    // Tone goes to both; the peak is the higher of the two.
    backend.setTreble(3.0);
    backend.setSide("right");
    QCOMPARE(backend.treble(), 3.0);
    backend.setBand(1, "enabled", true);
    backend.setBand(1, "gain", 9.0);
    backend.setSide("left");
    QVERIFY(backend.peakDb() > 8.5);

    // Joining keeps the shown side, and splitting again finds the other.
    backend.setSide("both");
    QVERIFY(std::abs(backend.responseAt(100) + 4.0) < 0.1);
    backend.setSide("right");
    QVERIFY(backend.responseAt(100) < -8.0);

    // Saved and loaded with their difference, whichever side was shown.
    QVERIFY(backend.savePreset("Two sides"));
    backend.resetFlat();
    QCOMPARE(backend.side(), QString("both"));
    QVERIFY(backend.loadPreset("Two sides"));
    QCOMPARE(backend.side(), QString("left"));
    QVERIFY(std::abs(backend.responseAt(100) + 4.0) < 0.1);
    backend.setSide("right");
    QVERIFY(backend.responseAt(100) < -8.0);

    // A preset without a right side joins them.
    QVERIFY(backend.loadPreset("REW Harman 13 Sep"));
    QCOMPARE(backend.side(), QString("both"));
}

void WindowTests::toneSparesBandsSwitchedOff() {
    Backend backend;
    backend.resetFlat();
    backend.setBand(0, "enabled", true);
    backend.setBand(0, "freq", 40.0);
    backend.setBand(0, "gain", 6.0);
    const double own = backend.responseAt(40);
    backend.setBand(0, "enabled", false);
    backend.setBass(2.0);
    QCOMPARE(backend.bass(), 2.0);
    // Off, but not thrown away: it comes back as it was.
    backend.setBand(0, "enabled", true);
    QCOMPARE(backend.bass(), 2.0);
    QVERIFY(own > 5.0);
    QVERIFY(std::abs(backend.responseAt(40) - own - 2.0) < 0.3);
    backend.setBass(0.0);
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
#ifdef Q_OS_WIN
    // Those variables mean nothing here; this keeps off the real settings.
    QStandardPaths::setTestModeEnabled(true);
#endif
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
