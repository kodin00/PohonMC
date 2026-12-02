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

#pragma once

#include <QAbstractSocket>
#include <QByteArray>
#include <QObject>
#include <QString>
#include <QTimer>

class QTcpSocket;

/**
 * One player's connection through the relay: a work connection to the relay control port
 * piped to the integrated server on 127.0.0.1:<lan port>. Deletes itself once both sockets are closed.
 */
class RelayWorkConnection : public QObject {
    Q_OBJECT

   public:
    RelayWorkConnection(const QString& relayHost,
                        quint16 relayPort,
                        const QString& sessionId,
                        const QString& connectionId,
                        quint16 lanPort,
                        QObject* parent = nullptr);
    ~RelayWorkConnection() override;

    void start();
    //! Closes both sockets immediately, discarding unsent data, and schedules deletion.
    void close();

   private:
    void onRelayConnected();
    void onLocalConnected();
    void onSocketDisconnected(QTcpSocket* socket);
    void onSocketError(QTcpSocket* socket, QAbstractSocket::SocketError error);
    //! Moves bytes from `source` to `destination` while the destination's write buffer has room.
    void pump(QTcpSocket* source, QTcpSocket* destination);
    void finishIfClosed();

    QTcpSocket* peerOf(QTcpSocket* socket) const;
    bool isPiping() const { return m_relayConnected && m_localConnected; }

    QString m_relayHost;
    quint16 m_relayPort;
    QString m_sessionId;
    QString m_connectionId;
    quint16 m_lanPort;

    QTcpSocket* m_relaySocket;
    QTcpSocket* m_localSocket;
    QTimer m_timeoutTimer;
    bool m_relayConnected = false;
    bool m_localConnected = false;
    //! Set when the relay closed before the local socket connected; `m_pendingToLocal` holds its last bytes.
    bool m_relayClosedEarly = false;
    QByteArray m_pendingToLocal;
    bool m_closing = false;
    bool m_finished = false;
};
