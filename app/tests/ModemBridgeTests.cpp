#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest>

#include "GameComCore.h"
#include "ModemBridge.h"

namespace {

// What the console would read from the modem so far.
std::string readConsoleSide(ModemBridge& bridge, gamecom::Core& core)
{
    bridge.pump(core, 0.0);
    return {};
}

void type(ModemBridge& bridge, const QByteArray& text)
{
    for (char c : text)
        bridge.fromConsole(static_cast<std::uint8_t>(c));
}

// Runs the serial line until everything queued for the console has been clocked out and decodes it.
QByteArray clockOut(gamecom::Core& core)
{
    gamecom::SerialLine receiver;
    QByteArray got;
    receiver.setTicksPerBit(core.serial().ticksPerBit());
    receiver.setReceiver([&](std::uint8_t b) { got.append(static_cast<char>(b)); });
    for (int i = 0; i < 20'000'000 && core.serial().sending(); ++i) {
        core.serial().tick(true);
        receiver.tick(core.serial().rxd());
    }
    for (int i = 0; i < 40000; ++i) {  // the last frame's stop bit
        core.serial().tick(true);
        receiver.tick(core.serial().rxd());
    }
    return got;
}

}

class ModemBridgeTests : public QObject {
    Q_OBJECT

private slots:
    void phoneBookEntries()
    {
        QString number, host;
        quint16 port = 0;
        QVERIFY(ModemBridge::parseEntry("2223334444=192.168.1.100:23", &number, &host, &port));
        QCOMPARE(number, QString("2223334444"));
        QCOMPARE(host, QString("192.168.1.100"));
        QCOMPARE(port, quint16(23));
        QVERIFY(ModemBridge::parseEntry("(555) 123-4567 = bbs.example.org:2323", &number, &host, &port));
        QCOMPARE(number, QString("5551234567"));
        QCOMPARE(host, QString("bbs.example.org"));
        QCOMPARE(port, quint16(2323));

        QVERIFY(!ModemBridge::parseEntry("no equals sign", nullptr, nullptr, nullptr));
        QVERIFY(!ModemBridge::parseEntry("=host:23", nullptr, nullptr, nullptr));
        QVERIFY(!ModemBridge::parseEntry("123=host", nullptr, nullptr, nullptr));
        QVERIFY(!ModemBridge::parseEntry("123=host:0", nullptr, nullptr, nullptr));
        QVERIFY(!ModemBridge::parseEntry("123=host:70000", nullptr, nullptr, nullptr));
        QVERIFY(!ModemBridge::parseEntry("123=:23", nullptr, nullptr, nullptr));
        QVERIFY(!ModemBridge::parseEntry("abc=host:23", nullptr, nullptr, nullptr));

        ModemBridge bridge;
        const QStringList rejected = bridge.setPhoneBook({"1=a:1", "# a comment", "", "oops", "2=b:2"});
        QCOMPARE(rejected, QStringList{"oops"});
    }

    void answersCommandsWithoutANetwork()
    {
        gamecom::Core core;
        core.setSerialEnabled(true);
        ModemBridge bridge;
        bridge.attach(core);
        type(bridge, "ATZ\r");
        bridge.pump(core, 0.0);
        QVERIFY(core.serial().sending());
        QCOMPARE(clockOut(core), QByteArray("ATZ\r\r\nOK\r\n"));

        // A number with no entry: nothing to call.
        type(bridge, "ATDT5551234\r");
        bridge.pump(core, 0.0);
        QVERIFY(clockOut(core).endsWith("NO CARRIER\r\n"));
    }

    void callsAHost()
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));

        gamecom::Core core;
        core.setSerialEnabled(true);
        ModemBridge bridge;
        bridge.attach(core);
        QVERIFY(bridge.setPhoneBook({QString("5551234=127.0.0.1:%1").arg(server.serverPort())}).isEmpty());

        type(bridge, "ATE0\r");
        bridge.pump(core, 0.0);
        clockOut(core);

        type(bridge, "ATDT 555-1234\r");
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 5000);
        QTcpSocket* peer = server.nextPendingConnection();
        QVERIFY(peer);

        QTRY_VERIFY_WITH_TIMEOUT(bridge.online(), 5000);
        bridge.pump(core, 0.0);
        QCOMPARE(clockOut(core), QByteArray("\r\nCONNECT 9600\r\n"));

        // Both ways.
        type(bridge, "hello");
        QTRY_COMPARE_WITH_TIMEOUT(peer->bytesAvailable(), qint64(5), 5000);
        QCOMPARE(peer->readAll(), QByteArray("hello"));
        const QByteArray reply("welcome\0\xFF", 9);
        peer->write(reply);
        QTRY_VERIFY_WITH_TIMEOUT((bridge.pump(core, 0.0), core.serial().sending()), 5000);
        QCOMPARE(clockOut(core), reply);

        // The far end hangs up.
        peer->disconnectFromHost();
        QTRY_VERIFY_WITH_TIMEOUT(!bridge.online(), 5000);
        bridge.pump(core, 0.0);
        QCOMPARE(clockOut(core), QByteArray("\r\nNO CARRIER\r\n"));
    }

    void hangsUpWhenAsked()
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        gamecom::Core core;
        core.setSerialEnabled(true);
        ModemBridge bridge;
        bridge.attach(core);
        bridge.setPhoneBook({QString("1=127.0.0.1:%1").arg(server.serverPort())});
        type(bridge, "ATE0\rATDT1\r");
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 5000);
        QTcpSocket* peer = server.nextPendingConnection();
        QTRY_VERIFY_WITH_TIMEOUT(bridge.online(), 5000);
        bridge.pump(core, 0.0);
        clockOut(core);

        QSignalSpy closed(peer, &QTcpSocket::disconnected);
        bridge.pump(core, 2.0);
        type(bridge, "+++");
        bridge.pump(core, 2.0);
        QVERIFY(!bridge.online());
        clockOut(core);
        type(bridge, "ATH\r");
        QVERIFY(closed.wait(5000));
    }

    void refusedCallsReportNoCarrier()
    {
        // A port nobody listens on.
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost));
        const quint16 port = probe.serverPort();
        probe.close();

        gamecom::Core core;
        core.setSerialEnabled(true);
        ModemBridge bridge;
        bridge.attach(core);
        bridge.setPhoneBook({QString("1=127.0.0.1:%1").arg(port)});
        QSignalSpy status(&bridge, &ModemBridge::status);
        type(bridge, "ATE0\rATDT1\r");
        QTRY_VERIFY_WITH_TIMEOUT(!status.isEmpty(), 5000);
        bridge.pump(core, 0.0);
        QVERIFY(clockOut(core).contains("NO CARRIER"));
    }
};

QTEST_MAIN(ModemBridgeTests)
#include "ModemBridgeTests.moc"
