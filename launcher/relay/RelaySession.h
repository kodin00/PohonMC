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

#include <QObject>
#include <QPointer>
#include <QString>

#include "MessageLevel.h"

class BaseInstance;
class LaunchTask;
class RelayTunnel;

/**
 * Watches the log of one game launch and opens a relay tunnel while the world is open to LAN.
 * Deletes itself (deleteLater) when the launch task finishes, fails, aborts or is destroyed.
 */
class RelaySession : public QObject {
    Q_OBJECT

   public:
    RelaySession(BaseInstance* instance, LaunchTask* task, QObject* parent = nullptr);
    //! Destroys the tunnel without emitting tunnelClosed().
    ~RelaySession() override;

    QString instanceId() const { return m_instanceId; }
    QString instanceName() const { return m_instanceName; }

    //! Stops the current tunnel, if any. The session keeps watching the log.
    void stopTunnel(const QString& reason);

   signals:
    void tunnelDomainAssigned(QString domain);
    void tunnelClosed(QString reason);

   private:
    void onLogLine(const QString& line, MessageLevel level);
    void onTaskEnded();
    void startTunnel(quint16 lanPort);
    //! Writes a "[PohonRelay] " line into the instance console, if the launch task still exists.
    void log(const QString& message);

    QPointer<LaunchTask> m_task;
    QString m_instanceId;
    QString m_instanceName;
    QString m_gameVersion;
    RelayTunnel* m_tunnel = nullptr;
    bool m_reportedMissingHost = false;
    bool m_ended = false;
};
