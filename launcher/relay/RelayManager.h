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

#include <QHash>
#include <QObject>
#include <QString>

class BaseInstance;
class LaunchTask;
class RelaySession;

/**
 * PohonRelay: exposes "Open to LAN" worlds through a public relay server.
 * Keeps one RelaySession per running instance; each session watches its launch task's log.
 */
class RelayManager : public QObject {
    Q_OBJECT

   public:
    explicit RelayManager(QObject* parent = nullptr);
    //! Destroys all sessions and tunnels without emitting tunnelClosed().
    ~RelayManager() override;

    //! Starts watching a launch of `instance`. Replaces any previous session of the same instance.
    void watch(BaseInstance* instance, LaunchTask* task);

    //! Stops the tunnel of the given instance, if one is open.
    void stopTunnel(const QString& instanceId);

    //! Stops every open tunnel, e.g. when PohonRelay is turned off in the settings.
    void stopAllTunnels(const QString& reason);

   signals:
    void tunnelDomainAssigned(QString instanceId, QString instanceName, QString domain);
    void tunnelClosed(QString instanceId, QString reason);

   private:
    QHash<QString, RelaySession*> m_sessions;
};
