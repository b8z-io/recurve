QT += core gui testlib

CONFIG += c++17 testcase console
TARGET = eqomarchy_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += ../src/band.h ../src/dsp.h ../src/rew.h ../src/presets.h
SOURCES += eqomarchy_tests.cpp ../src/dsp.cpp ../src/rew.cpp ../src/presets.cpp
