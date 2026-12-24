# The whole app apart from its main(), on Windows.
include(../recurve.pro)

QT += testlib
CONFIG += testcase console
TARGET = windows_tests
RC_ICONS =

SOURCES -= $$clean_path($$PWD/../src/main.cpp)
SOURCES += windows_tests.cpp
