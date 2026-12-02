#pragma once

#include <QString>

// The text shown when a game starts (Options > General > Show game info): the name, then what the cartridge is and how
// big, then its CRC32.
struct StartInfo {
    QString title; // the name in the cartridge's header, or the file name
    QString size; // sizeText()
    QString sram; // "8KB" or "none"
    QString layout; // how the dump is laid out
    bool hasCrc = false;
    quint32 crc = 0;
};

// "512Kbits", "16Mbits"; the unit chips of the console are sold by bits.
QString sizeText(qint64 bytes);
QString startMessage(const StartInfo& info);
