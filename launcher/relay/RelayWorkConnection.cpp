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

#include "RelayWorkConnection.h"

#include <QHostAddress>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QTcpSocket>

#include "RelayFrameCodec.h"

namespace {
constexpr int CONNECT_TIMEOUT_MS = 10 * 1000;
//! How long a half-closed connection may take to flush its remaining data.
constexpr int CLOSE_TIMEOUT_MS = 10 * 1000;
//! Stop reading from a source while the destination has this much unsent data.
constexpr qint64 MAX_PENDING_WRITE = 1024 * 1024;
//! Limits how much Qt buffers per socket, so a stalled peer applies TCP backpressure to the other side.
constexpr qint64 READ_BUFFER_SIZE = 256 * 1024;
constexpr qint64 MAX_CHUNK_SIZE = 64 * 1024;
}  // namespace

RelayWorkConnection::RelayWorkConnection(const QString& relayHost,
                                         quint16 relayPort,
                                         const QString& sessionId,
                                         const QString& connectionId,
                                         quint16 lanPort,
                                         QObject* parent)
    : QObject(parent)
    , m_relayHost(relayHost)
    , m_relayPort(relayPort)
    , m_sessionId(sessionId)
    , m_connectionId(connectionId)
    , m_lanPort(lanPort)
    , m_relaySocket(new QTcpSocket(this))
    , m_localSocket(new QTcpSocket(this))
{
    // The integrated server is on this machine; never route it through the launcher's proxy settings.
    m_localSocket->setProxy(QNetworkProxy::NoProxy);
    m_relaySocket->setReadBufferSize(READ_BUFFER_SIZE);
    m_localSocket->setReadBufferSize(READ_BUFFER_SIZE);

    m_timeoutTimer.setSingleShot(true);
    connect(&m_timeoutTimer, &QTimer::timeout, this, &RelayWorkConnection::close);

    connect(m_relaySocket, &QTcpSocket::connected, this, &RelayWorkConnection::onRelayConnected);
    connect(m_localSocket, &QTcpSocket::connected, this, &RelayWorkConnection::onLocalConnected);

    connect(m_relaySocket, &QTcpSocket::readyRead, this, [this] {
        if (isPiping())
            pump(m_relaySocket, m_localSocket);
    });
    connect(m_localSocket, &QTcpSocket::readyRead, this, [this] {
        if (isPiping())
            pump(m_localSocket, m_relaySocket);
    });
    connect(m_localSocket, &QTcpSocket::bytesWritten, this, [this] {
        if (isPiping())
            pump(m_relaySocket, m_localSocket);
    });
    connect(m_relaySocket, &QTcpSocket::bytesWritten, this, [this] {
        if (isPiping())
            pump(m_localSocket, m_relaySocket);
    });

    connect(m_relaySocket, &QTcpSocket::disconnected, this, [this] { onSocketDisconnected(m_relaySocket); });
    connect(m_localSocket, &QTcpSocket::disconnected, this, [this] { onSocketDisconnected(m_localSocket); });
    connect(m_relaySocket, &QTcpSocket::errorOccurred, this,
            [this](QAbstractSocket::SocketError error) { onSocketError(m_relaySocket, error); });
    connect(m_localSocket, &QTcpSocket::errorOccurred, this,
            [this](QAbstractSocket::SocketError error) { onSocketError(m_localSocket, error); });
}

RelayWorkConnection::~RelayWorkConnection()
{
    m_relaySocket->disconnect(this);
    m_localSocket->disconnect(this);
    m_relaySocket->abort();
    m_localSocket->abort();
}

void RelayWorkConnection::start()
{
    m_timeoutTimer.start(CONNECT_TIMEOUT_MS);
    m_relaySocket->connectToHost(m_relayHost, m_relayPort);
}

void RelayWorkConnection::close()
{
    if (m_finished)
        return;
    m_finished = true;
    m_timeoutTimer.stop();
    m_relaySocket->disconnect(this);
    m_localSocket->disconnect(this);
    m_relaySocket->abort();
    m_localSocket->abort();
    deleteLater();
}

void RelayWorkConnection::onRelayConnected()
{
    m_relayConnected = true;
    m_relaySocket->setSocketOption(QAbstractSocket::LowDelayOption, 1);

    const QJsonObject accept{
        { "type", "accept" },
        { "session_id", m_sessionId },
        { "conn_id", m_connectionId },
    };
    m_relaySocket->write(RelayProtocol::encodeFrame(accept));

    // From here on the relay connection carries raw bytes. Bytes the relay sends before the
    // integrated server accepts stay in the relay socket's read buffer until onLocalConnected().
    m_timeoutTimer.start(CONNECT_TIMEOUT_MS);
    m_localSocket->connectToHost(QHostAddress(QHostAddress::LocalHost), m_lanPort);
}

void RelayWorkConnection::onLocalConnected()
{
    m_localConnected = true;
    m_timeoutTimer.stop();
    m_localSocket->setSocketOption(QAbstractSocket::LowDelayOption, 1);

    if (m_relayClosedEarly) {
        // The relay is already gone: deliver what it sent, then close.
        if (!m_pendingToLocal.isEmpty())
            m_localSocket->write(m_pendingToLocal);
        m_pendingToLocal.clear();
        m_closing = true;
        m_timeoutTimer.start(CLOSE_TIMEOUT_MS);
        m_localSocket->disconnectFromHost();
        finishIfClosed();
        return;
    }

    pump(m_relaySocket, m_localSocket);
    pump(m_localSocket, m_relaySocket);
}

void RelayWorkConnection::pump(QTcpSocket* source, QTcpSocket* destination)
{
    if (m_finished || !source->isReadable())
        return;

    while (destination->state() == QAbstractSocket::ConnectedState && destination->bytesToWrite() < MAX_PENDING_WRITE) {
        const qint64 room = MAX_PENDING_WRITE - destination->bytesToWrite();
        // Always call read(), even when nothing is buffered: an empty read lets Qt resume
        // reading from a socket whose limited read buffer was full.
        const QByteArray chunk = source->read(qMin(room, MAX_CHUNK_SIZE));
        if (chunk.isEmpty())
            break;
        destination->write(chunk);
    }
}

void RelayWorkConnection::onSocketDisconnected(QTcpSocket* socket)
{
    if (m_finished)
        return;

    if (!isPiping()) {
        // The relay may close right after sending its last bytes, before the integrated server
        // accepted. Keep those bytes and deliver them once the local socket connects.
        if (socket == m_relaySocket && m_relayConnected && !m_localConnected) {
            m_pendingToLocal = socket->readAll();
            m_relayClosedEarly = true;
            return;
        }
        close();
        return;
    }

    QTcpSocket* peer = peerOf(socket);
    if (peer->state() == QAbstractSocket::ConnectedState) {
        // Forward whatever the closed side sent last, regardless of the backpressure limit.
        if (socket->isReadable()) {
            const QByteArray rest = socket->readAll();
            if (!rest.isEmpty())
                peer->write(rest);
        }

        if (!m_closing) {
            m_closing = true;
            m_timeoutTimer.start(CLOSE_TIMEOUT_MS);
        }
        // Sends the pending data, then closes; emits disconnected() for the peer when done.
        peer->disconnectFromHost();
    }

    finishIfClosed();
}

void RelayWorkConnection::onSocketError(QTcpSocket* socket, QAbstractSocket::SocketError error)
{
    // A normal close by the peer is followed by disconnected(), which flushes the other side.
    if (error == QAbstractSocket::RemoteHostClosedError)
        return;
    if (!isPiping()) {
        close();
        return;
    }
    // Drop the broken side, but let the healthy side send what it still has queued.
    socket->abort();
    onSocketDisconnected(socket);
}

void RelayWorkConnection::finishIfClosed()
{
    if (m_finished)
        return;
    if (m_relaySocket->state() != QAbstractSocket::UnconnectedState || m_localSocket->state() != QAbstractSocket::UnconnectedState)
        return;

    m_finished = true;
    m_timeoutTimer.stop();
    m_relaySocket->disconnect(this);
    m_localSocket->disconnect(this);
    deleteLater();
}

QTcpSocket* RelayWorkConnection::peerOf(QTcpSocket* socket) const
{
    return socket == m_relaySocket ? m_localSocket : m_relaySocket;
}
