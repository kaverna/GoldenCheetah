QT += testlib core network
QT -= gui
CONFIG += console testcase c++17
CONFIG -= app_bundle
TEMPLATE = app
TARGET = testMcp

HTPATH = ../../../contrib/httpserver
INCLUDEPATH += ../../../src/Core $$HTPATH
DEPENDPATH += $$HTPATH

HEADERS += \
    ../../../src/Core/McpAccess.h \
    ../../../src/Core/McpKeys.h \
    ../../../src/Core/McpService.h \
    $$HTPATH/httpglobal.h \
    $$HTPATH/httplistener.h \
    $$HTPATH/httpconnectionhandler.h \
    $$HTPATH/httpconnectionhandlerpool.h \
    $$HTPATH/httprequest.h \
    $$HTPATH/httpresponse.h \
    $$HTPATH/httpcookie.h \
    $$HTPATH/httprequesthandler.h

SOURCES += \
    testMcp.cpp \
    ../../../src/Core/McpAccess.cpp \
    ../../../src/Core/McpService.cpp \
    $$HTPATH/httpglobal.cpp \
    $$HTPATH/httplistener.cpp \
    $$HTPATH/httpconnectionhandler.cpp \
    $$HTPATH/httpconnectionhandlerpool.cpp \
    $$HTPATH/httprequest.cpp \
    $$HTPATH/httpresponse.cpp \
    $$HTPATH/httpcookie.cpp \
    $$HTPATH/httprequesthandler.cpp
