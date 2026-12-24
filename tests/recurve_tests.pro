QT += core gui dbus testlib

CONFIG += c++17 testcase console
TARGET = recurve_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += ../src/band.h ../src/dsp.h ../src/rew.h ../src/presets.h ../src/filepicker.h
SOURCES += recurve_tests.cpp ../src/dsp.cpp ../src/rew.cpp ../src/presets.cpp ../src/linux/filepicker.cpp ../src/apoconfig.cpp
