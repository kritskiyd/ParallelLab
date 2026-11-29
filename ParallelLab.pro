QT += core gui widgets svg sql concurrent
!versionAtLeast(QT_VERSION, 6.8.0): error("Qt 6.8 or newer is required")
CONFIG += c++20 warn_on
TEMPLATE = app
TARGET = ParallelLab
INCLUDEPATH += $$PWD/src
MOC_DIR = $$OUT_PWD/.moc
OBJECTS_DIR = $$OUT_PWD/.obj
RCC_DIR = $$OUT_PWD/.rcc
UI_DIR = $$OUT_PWD/.ui
DESTDIR = $$OUT_PWD/bin
win32: DEFINES += PARALLELLAB_WINDOWS
unix:!macx: DEFINES += PARALLELLAB_LINUX
include($$PWD/src/core.pri)
include($$PWD/src/ui/ui.pri)
SOURCES += $$PWD/src/main.cpp $$PWD/src/app/Application.cpp
HEADERS += $$PWD/src/app/Application.h
RESOURCES += $$PWD/resources/resources.qrc
