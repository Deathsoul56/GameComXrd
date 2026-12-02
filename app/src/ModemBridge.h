#pragma once

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTcpSocket>
#include <cstdint>
#include <map>
#include <mutex>
#include <utility>

#include "GameComCore.h"
#include "Serial.h"

// The network side of the console's virtual modem: numbers the cartridge dials are looked up in a phone book
// ("5551234=host:port") and a TCP connection to that address is the call.
//
// The modem and the console's serial line live on the emulation thread; the sockets on the thread that created this
// object. Everything that crosses between them goes through the mutex or a queued call.
class ModemBridge : public QObject, public gamecom::ModemLink {
    Q_OBJECT
public:
    explicit ModemBridge(QObject* parent = nullptr);
    ~ModemBridge() override;

    // One entry per line, "number=host:port" (the number's punctuation is ignored). Returns the lines that were
    // not understood.
    QStringList setPhoneBook(const QStringList& lines);
    static bool parseEntry(const QString& line, QString* number, QString* host, quint16* port);
    void setBaud(int baud);

    // Connects the modem to the console's serial pins; the console's bytes then reach the modem.
    void attach(gamecom::Core& core);
    void detach(gamecom::Core& core);
    // Between frames: time passes for the modem, DTR is read, and what the modem has to say goes to the console.
    void pump(gamecom::Core& core, double seconds);
    // A byte from the console (called from the serial receiver; public for tests).
    void fromConsole(std::uint8_t byte);

    bool online() const;

    bool dial(const std::string& number) override;
    void write(const std::uint8_t* data, std::size_t size) override;
    void hangup() override;

signals:
    // A line to show the user ("Connected to ...", "Could not reach ...").
    void status(const QString& message);

private:
    void openCall(const QString& host, quint16 port);
    void closeCall();

    mutable std::mutex m_mutex;
    gamecom::HayesModem m_modem;
    std::map<QString, std::pair<QString, quint16>> m_book;
    QPointer<QTcpSocket> m_socket;  // GUI-thread object
    quint64 m_call = 0;             // identifies the call a socket signal belongs to
};
