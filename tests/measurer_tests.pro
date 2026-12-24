QT += core gui testlib

CONFIG += c++17 object_parallel_to_source testcase console link_pkgconfig
PKGCONFIG += libpipewire-0.3
TARGET = measurer_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += simulated_pipewire.h ../src/band.h ../src/correction.h ../src/dsp.h ../src/measurer.h ../src/recorder.h ../src/rew.h ../src/rewapi.h ../src/sweep.h
SOURCES += measurer_tests.cpp ../src/correction.cpp ../src/dsp.cpp ../src/measurer.cpp ../src/recorder.cpp ../src/linux/recorder.cpp ../src/linux/devices.cpp ../src/rew.cpp ../src/rewapi.cpp ../src/sweep.cpp
