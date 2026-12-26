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
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>

#include "RelayFrameCodec.h"

class QTcpSocket;
class RelayWorkConnection;

/**
 * Client side of the lanrelay protocol (see lanrelay PROTOCOL.md, v1).
 * Keeps a control connection to the relay and opens one work connection per incoming player,
 * piping it to the integrated server on 127.0.0.1:<lan port>.
 */
class RelayTunnel : public QObject {
    Q_OBJECT

   public:
    RelayTunnel(QString host, quint16 controlPort, QString token, quint16 lanPort, QString gameVersion, QObject* parent = nullptr);
    //! Closes all connections without emitting closed().
    ~RelayTunnel() override;

    void start();
    //! Closes the tunnel and all player connections. Emits closed() unless the tunnel is already closed.
    void stop(const QString& reason = QString());

    //! The public address assigned by the relay, empty until domainAssigned() was emitted.
    QString domain() const { return m_domain; }
    //! True from start() until the tunnel is closed.
    bool isActive() const { return m_state != State::Idle && m_state != State::Closed; }

   signals:
    void domainAssigned(QString domain);
    //! The relay rejected the tunnel or reported a failure. closed() follows.
    void errorOccurred(QString code, QString message);
    //! Emitted exactly once, when the tunnel stops for any reason.
    void closed(QString reason);
    void playerConnected(QString remoteAddress);

   private:
    enum class State { Idle, Connecting, AwaitingWelcome, Established, Closed };

    void onConnected();
    void onReadyRead();
    void onSocketError(QAbstractSocket::SocketError error);
    void onDisconnected();

    void handleFrame(const QJsonObject& frame);
    void handleWelcome(const QJsonObject& frame);
    void handleError(const QJsonObject& frame);
    void handleIncoming(const QJsonObject& frame);
    void sendFrame(const QJsonObject& frame);
    //! Makes text sent by the relay safe to log and show: one short line, without our token.
    QString displayText(QString text) const;

    //! Tears everything down; emits closed(reason) if `notify` is set.
    void shutdown(const QString& reason, bool notify);

    QString m_host;
    quint16 m_controlPort;
    QString m_token;
    quint16 m_lanPort;
    QString m_gameVersion;

    State m_state = State::Idle;
    QTcpSocket* m_socket;
    RelayFrameReader m_reader;
    QTimer m_connectTimer;
    QTimer m_pingTimer;
    QTimer m_idleTimer;

    QString m_sessionId;
    QString m_domain;
    QSet<RelayWorkConnection*> m_workConnections;
    bool m_reportedConnectionLimit = false;
};
