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

#include "RelaySession.h"

#include <utility>

#include "Application.h"
#include "BaseInstance.h"
#include "RelayLogMatcher.h"
#include "RelayTunnel.h"
#include "launch/LaunchTask.h"
#include "launch/LogModel.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "settings/SettingsObject.h"

namespace {
constexpr int DEFAULT_CONTROL_PORT = 25575;
}

RelaySession::RelaySession(BaseInstance* instance, LaunchTask* task, QObject* parent)
    : QObject(parent), m_task(task), m_instanceId(instance->id()), m_instanceName(instance->name())
{
    if (auto* minecraftInstance = task->instance()) {
        if (auto* profile = minecraftInstance->getPackProfile())
            m_gameVersion = profile->getComponentVersion("net.minecraft");
    }

    connect(task, &LaunchTask::logLineAdded, this, &RelaySession::onLogLine);
    connect(task, &Task::finished, this, &RelaySession::onTaskEnded);
    connect(task, &Task::failed, this, &RelaySession::onTaskEnded);
    connect(task, &Task::aborted, this, &RelaySession::onTaskEnded);
    connect(task, &QObject::destroyed, this, &RelaySession::onTaskEnded);
}

RelaySession::~RelaySession()
{
    if (m_tunnel) {
        m_tunnel->disconnect(this);
        delete m_tunnel;
    }
}

void RelaySession::stopTunnel(const QString& reason)
{
    if (m_tunnel)
        m_tunnel->stop(reason);
}

void RelaySession::onLogLine(const QString& line, [[maybe_unused]] MessageLevel level)
{
    if (m_ended)
        return;

    if (const auto lanPort = RelayLogMatcher::parseLanStartedPort(line)) {
        startTunnel(*lanPort);
    } else if (RelayLogMatcher::isServerStoppingLine(line)) {
        stopTunnel(tr("The LAN world was closed"));
    }
}

void RelaySession::onTaskEnded()
{
    if (m_ended)
        return;
    m_ended = true;

    stopTunnel(tr("The game has stopped"));
    deleteLater();
}

void RelaySession::startTunnel(quint16 lanPort)
{
    auto settings = APPLICATION->settings();
    if (!settings->get("PohonRelayEnabled").toBool())
        return;

    const QString host = settings->get("PohonRelayHost").toString().trimmed();
    if (host.isEmpty()) {
        if (!m_reportedMissingHost) {
            m_reportedMissingHost = true;
            log(
                tr("Your world is open to LAN, but no relay server is configured. "
                   "Set one in Settings > PohonRelay to share the world publicly."));
        }
        return;
    }

    bool portOk = false;
    int controlPort = settings->get("PohonRelayControlPort").toInt(&portOk);
    if (!portOk || controlPort < 1 || controlPort > 65535)
        controlPort = DEFAULT_CONTROL_PORT;
    const QString token = settings->get("PohonRelayToken").toString();

    if (auto* previous = std::exchange(m_tunnel, nullptr))
        previous->stop(tr("A new LAN session was started"));

    auto* tunnel = new RelayTunnel(host, static_cast<quint16>(controlPort), token, lanPort, m_gameVersion, this);
    m_tunnel = tunnel;

    connect(tunnel, &RelayTunnel::domainAssigned, this, [this](const QString& domain) {
        log(tr("Your LAN world is public at: %1").arg(domain));
        emit tunnelDomainAssigned(domain);
    });
    connect(tunnel, &RelayTunnel::playerConnected, this,
            [this](const QString& remoteAddress) { log(tr("Player connecting from %1").arg(remoteAddress)); });
    connect(tunnel, &RelayTunnel::errorOccurred, this,
            [this](const QString& code, const QString& message) { log(tr("The relay refused the tunnel (%1): %2").arg(code, message)); });
    connect(tunnel, &RelayTunnel::closed, this, [this, tunnel](const QString& reason) {
        if (m_tunnel == tunnel)
            m_tunnel = nullptr;
        tunnel->deleteLater();
        log(tr("Tunnel closed: %1").arg(reason));
        emit tunnelClosed(reason);
    });

    log(tr("Connecting to relay %1:%2 for LAN port %3...").arg(host).arg(controlPort).arg(lanPort));
    tunnel->start();
}

void RelaySession::log(const QString& message)
{
    if (m_task)
        m_task->getLogModel()->append(MessageLevel::Launcher, QStringLiteral("[PohonRelay] ") + message);
}
