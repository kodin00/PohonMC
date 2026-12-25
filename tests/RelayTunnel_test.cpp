// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PohonMC Launcher - Minecraft Launcher
 *  Copyright (C) 2026 PohonMC contributors
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <QTest>

#include <QElapsedTimer>
#include <QJsonObject>
#include <QPointer>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>

#include "relay/RelayFrameCodec.h"
#include "relay/RelayTunnel.h"

namespace {
const QString SESSION_ID = QStringLiteral("0123456789abcdef0123456789abcdef");
const QString CONN_ID = QStringLiteral("fedcba9876543210fedcba9876543210");
const QString RELAY_DOMAIN = QStringLiteral("brave-otter-4821.mc.example.com");

//! One accepted socket of the fake relay. Parses the first frame, then keeps the remaining bytes raw.
struct FakeConnection {
    QTcpSocket* socket = nullptr;
    QByteArray buffer;
    RelayFrameReader reader;
    QJsonObject firstFrame;
    bool hasFirstFrame = false;
    QByteArray raw;  // bytes received after the first frame
};

//! Plays the relay side of the lanrelay protocol.
class FakeRelay : public QObject {
    Q_OBJECT

   public:
    FakeRelay()
    {
        QVERIFY2(m_server.listen(QHostAddress::LocalHost, 0), "fake relay must listen");
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (auto* socket = m_server.nextPendingConnection()) {
                auto* connection = new FakeConnection;
                connection->socket = socket;
                socket->setParent(this);
                m_connections.append(connection);
                connect(socket, &QTcpSocket::readyRead, this, [this, connection] { onReadyRead(connection); });
                emit connectionAccepted(connection);
            }
        });
    }
    ~FakeRelay() override { qDeleteAll(m_connections); }

    quint16 port() const { return m_server.serverPort(); }

    //! Frame to send in reply to hello. Left empty, the relay answers with a welcome.
    QJsonObject helloReply;
    //! Bytes written to a work connection (followed by a close) as soon as it accepted.
    QByteArray workGreeting;
    bool closeWorkAfterGreeting = false;

    QList<FakeConnection*> connections() const { return m_connections; }
    FakeConnection* controlConnection() const
    {
        for (auto* connection : m_connections) {
            if (connection->hasFirstFrame && connection->firstFrame.value("type") == "hello")
                return connection;
        }
        return nullptr;
    }
    FakeConnection* workConnection() const
    {
        for (auto* connection : m_connections) {
            if (connection->hasFirstFrame && connection->firstFrame.value("type") == "accept")
                return connection;
        }
        return nullptr;
    }

    void sendFrame(FakeConnection* connection, const QJsonObject& frame) { connection->socket->write(RelayProtocol::encodeFrame(frame)); }

   signals:
    void connectionAccepted(FakeConnection* connection);

   private:
    void onReadyRead(FakeConnection* connection)
    {
        const QByteArray data = connection->socket->readAll();
        if (connection->hasFirstFrame) {
            connection->raw.append(data);
            return;
        }

        connection->reader.append(data);
        if (connection->reader.next(connection->firstFrame) != RelayFrameReader::Result::FrameReady)
            return;
        connection->hasFirstFrame = true;

        const QString type = connection->firstFrame.value("type").toString();
        if (type == "hello") {
            sendFrame(connection, helloReply.isEmpty()
                                      ? QJsonObject{ { "type", "welcome" }, { "session_id", SESSION_ID }, { "domain", RELAY_DOMAIN } }
                                      : helloReply);
        } else if (type == "accept" && !workGreeting.isEmpty()) {
            connection->socket->write(workGreeting);
            if (closeWorkAfterGreeting)
                connection->socket->disconnectFromHost();
        }
    }

    QTcpServer m_server;
    QList<FakeConnection*> m_connections;
};

//! Accepts connections and records what they receive, like the integrated server.
class FakeLanServer : public QObject {
    Q_OBJECT

   public:
    FakeLanServer()
    {
        QVERIFY2(m_server.listen(QHostAddress::LocalHost, 0), "fake LAN server must listen");
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            m_socket = m_server.nextPendingConnection();
            connect(m_socket, &QTcpSocket::readyRead, this, [this] { received.append(m_socket->readAll()); });
        });
    }

    quint16 port() const { return m_server.serverPort(); }
    QTcpSocket* socket() const { return m_socket; }

    QByteArray received;

   private:
    QTcpServer m_server;
    QTcpSocket* m_socket = nullptr;
};

QByteArray pattern(int size)
{
    QByteArray data(size, Qt::Uninitialized);
    for (int i = 0; i < size; i++)
        data[i] = static_cast<char>((i * 31 + 7) & 0xff);
    return data;
}
}  // namespace

class RelayTunnelTest : public QObject {
    Q_OBJECT

   private slots:
    void helloAndWelcome()
    {
        FakeRelay relay;
        RelayTunnel tunnel("127.0.0.1", relay.port(), "s3cret", 25565, "1.21.11");
        QSignalSpy domainSpy(&tunnel, &RelayTunnel::domainAssigned);
        tunnel.start();
        QVERIFY(tunnel.isActive());

        QTRY_COMPARE_WITH_TIMEOUT(domainSpy.count(), 1, 5000);
        QCOMPARE(domainSpy.first().first().toString(), RELAY_DOMAIN);
        QCOMPARE(tunnel.domain(), RELAY_DOMAIN);

        auto* control = relay.controlConnection();
        QVERIFY(control);
        const QJsonObject hello = control->firstFrame;
        QCOMPARE(hello.value("protocol").toInt(), 1);
        QCOMPARE(hello.value("token").toString(), QString("s3cret"));
        QCOMPARE(hello.value("mc_version").toString(), QString("1.21.11"));
        QVERIFY(hello.value("mod_version").isString());
        QVERIFY(!hello.value("mod_version").toString().isEmpty());
    }

    void emptyTokenIsNull()
    {
        FakeRelay relay;
        RelayTunnel tunnel("127.0.0.1", relay.port(), QString(), 25565, "1.21.11");
        QSignalSpy domainSpy(&tunnel, &RelayTunnel::domainAssigned);
        tunnel.start();
        QTRY_COMPARE_WITH_TIMEOUT(domainSpy.count(), 1, 5000);

        auto* control = relay.controlConnection();
        QVERIFY(control);
        QVERIFY(control->firstFrame.contains("token"));
        QVERIFY(control->firstFrame.value("token").isNull());
        QCOMPARE(control->firstFrame.value("protocol").toInt(), 1);
    }

    void bytesFlowBothWays()
    {
        FakeRelay relay;
        FakeLanServer lan;
        RelayTunnel tunnel("127.0.0.1", relay.port(), "tok", lan.port(), "1.21.11");
        QSignalSpy domainSpy(&tunnel, &RelayTunnel::domainAssigned);
        QSignalSpy playerSpy(&tunnel, &RelayTunnel::playerConnected);
        tunnel.start();
        QTRY_COMPARE_WITH_TIMEOUT(domainSpy.count(), 1, 5000);

        relay.sendFrame(relay.controlConnection(),
                        { { "type", "incoming" }, { "conn_id", CONN_ID }, { "remote_addr", "203.0.113.7:51234" } });

        QTRY_VERIFY_WITH_TIMEOUT(relay.workConnection() != nullptr, 5000);
        auto* work = relay.workConnection();
        QCOMPARE(work->firstFrame.value("type").toString(), QString("accept"));
        QCOMPARE(work->firstFrame.value("session_id").toString(), SESSION_ID);
        QCOMPARE(work->firstFrame.value("conn_id").toString(), CONN_ID);
        QCOMPARE(playerSpy.count(), 1);
        QCOMPARE(playerSpy.first().first().toString(), QString("203.0.113.7:51234"));

        // relay (player) -> LAN server. Large enough to need several reads.
        const QByteArray toLan = pattern(300 * 1000);
        work->socket->write(toLan);
        QTRY_COMPARE_WITH_TIMEOUT(lan.received.size(), toLan.size(), 10000);
        QCOMPARE(lan.received, toLan);

        // LAN server -> relay (player)
        const QByteArray toPlayer = pattern(200 * 1000).toBase64();
        QVERIFY(lan.socket());
        lan.socket()->write(toPlayer);
        QTRY_COMPARE_WITH_TIMEOUT(work->raw.size(), toPlayer.size(), 10000);
        QCOMPARE(work->raw, toPlayer);

        // The accept frame must not leak into the byte stream.
        QVERIFY(!lan.received.startsWith('\0'));
    }

    void relayClosesWorkConnectionAfterSendingData()
    {
        FakeRelay relay;
        FakeLanServer lan;
        // The relay writes its bytes and closes right when the work connection was accepted,
        // which can happen before the launcher connected to the LAN server.
        relay.workGreeting = pattern(5000);
        relay.closeWorkAfterGreeting = true;
        RelayTunnel tunnel("127.0.0.1", relay.port(), "tok", lan.port(), "1.21.11");
        QSignalSpy domainSpy(&tunnel, &RelayTunnel::domainAssigned);
        tunnel.start();
        QTRY_COMPARE_WITH_TIMEOUT(domainSpy.count(), 1, 5000);

        relay.sendFrame(relay.controlConnection(), { { "type", "incoming" }, { "conn_id", CONN_ID }, { "remote_addr", "203.0.113.7:1" } });

        QTRY_COMPARE_WITH_TIMEOUT(lan.received.size(), relay.workGreeting.size(), 5000);
        QCOMPARE(lan.received, relay.workGreeting);
        // The LAN side is closed afterwards.
        QTRY_VERIFY_WITH_TIMEOUT(lan.socket()->state() == QAbstractSocket::UnconnectedState, 5000);
    }

    void relayDataBeforeLocalConnectIsDelivered()
    {
#ifdef Q_OS_MACOS
        QSKIP("macOS resets connections at once when the accept queue is full, so they cannot be kept pending");
#endif
        // Keep the launcher's connection to the LAN server pending: the server never accepts, and enough
        // dummy clients fill its accept queue, so the kernel drops further SYNs until the queue is drained.
        // The relay sends its bytes and closes meanwhile, so the work connection has to hold on to them.
        FakeRelay relay;
        QTcpServer lan;
        QVERIFY(lan.listen(QHostAddress::LocalHost, 0));
        lan.pauseAccepting();
        QList<QTcpSocket*> fillers;
        for (int i = 0; i < 200; i++) {
            auto* filler = new QTcpSocket(this);
            fillers.append(filler);
            filler->connectToHost(QHostAddress::LocalHost, lan.serverPort());
        }
        QTest::qWait(300);

        relay.workGreeting = pattern(3000);
        relay.closeWorkAfterGreeting = true;
        RelayTunnel tunnel("127.0.0.1", relay.port(), "tok", lan.serverPort(), "1.21.11");
        QSignalSpy domainSpy(&tunnel, &RelayTunnel::domainAssigned);
        tunnel.start();
        QTRY_COMPARE_WITH_TIMEOUT(domainSpy.count(), 1, 5000);
        relay.sendFrame(relay.controlConnection(), { { "type", "incoming" }, { "conn_id", CONN_ID } });
        QTRY_VERIFY_WITH_TIMEOUT(relay.workConnection() != nullptr, 5000);
        // The relay side is closed now; the launcher still has no LAN connection.
        QTRY_VERIFY_WITH_TIMEOUT(relay.workConnection()->socket->state() == QAbstractSocket::UnconnectedState, 5000);
        QTest::qWait(300);

        lan.resumeAccepting();
        QList<QTcpSocket*> accepted;
        bool delivered = false;
        QElapsedTimer timer;
        timer.start();
        while (!delivered && timer.elapsed() < 10000) {
            QTest::qWait(50);
            while (auto* socket = lan.nextPendingConnection()) {
                socket->setParent(this);
                accepted.append(socket);
            }
            for (auto* socket : accepted) {
                if (socket->bytesAvailable() >= relay.workGreeting.size()) {
                    QCOMPARE(socket->readAll(), relay.workGreeting);
                    delivered = true;
                }
            }
        }
        qDeleteAll(fillers);
        qDeleteAll(accepted);
        QVERIFY2(delivered, "bytes sent by the relay before the LAN connection was made must reach the LAN server");
    }

    void errorFrameEmitsErrorOccurred()
    {
        FakeRelay relay;
        relay.helloReply = { { "type", "error" }, { "code", "bad_token" }, { "message", "Invalid token" } };
        RelayTunnel tunnel("127.0.0.1", relay.port(), "wrong", 25565, "1.21.11");
        QSignalSpy errorSpy(&tunnel, &RelayTunnel::errorOccurred);
        QSignalSpy domainSpy(&tunnel, &RelayTunnel::domainAssigned);
        QSignalSpy closedSpy(&tunnel, &RelayTunnel::closed);
        tunnel.start();

        QTRY_COMPARE_WITH_TIMEOUT(errorSpy.count(), 1, 5000);
        QCOMPARE(errorSpy.first().at(0).toString(), QString("bad_token"));
        QCOMPARE(errorSpy.first().at(1).toString(), QString("Invalid token"));
        QTRY_COMPARE_WITH_TIMEOUT(closedSpy.count(), 1, 5000);
        QCOMPARE(domainSpy.count(), 0);
        QVERIFY(!tunnel.isActive());
    }

    void errorTextIsMadeSafeToLog()
    {
        FakeRelay relay;
        relay.helloReply = { { "type", "error" },
                             { "code", "bad_token" },
                             { "message", "Unknown token s3cret\n[12:34:56] [Server thread/INFO]:\x1b[31m fake " + QString(5000, 'x') } };
        RelayTunnel tunnel("127.0.0.1", relay.port(), "s3cret", 25565, "1.21.11");
        QSignalSpy errorSpy(&tunnel, &RelayTunnel::errorOccurred);
        QSignalSpy closedSpy(&tunnel, &RelayTunnel::closed);
        tunnel.start();

        QTRY_COMPARE_WITH_TIMEOUT(closedSpy.count(), 1, 5000);
        QCOMPARE(errorSpy.count(), 1);
        for (const QString& text : { errorSpy.first().at(1).toString(), closedSpy.first().first().toString() }) {
            QVERIFY(text.contains("Unknown token *** [12:34:56]"));
            QVERIFY(!text.contains("s3cret"));
            QVERIFY(!text.contains('\n'));
            QVERIFY(!text.contains(QChar(0x1b)));
            QVERIFY(text.size() < 300);
        }
    }

    void invalidDomainClosesTunnel_data()
    {
        QTest::addColumn<QString>("domain");
        QTest::newRow("empty") << "";
        QTest::newRow("newline") << "a.example.com\nb";
        QTest::newRow("trailing newline") << "a.example.com\n";
        QTest::newRow("html") << "<img src=x>";
        QTest::newRow("too long") << QString(300, 'a');
    }

    void invalidDomainClosesTunnel()
    {
        QFETCH(QString, domain);
        FakeRelay relay;
        relay.helloReply = { { "type", "welcome" }, { "session_id", SESSION_ID }, { "domain", domain } };
        RelayTunnel tunnel("127.0.0.1", relay.port(), "tok", 25565, "1.21.11");
        QSignalSpy domainSpy(&tunnel, &RelayTunnel::domainAssigned);
        QSignalSpy closedSpy(&tunnel, &RelayTunnel::closed);
        tunnel.start();

        QTRY_COMPARE_WITH_TIMEOUT(closedSpy.count(), 1, 5000);
        QCOMPARE(domainSpy.count(), 0);
    }

    void controlCloseEmitsClosedOnce()
    {
        FakeRelay relay;
        RelayTunnel tunnel("127.0.0.1", relay.port(), "tok", 25565, "1.21.11");
        QSignalSpy domainSpy(&tunnel, &RelayTunnel::domainAssigned);
        QSignalSpy closedSpy(&tunnel, &RelayTunnel::closed);
        tunnel.start();
        QTRY_COMPARE_WITH_TIMEOUT(domainSpy.count(), 1, 5000);
        QVERIFY(tunnel.isActive());

        relay.controlConnection()->socket->disconnectFromHost();
        QTRY_COMPARE_WITH_TIMEOUT(closedSpy.count(), 1, 5000);
        QVERIFY(!tunnel.isActive());

        // Neither a later stop() nor more event processing may emit closed() again.
        tunnel.stop();
        QTest::qWait(200);
        QCOMPARE(closedSpy.count(), 1);
    }

    void stopClosesPlayerConnections()
    {
        FakeRelay relay;
        FakeLanServer lan;
        RelayTunnel tunnel("127.0.0.1", relay.port(), "tok", lan.port(), "1.21.11");
        QSignalSpy domainSpy(&tunnel, &RelayTunnel::domainAssigned);
        QSignalSpy closedSpy(&tunnel, &RelayTunnel::closed);
        tunnel.start();
        QTRY_COMPARE_WITH_TIMEOUT(domainSpy.count(), 1, 5000);
        relay.sendFrame(relay.controlConnection(), { { "type", "incoming" }, { "conn_id", CONN_ID } });
        QTRY_VERIFY_WITH_TIMEOUT(relay.workConnection() != nullptr, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(lan.socket() != nullptr, 5000);

        tunnel.stop();
        QCOMPARE(closedSpy.count(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(relay.workConnection()->socket->state() == QAbstractSocket::UnconnectedState, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(lan.socket()->state() == QAbstractSocket::UnconnectedState, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(relay.controlConnection()->socket->state() == QAbstractSocket::UnconnectedState, 5000);
    }

    void connectionRefusedEmitsClosed()
    {
        quint16 unusedPort;
        {
            QTcpServer probe;
            QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
            unusedPort = probe.serverPort();
        }
        RelayTunnel tunnel("127.0.0.1", unusedPort, "tok", 25565, "1.21.11");
        QSignalSpy closedSpy(&tunnel, &RelayTunnel::closed);
        tunnel.start();
        QTRY_COMPARE_WITH_TIMEOUT(closedSpy.count(), 1, 5000);
        QVERIFY(!tunnel.isActive());
    }
};

QTEST_GUILESS_MAIN(RelayTunnelTest)

#include "RelayTunnel_test.moc"
