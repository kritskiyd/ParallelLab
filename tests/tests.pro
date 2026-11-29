QT += core gui widgets svg sql concurrent testlib
CONFIG += c++20 testcase console warn_on
CONFIG -= app_bundle
TEMPLATE = app
TARGET = ParallelLabTests
INCLUDEPATH += $$PWD/../src
MOC_DIR = $$OUT_PWD/.moc
OBJECTS_DIR = $$OUT_PWD/.obj
RCC_DIR = $$OUT_PWD/.rcc
DESTDIR = $$OUT_PWD/bin
include($$PWD/../src/core.pri)
include($$PWD/../src/ui/ui.pri)
SOURCES += $$PWD/tst_ParallelLab.cpp $$PWD/../src/app/Application.cpp
HEADERS += $$PWD/../src/app/Application.h
RESOURCES += $$PWD/../resources/resources.qrc $$PWD/fixtures.qrc
