QT += core gui network testlib

CONFIG += c++17 testcase console
TARGET = rew_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += ../src/band.h ../src/dsp.h ../src/rew.h ../src/rewapi.h ../src/rewsession.h
SOURCES += rew_tests.cpp ../src/dsp.cpp ../src/rew.cpp ../src/rewapi.cpp ../src/rewsession.cpp
