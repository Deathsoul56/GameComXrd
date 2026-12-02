#include "RomInfo.h"

QString sizeText(qint64 bytes)
{
    const qint64 bits = bytes * 8;
    if (bits >= 1024 * 1024)
        return QString("%1Mbits").arg(bits / (1024 * 1024));
    return QString("%1Kbits").arg(bits / 1024);
}

QString startMessage(const StartInfo& info)
{
    QString text = QString("\"%1\"\nGame.com: %2, NVRAM: %3").arg(info.title, info.size, info.sram);
    if (!info.layout.isEmpty())
        text += ", " + info.layout;
    if (info.hasCrc)
        text += QString("\nCRC32: %1").arg(info.crc, 8, 16, QLatin1Char('0'));
    return text;
}
