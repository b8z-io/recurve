QT += core gui testlib

CONFIG += c++17 testcase console
TARGET = correction_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += ../src/band.h ../src/correction.h ../src/dsp.h ../src/rew.h ../src/rewapi.h ../src/room.h ../src/sweep.h ../src/timing.h
SOURCES += correction_tests.cpp ../src/correction.cpp ../src/dsp.cpp ../src/rew.cpp ../src/rewapi.cpp ../src/room.cpp ../src/sweep.cpp ../src/timing.cpp
