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

#include "RelayManager.h"

#include "BaseInstance.h"
#include "RelaySession.h"
#include "launch/LaunchTask.h"

RelayManager::RelayManager(QObject* parent) : QObject(parent) {}

RelayManager::~RelayManager()
{
    // Sessions that are still running, or already ended and waiting for deleteLater, are children.
    const auto sessions = findChildren<RelaySession*>(Qt::FindDirectChildrenOnly);
    m_sessions.clear();
    for (auto* session : sessions) {
        session->disconnect(this);
        delete session;
    }
}

void RelayManager::watch(BaseInstance* instance, LaunchTask* task)
{
    if (!instance || !task)
        return;

    const QString instanceId = instance->id();
    if (auto* previous = m_sessions.take(instanceId)) {
        previous->stopTunnel(tr("The instance was launched again"));
        previous->disconnect(this);
        previous->deleteLater();
    }

    auto* session = new RelaySession(instance, task, this);
    m_sessions.insert(instanceId, session);

    connect(session, &RelaySession::tunnelDomainAssigned, this,
            [this, session](const QString& domain) { emit tunnelDomainAssigned(session->instanceId(), session->instanceName(), domain); });
    connect(session, &RelaySession::tunnelClosed, this,
            [this, session](const QString& reason) { emit tunnelClosed(session->instanceId(), reason); });
    connect(session, &QObject::destroyed, this, [this, instanceId, session] {
        if (m_sessions.value(instanceId) == session)
            m_sessions.remove(instanceId);
    });
}

void RelayManager::stopTunnel(const QString& instanceId)
{
    if (auto* session = m_sessions.value(instanceId))
        session->stopTunnel(tr("Stopped by the user"));
}

void RelayManager::stopAllTunnels(const QString& reason)
{
    const auto sessions = m_sessions;
    for (auto* session : sessions)
        session->stopTunnel(reason);
}
