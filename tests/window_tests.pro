# The whole app apart from its main().
include(../recurve.pro)

QT += testlib
CONFIG += testcase console
TARGET = window_tests

SOURCES -= $$clean_path($$PWD/../src/main.cpp)
SOURCES += window_tests.cpp
INCLUDEPATH += $$PWD/../src
