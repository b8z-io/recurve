# The half of the app that talks to the system it runs on.
win32 {
    HEADERS += $$PWD/apoconfig.h
    SOURCES += \
        $$PWD/apoconfig.cpp \
        $$PWD/windows/backend_windows.cpp \
        $$PWD/windows/devices.cpp \
        $$PWD/windows/engine.cpp \
        $$PWD/windows/filepicker.cpp \
        $$PWD/windows/recorder_windows.cpp \
        $$PWD/windows/tap_windows.cpp
    LIBS += -lole32 -lshell32 -lavrt -luuid -lpropsys
    RC_ICONS = $$PWD/windows/recurve.ico
    VERSION = 0.13.0
} else {
    QT += dbus
    CONFIG += link_pkgconfig
    PKGCONFIG += libpipewire-0.3
    SOURCES += \
        $$PWD/linux/backend_linux.cpp \
        $$PWD/linux/devices.cpp \
        $$PWD/linux/engine.cpp \
        $$PWD/linux/filepicker.cpp \
        $$PWD/linux/recorder_linux.cpp \
        $$PWD/linux/tap_linux.cpp
}
