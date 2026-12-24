# The whole app apart from its main().
include(../recurve.pro)

QT += testlib
CONFIG += testcase console
TARGET = engine_tests

SOURCES -= $$clean_path($$PWD/../src/main.cpp)
HEADERS += simulated_pipewire.h
SOURCES += engine_tests.cpp
INCLUDEPATH += $$PWD/../src
