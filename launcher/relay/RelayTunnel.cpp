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

#include "RelayTunnel.h"

#include <QDebug>
#include <QJsonValue>
#include <QRegularExpression>
#include <QTcpSocket>
#include <utility>

#include "BuildConfig.h"
#include "RelayWorkConnection.h"

namespace {
constexpr int CONNECT_TIMEOUT_MS = 10 * 1000;
constexpr int PING_INTERVAL_MS = 10 * 1000;
//! The tunnel is considered dead after this long without a complete frame from the relay.
constexpr int IDLE_TIMEOUT_MS = 30 * 1000;
constexpr qsizetype MAX_WORK_CONNECTIONS = 64;
//! Longest text from the relay that is logged or shown. Frames may carry up to 64 KiB.
constexpr qsizetype MAX_DISPLAY_TEXT_LENGTH = 200;

//! The address is shown to the user and copied to the clipboard, so only accept what a host name with an optional port can contain.
bool isValidDomain(const QString& domain)
{
    static const QRegularExpression s_domainRegex(QStringLiteral("\\A[A-Za-z0-9._-]{1,253}(?::[0-9]{1,5})?\\z"));
    return s_domainRegex.match(domain).hasMatch();
}
}  // namespace

RelayTunnel::RelayTunnel(QString host, quint16 controlPort, QString token, quint16 lanPort, QString gameVersion, QObject* parent)
    : QObject(parent)
    , m_host(std::move(host))
    , m_controlPort(controlPort)
    , m_token(std::move(token))
    , m_lanPort(lanPort)
    , m_gameVersion(std::move(gameVersion))
    , m_socket(new QTcpSocket(this))
{
    m_connectTimer.setSingleShot(true);
    m_idleTimer.setSingleShot(true);
    m_pingTimer.setInterval(PING_INTERVAL_MS);

    connect(&m_connectTimer, &QTimer::timeout, this,
            [this] { shutdown(tr("Timed out connecting to the relay %1:%2").arg(m_host).arg(m_controlPort), true); });
    connect(&m_idleTimer, &QTimer::timeout, this, [this] { shutdown(tr("The relay stopped responding"), true); });
    connect(&m_pingTimer, &QTimer::timeout, this, [this] { sendFrame(QJsonObject{ { "type", "ping" } }); });

    connect(m_socket, &QTcpSocket::connected, this, &RelayTunnel::onConnected);
    connect(m_socket, &QTcpSocket::readyRead, this, &RelayTunnel::onReadyRead);
    connect(m_socket, &QTcpSocket::errorOccurred, this, &RelayTunnel::onSocketError);
    connect(m_socket, &QTcpSocket::disconnected, this, &RelayTunnel::onDisconnected);
}

RelayTunnel::~RelayTunnel()
{
    shutdown(QString(), false);
}

void RelayTunnel::start()
{
    if (m_state != State::Idle)
        return;

    m_state = State::Connecting;
    m_connectTimer.start(CONNECT_TIMEOUT_MS);
    m_socket->connectToHost(m_host, m_controlPort);
}

void RelayTunnel::stop(const QString& reason)
{
    shutdown(reason.isEmpty() ? tr("The tunnel was stopped") : reason, true);
}

void RelayTunnel::onConnected()
{
    if (m_state != State::Connecting)
        return;

    m_connectTimer.stop();
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    m_state = State::AwaitingWelcome;

    const QJsonObject hello{
        { "type", "hello" },
        { "protocol", RelayProtocol::PROTOCOL_VERSION },
        { "token", m_token.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(m_token) },
        { "mod_version", BuildConfig.printableVersionString() },
        { "mc_version", m_gameVersion },
    };
    sendFrame(hello);
    m_idleTimer.start(IDLE_TIMEOUT_MS);
}

void RelayTunnel::onReadyRead()
{
    if (m_state == State::Closed)
        return;

    m_reader.append(m_socket->readAll());

    QJsonObject frame;
    while (m_state != State::Closed) {
        const auto result = m_reader.next(frame);
        if (result == RelayFrameReader::Result::NeedMoreData)
            return;
        if (result == RelayFrameReader::Result::Error) {
            shutdown(tr("Invalid data from the relay: %1").arg(m_reader.errorString()), true);
            return;
        }
        m_idleTimer.start(IDLE_TIMEOUT_MS);
        handleFrame(frame);
    }
}

void RelayTunnel::onSocketError(QAbstractSocket::SocketError error)
{
    if (m_state == State::Closed)
        return;

    if (error == QAbstractSocket::RemoteHostClosedError) {
        shutdown(tr("The relay closed the connection"), true);
        return;
    }
    if (m_state == State::Connecting) {
        shutdown(tr("Could not connect to the relay %1:%2: %3").arg(m_host).arg(m_controlPort).arg(m_socket->errorString()), true);
        return;
    }
    shutdown(tr("Connection to the relay failed: %1").arg(m_socket->errorString()), true);
}

void RelayTunnel::onDisconnected()
{
    shutdown(tr("The relay closed the connection"), true);
}

void RelayTunnel::handleFrame(const QJsonObject& frame)
{
    const QString type = frame.value("type").toString();
    if (type == "welcome") {
        handleWelcome(frame);
    } else if (type == "error") {
        handleError(frame);
    } else if (type == "incoming") {
        handleIncoming(frame);
    }
    // "pong" only resets the idle timer, which already happened. Unknown types are ignored.
}

void RelayTunnel::handleWelcome(const QJsonObject& frame)
{
    if (m_state != State::AwaitingWelcome)
        return;

    const QString sessionId = frame.value("session_id").toString();
    const QString domain = frame.value("domain").toString();
    if (sessionId.isEmpty() || !isValidDomain(domain)) {
        shutdown(tr("Invalid data from the relay: welcome without a valid session or domain"), true);
        return;
    }

    m_sessionId = sessionId;
    m_domain = domain;
    m_state = State::Established;
    m_pingTimer.start();
    qInfo() << "PohonRelay tunnel established for LAN port" << m_lanPort << "at" << m_domain;
    emit domainAssigned(m_domain);
}

void RelayTunnel::handleError(const QJsonObject& frame)
{
    const QString code = displayText(frame.value("code").toString());
    const QString message = displayText(frame.value("message").toString());
    emit errorOccurred(code, message);
    shutdown(tr("The relay reported an error: %1").arg(message.isEmpty() ? code : message), true);
}

void RelayTunnel::handleIncoming(const QJsonObject& frame)
{
    if (m_state != State::Established)
        return;

    const QString connectionId = frame.value("conn_id").toString();
    const QString remoteAddress = displayText(frame.value("remote_addr").toString());
    if (connectionId.isEmpty())
        return;

    if (m_workConnections.size() >= MAX_WORK_CONNECTIONS) {
        // The relay drops the player once the accept timeout passes. Warn once, so a flood cannot fill the log.
        if (!m_reportedConnectionLimit) {
            m_reportedConnectionLimit = true;
            qWarning() << "PohonRelay: too many player connections, ignoring further players";
        }
        return;
    }

    auto* connection = new RelayWorkConnection(m_host, m_controlPort, m_sessionId, connectionId, m_lanPort, this);
    m_workConnections.insert(connection);
    connect(connection, &QObject::destroyed, this, [this, connection] { m_workConnections.remove(connection); });
    connection->start();

    emit playerConnected(remoteAddress);
}

void RelayTunnel::sendFrame(const QJsonObject& frame)
{
    if (m_socket->state() != QAbstractSocket::ConnectedState)
        return;
    m_socket->write(RelayProtocol::encodeFrame(frame));
}

QString RelayTunnel::displayText(QString text) const
{
    if (!m_token.isEmpty())
        text.replace(m_token, QStringLiteral("***"));
    for (auto& character : text) {
        if (!character.isPrint() && !character.isSurrogate())
            character = QLatin1Char(' ');
    }
    text = text.simplified();
    if (text.size() > MAX_DISPLAY_TEXT_LENGTH)
        text = text.left(MAX_DISPLAY_TEXT_LENGTH) + QStringLiteral("...");
    return text;
}

void RelayTunnel::shutdown(const QString& reason, bool notify)
{
    if (m_state == State::Closed)
        return;
    m_state = State::Closed;

    m_connectTimer.stop();
    m_pingTimer.stop();
    m_idleTimer.stop();

    const auto connections = m_workConnections;
    m_workConnections.clear();
    for (auto* connection : connections) {
        connection->disconnect(this);
        connection->close();
    }

    m_socket->disconnect(this);
    m_socket->abort();

    if (notify) {
        qInfo() << "PohonRelay tunnel closed:" << reason;
        emit closed(reason);
    }
}
