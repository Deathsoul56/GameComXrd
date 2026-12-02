#include "ModemBridge.h"

#include <QMetaObject>

ModemBridge::ModemBridge(QObject* parent)
    : QObject(parent)
{
    m_modem.setLink(this);
}

ModemBridge::~ModemBridge()
{
    delete m_socket;
}

bool ModemBridge::parseEntry(const QString& line, QString* number, QString* host, quint16* port)
{
    const int equals = line.indexOf('=');
    if (equals <= 0)
        return false;
    QString digits;
    for (const QChar c : line.left(equals)) {
        if (c.isDigit() || c == '*' || c == '#')
            digits.append(c);
    }
    QString address = line.mid(equals + 1).trimmed();
    const int colon = address.lastIndexOf(':');
    bool ok = colon > 0;
    const int value = ok ? address.mid(colon + 1).toInt(&ok) : 0;
    if (digits.isEmpty() || !ok || value < 1 || value > 65535)
        return false;
    const QString name = address.left(colon).trimmed();
    if (name.isEmpty())
        return false;
    if (number)
        *number = digits;
    if (host)
        *host = name;
    if (port)
        *port = static_cast<quint16>(value);
    return true;
}

QStringList ModemBridge::setPhoneBook(const QStringList& lines)
{
    QStringList rejected;
    std::map<QString, std::pair<QString, quint16>> book;
    for (const QString& raw : lines) {
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith('#') || line.startsWith(';'))
            continue;
        QString number, host;
        quint16 port = 0;
        if (parseEntry(line, &number, &host, &port))
            book[number] = {host, port};
        else
            rejected << line;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    m_book = std::move(book);
    return rejected;
}

void ModemBridge::setBaud(int baud)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_modem.setBaud(baud);
}

void ModemBridge::attach(gamecom::Core& core)
{
    core.serial().setReceiver([this](std::uint8_t byte) { fromConsole(byte); });
}

void ModemBridge::detach(gamecom::Core& core)
{
    core.serial().setReceiver({});
}

void ModemBridge::fromConsole(std::uint8_t byte)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_modem.fromConsole(byte);
}

void ModemBridge::pump(gamecom::Core& core, double seconds)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_modem.advance(seconds);
    m_modem.setDtr(core.serialDtr());
    auto& out = m_modem.output();
    while (!out.empty()) {
        core.serial().send(out.front());
        out.pop_front();
    }
}

bool ModemBridge::online() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_modem.online();
}

// The three below are called by the modem, with the mutex held, on the emulation thread.
bool ModemBridge::dial(const std::string& number)
{
    const auto entry = m_book.find(QString::fromStdString(number));
    if (entry == m_book.end()) {
        QMetaObject::invokeMethod(this, [this, number] { emit status(QString("No phone book entry for %1").arg(QString::fromStdString(number))); },
                                  Qt::QueuedConnection);
        return false;
    }
    const QString host = entry->second.first;
    const quint16 port = entry->second.second;
    QMetaObject::invokeMethod(this, [this, host, port] { openCall(host, port); }, Qt::QueuedConnection);
    return true;
}

void ModemBridge::write(const std::uint8_t* data, std::size_t size)
{
    const QByteArray bytes(reinterpret_cast<const char*>(data), static_cast<qsizetype>(size));
    QMetaObject::invokeMethod(this, [this, bytes] {
        if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState)
            m_socket->write(bytes);
    }, Qt::QueuedConnection);
}

void ModemBridge::hangup()
{
    QMetaObject::invokeMethod(this, [this] { closeCall(); }, Qt::QueuedConnection);
}

void ModemBridge::closeCall()
{
    ++m_call;  // whatever the old socket still reports is not about the current call
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
}

void ModemBridge::openCall(const QString& host, quint16 port)
{
    closeCall();
    const quint64 call = m_call;
    auto* socket = new QTcpSocket(this);
    m_socket = socket;

    connect(socket, &QTcpSocket::connected, this, [this, call, host, port] {
        if (call != m_call)
            return;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_modem.connected();
        }
        emit status(QString("Connected to %1:%2").arg(host).arg(port));
    });
    connect(socket, &QTcpSocket::readyRead, this, [this, call, socket] {
        if (call != m_call)
            return;
        const QByteArray data = socket->readAll();
        std::lock_guard<std::mutex> lock(m_mutex);
        m_modem.fromNetwork(reinterpret_cast<const std::uint8_t*>(data.constData()), static_cast<std::size_t>(data.size()));
    });
    connect(socket, &QTcpSocket::disconnected, this, [this, call] {
        if (call != m_call)
            return;
        std::lock_guard<std::mutex> lock(m_mutex);
        m_modem.carrierLost();
    });
    connect(socket, &QTcpSocket::errorOccurred, this, [this, call, socket, host, port] {
        if (call != m_call)
            return;
        emit status(QString("Could not reach %1:%2 (%3)").arg(host).arg(port).arg(socket->errorString()));
        std::lock_guard<std::mutex> lock(m_mutex);
        m_modem.carrierLost();
    });
    socket->connectToHost(host, port);
}
