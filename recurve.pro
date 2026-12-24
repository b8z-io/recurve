QT += core gui qml quick quickcontrols2 dbus network

CONFIG += c++17 release link_pkgconfig
PKGCONFIG += libpipewire-0.3

TARGET = recurve
TEMPLATE = app

HEADERS += \
    $$PWD/src/backend.h \
    $$PWD/src/band.h \
    $$PWD/src/correction.h \
    $$PWD/src/dsp.h \
    $$PWD/src/engine.h \
    $$PWD/src/filepicker.h \
    $$PWD/src/measurer.h \
    $$PWD/src/presets.h \
    $$PWD/src/recorder.h \
    $$PWD/src/rew.h \
    $$PWD/src/rewapi.h \
    $$PWD/src/rewsession.h \
    $$PWD/src/sweep.h \
    $$PWD/src/theme.h \
    $$PWD/src/translator.h

SOURCES += \
    $$PWD/src/main.cpp \
    $$PWD/src/backend.cpp \
    $$PWD/src/correction.cpp \
    $$PWD/src/dsp.cpp \
    $$PWD/src/engine.cpp \
    $$PWD/src/filepicker.cpp \
    $$PWD/src/measurer.cpp \
    $$PWD/src/presets.cpp \
    $$PWD/src/recorder.cpp \
    $$PWD/src/rew.cpp \
    $$PWD/src/rewapi.cpp \
    $$PWD/src/rewsession.cpp \
    $$PWD/src/sweep.cpp \
    $$PWD/src/theme.cpp \
    $$PWD/src/translator.cpp

RESOURCES += $$PWD/src/resources.qrc
