QT += core gui testlib

CONFIG += c++17 testcase console link_pkgconfig
PKGCONFIG += libpipewire-0.3
TARGET = sweep_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += simulated_pipewire.h ../src/band.h ../src/dsp.h ../src/recorder.h ../src/sweep.h
SOURCES += sweep_tests.cpp ../src/dsp.cpp ../src/recorder.cpp ../src/linux/recorder_linux.cpp ../src/sweep.cpp
