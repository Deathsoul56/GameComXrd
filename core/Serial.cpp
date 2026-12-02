#include "Serial.h"

#include <algorithm>
#include <cctype>

namespace gamecom {

// ------------------------------------------------------------------ SerialLine

void SerialLine::reset() {
    m_prevTxd = true;
    m_receiving = false;
    m_toConsole.clear();
    m_rxd = true;
    m_txBitsLeft = 0;
}

void SerialLine::tick(bool txd) {
    // Console -> host: a falling edge starts a frame; its bits are sampled in the middle of each bit time.
    if (!m_receiving) {
        if (m_prevTxd && !txd) {
            m_receiving = true;
            m_rxBit = 0;
            m_rxShift = 0;
            m_rxCountdown = 1.5 * m_ticksPerBit;
        }
    } else {
        m_rxCountdown -= 1.0;
        if (m_rxCountdown <= 0.0) {
            if (m_rxBit < 8) {
                if (txd) m_rxShift = static_cast<std::uint8_t>(m_rxShift | (1u << m_rxBit));
                ++m_rxBit;
                m_rxCountdown += m_ticksPerBit;
            } else {
                m_receiving = false;
                if (txd && m_receiver) m_receiver(m_rxShift);  // a frame without its stop bit is line noise
            }
        }
    }
    m_prevTxd = txd;

    // Host -> console: start bit, eight data bits, least significant first, stop bit.
    if (m_txBitsLeft == 0) {
        if (!m_toConsole.empty()) {
            const std::uint8_t byte = m_toConsole.front();
            m_toConsole.pop_front();
            m_txFrame = static_cast<std::uint16_t>((1u << 9) | (static_cast<unsigned>(byte) << 1));
            m_txBitsLeft = 10;
            m_txIndex = 0;
            m_txCountdown = m_ticksPerBit;
            m_rxd = (m_txFrame & 1u) != 0;
        }
    } else {
        m_txCountdown -= 1.0;
        if (m_txCountdown <= 0.0) {
            ++m_txIndex;
            if (--m_txBitsLeft == 0) {
                m_rxd = true;
            } else {
                m_rxd = ((m_txFrame >> m_txIndex) & 1u) != 0;
                m_txCountdown += m_ticksPerBit;
            }
        }
    }
}

// ------------------------------------------------------------------ HayesModem

namespace {

std::string upper(std::string text) {
    for (char& c : text) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return text;
}

}  // namespace

void HayesModem::put(const std::string& text) {
    for (char c : text) m_output.push_back(static_cast<std::uint8_t>(c));
}

void HayesModem::respond(const char* verbose, int code) {
    if (m_quiet) return;
    if (m_verbose) {
        put("\r\n");
        put(verbose);
        put("\r\n");
    } else {
        put(std::to_string(code));
        put("\r");
    }
}

void HayesModem::hangup() {
    if ((m_carrier || m_dialling) && m_link) m_link->hangup();
    m_carrier = false;
    m_online = false;
    m_dialling = false;
}

void HayesModem::fromConsole(std::uint8_t byte) {
    const double silence = m_sinceByte;
    m_sinceByte = 0.0;

    if (m_online) {
        // The escape is three pluses with a quiet second before them (and after, checked in advance()).
        if (byte == '+' && (m_pluses > 0 || silence >= 1.0)) {
            ++m_pluses;
        } else {
            m_pluses = 0;
        }
        if (m_link) m_link->write(&byte, 1);
        return;
    }

    if (m_echo) m_output.push_back(byte);
    if (byte == '\r') {
        const std::string command = m_line;
        m_line.clear();
        line(command);
    } else if (byte == 8 || byte == 127) {
        if (!m_line.empty()) m_line.pop_back();
    } else if (byte != '\n' && m_line.size() < 255) {
        m_line.push_back(static_cast<char>(byte));
    }
}

void HayesModem::advance(double seconds) {
    m_sinceByte += seconds;
    if (m_online && m_pluses >= 3 && m_sinceByte >= 1.0) {
        m_pluses = 0;
        m_online = false;
        respond("OK", 0);
    }
}

void HayesModem::setDtr(bool on) {
    if (m_dtr && !on && (m_carrier || m_dialling)) {
        hangup();
        respond("OK", 0);
    }
    m_dtr = on;
}

void HayesModem::fromNetwork(const std::uint8_t* data, std::size_t size) {
    if (!m_online) return;
    m_output.insert(m_output.end(), data, data + size);
}

void HayesModem::connected() {
    if (!m_dialling) return;
    m_dialling = false;
    m_carrier = true;
    m_online = true;
    if (m_verbose) {
        respond(("CONNECT " + std::to_string(m_baud)).c_str(), 1);
    } else {
        respond("", 1);
    }
}

void HayesModem::carrierLost() {
    const bool had = m_carrier || m_dialling;
    m_carrier = false;
    m_online = false;
    m_dialling = false;
    m_pluses = 0;
    if (had) respond("NO CARRIER", 3);
}

void HayesModem::ring() {
    respond("RING", 2);
    if (m_autoAnswer > 0 && !m_carrier) {
        m_carrier = true;
        m_online = true;
        respond(("CONNECT " + std::to_string(m_baud)).c_str(), 1);
    }
}

void HayesModem::line(const std::string& raw) {
    std::string command = upper(raw);
    command.erase(std::remove_if(command.begin(), command.end(), [](char c) { return c == ' '; }), command.end());
    if (command.empty()) return;
    if (command.rfind("AT", 0) != 0) {
        respond("ERROR", 4);
        return;
    }
    execute(command.substr(2));
}

void HayesModem::execute(const std::string& s) {
    std::size_t i = 0;
    const auto number = [&]() {
        int value = 0;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) value = value * 10 + (s[i++] - '0');
        return value;
    };

    while (i < s.size()) {
        const char c = s[i++];
        switch (c) {
            case 'E': m_echo = number() != 0; break;
            case 'V': m_verbose = number() != 0; break;
            case 'Q': m_quiet = number() != 0; break;
            case 'Z':
                number();
                hangup();
                m_echo = true;
                m_verbose = true;
                m_quiet = false;
                m_autoAnswer = 0;
                break;
            case 'H': number(); hangup(); break;
            case 'O':
                number();
                if (!m_carrier) {
                    respond("NO CARRIER", 3);
                    return;
                }
                m_online = true;
                return;
            case 'A':
                respond("NO CARRIER", 3);  // nobody is calling
                return;
            case 'D': {
                std::string dialled;
                // The digits are the number; the dial modifiers (T, P, W, commas, punctuation) are not.
                for (; i < s.size(); ++i) {
                    const char d = s[i];
                    if (std::isdigit(static_cast<unsigned char>(d)) || d == '*' || d == '#') dialled.push_back(d);
                }
                hangup();
                if (m_link && m_link->dial(dialled)) {
                    m_dialling = true;  // the answer comes when the link reports it
                } else {
                    respond("NO CARRIER", 3);
                }
                return;
            }
            case 'S': {
                const int reg = number();
                if (i < s.size() && s[i] == '=') {
                    ++i;
                    const int value = number();
                    if (reg == 0) m_autoAnswer = value;
                } else if (i < s.size() && s[i] == '?') {
                    ++i;
                }
                break;
            }
            case 'I': {
                const int which = number();
                if (which == 3 || which == 0) put("\r\nGameComXrd virtual modem\r\n");
                break;
            }
            case '&':
                if (i < s.size()) ++i;
                number();
                break;
            case '+':
                i = s.size();  // extended commands are accepted and ignored
                break;
            default:
                number();
                break;
        }
    }
    respond("OK", 0);
}

}  // namespace gamecom
