QT += core gui qml quick quickcontrols2 network

CONFIG += c++17 release

TARGET = recurve
TEMPLATE = app

HEADERS += \
    $$PWD/src/analyser.h \
    $$PWD/src/analysis.h \
    $$PWD/src/backend.h \
    $$PWD/src/band.h \
    $$PWD/src/correction.h \
    $$PWD/src/devices.h \
    $$PWD/src/dsp.h \
    $$PWD/src/engine.h \
    $$PWD/src/filepicker.h \
    $$PWD/src/measurer.h \
    $$PWD/src/presets.h \
    $$PWD/src/recorder.h \
    $$PWD/src/recorder_run.h \
    $$PWD/src/rew.h \
    $$PWD/src/rewapi.h \
    $$PWD/src/rewsession.h \
    $$PWD/src/room.h \
    $$PWD/src/sweep.h \
    $$PWD/src/theme.h \
    $$PWD/src/timing.h \
    $$PWD/src/translator.h

SOURCES += \
    $$PWD/src/main.cpp \
    $$PWD/src/analyser.cpp \
    $$PWD/src/analysis.cpp \
    $$PWD/src/backend.cpp \
    $$PWD/src/correction.cpp \
    $$PWD/src/dsp.cpp \
    $$PWD/src/measurer.cpp \
    $$PWD/src/presets.cpp \
    $$PWD/src/recorder.cpp \
    $$PWD/src/rew.cpp \
    $$PWD/src/rewapi.cpp \
    $$PWD/src/rewsession.cpp \
    $$PWD/src/room.cpp \
    $$PWD/src/sweep.cpp \
    $$PWD/src/theme.cpp \
    $$PWD/src/timing.cpp \
    $$PWD/src/translator.cpp

INCLUDEPATH += $$PWD/src

include(src/platform.pri)

RESOURCES += $$PWD/src/resources.qrc
