QT += core gui qml quick quickcontrols2 dbus

CONFIG += c++17 release link_pkgconfig
PKGCONFIG += libpipewire-0.3

TARGET = eqomarchy
TEMPLATE = app

HEADERS += \
    src/backend.h \
    src/band.h \
    src/dsp.h \
    src/engine.h \
    src/filepicker.h \
    src/presets.h \
    src/rew.h \
    src/theme.h \
    src/translator.h

SOURCES += \
    src/main.cpp \
    src/backend.cpp \
    src/dsp.cpp \
    src/engine.cpp \
    src/filepicker.cpp \
    src/presets.cpp \
    src/rew.cpp \
    src/theme.cpp \
    src/translator.cpp

RESOURCES += src/resources.qrc
