QT = core
CONFIG += c++17 cmdline
INCLUDEPATH += ../../Telegram/SourceFiles
SOURCES += main.cpp ../../Telegram/SourceFiles/calgram/calgram_signature.cpp
HEADERS += ../../Telegram/SourceFiles/calgram/calgram_signature.h
LIBS += -lcrypto
