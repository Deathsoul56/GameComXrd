// The console's serial port, as the Internet cartridges use it: a bit-level 8N1 line and a Hayes-style modem
// behind it. Neither knows about the emulated machine or about sockets; the frontend supplies the network side.
#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace gamecom {

// 8N1 on the console's TXD/RXD pins, sampled once per model tick.
class SerialLine {
public:
    // How many model ticks one bit lasts (clock / baud).
    void setTicksPerBit(double ticks) { m_ticksPerBit = ticks; }
    double ticksPerBit() const { return m_ticksPerBit; }

    // Called every tick with the level the console drives on TXD.
    void tick(bool txd);
    // The level to drive on the console's RXD this tick.
    bool rxd() const { return m_rxd; }

    // Bytes to send to the console, and the callback for those it sends.
    void send(std::uint8_t byte) { m_toConsole.push_back(byte); }
    bool sending() const { return !m_toConsole.empty() || m_txBitsLeft > 0; }
    void setReceiver(std::function<void(std::uint8_t)> receiver) { m_receiver = std::move(receiver); }
    void reset();

private:
    double m_ticksPerBit = 1920.0;  // 9600 baud, as the console's UART counts it

    // Console -> host.
    bool m_prevTxd = true;
    bool m_receiving = false;
    double m_rxCountdown = 0;
    int m_rxBit = 0;
    std::uint8_t m_rxShift = 0;
    std::function<void(std::uint8_t)> m_receiver;

    // Host -> console.
    std::deque<std::uint8_t> m_toConsole;
    bool m_rxd = true;
    int m_txBitsLeft = 0;  // start bit, 8 data bits, stop bit
    int m_txIndex = 0;
    std::uint16_t m_txFrame = 0;
    double m_txCountdown = 0;
};

// What the modem reaches the network through. The frontend implements it with a socket.
class ModemLink {
public:
    virtual ~ModemLink() = default;
    // Starts a call to a dialled number; false when there is nowhere to call. The answer is reported to the
    // modem with connected() or carrierLost().
    virtual bool dial(const std::string& number) = 0;
    virtual void write(const std::uint8_t* data, std::size_t size) = 0;
    virtual void hangup() = 0;
};

// A small Hayes modem: command mode (AT...), the data mode of a connected call, the +++ escape.
class HayesModem {
public:
    explicit HayesModem(ModemLink* link = nullptr) : m_link(link) {}
    void setLink(ModemLink* link) { m_link = link; }
    void setBaud(int baud) { m_baud = baud; }

    // A byte the console sent.
    void fromConsole(std::uint8_t byte);
    // Data coming from the far end of a call.
    void fromNetwork(const std::uint8_t* data, std::size_t size);
    // The call that was being dialled has been answered.
    void connected();
    // The call was ended by the far end (or never came through).
    void carrierLost();
    // Time passes (the +++ escape needs a quiet second on either side).
    void advance(double seconds);
    // DTR dropping hangs up.
    void setDtr(bool on);
    // An incoming call rings, for hosts that listen.
    void ring();

    bool online() const { return m_online; }
    bool carrier() const { return m_carrier; }
    // Bytes for the console to read.
    std::deque<std::uint8_t>& output() { return m_output; }

private:
    void line(const std::string& command);
    void execute(const std::string& command);
    void respond(const char* verbose, int code);
    void put(const std::string& text);
    void hangup();

    ModemLink* m_link = nullptr;
    int m_baud = 9600;
    std::string m_line;
    std::deque<std::uint8_t> m_output;

    bool m_echo = true;
    bool m_verbose = true;
    bool m_quiet = false;
    bool m_carrier = false;
    bool m_online = false;     // in data mode
    bool m_dialling = false;
    bool m_dtr = true;
    int m_autoAnswer = 0;
    int m_pluses = 0;
    double m_sinceByte = 10.0;  // seconds since the console last sent anything
};

}  // namespace gamecom
