QT += testlib core network
QT -= gui
CONFIG += console testcase c++17
CONFIG -= app_bundle
TEMPLATE = app
TARGET = testMcp

INCLUDEPATH += ../../../src/Core
SOURCES += testMcp.cpp ../../../src/Core/McpAccess.cpp
HEADERS += ../../../src/Core/McpAccess.h ../../../src/Core/McpKeys.h
