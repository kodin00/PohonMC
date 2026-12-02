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

#include <QRegularExpression>
#include <QString>
#include <optional>

/*
 * Recognizes the integrated server's "Open to LAN" log lines. Only lines logged on the
 * "Server thread" match, so chat messages (logged on the "Render thread") cannot trigger a tunnel.
 *
 * Supported shapes:
 *   [12:34:56] [Server thread/INFO]: Started serving on 12345                        (vanilla, Fabric, Quilt)
 *   [02Dec2026 12:34:56.789] [Server thread/INFO] [net.minecraft.client.server.IntegratedServer/]: ...  (Forge, NeoForge)
 *   [12:34:56] [Server thread/INFO] [net.minecraft.client.server.IntegratedServer]: ...                (log4j XML, reformatted)
 */
namespace RelayLogMatcher {
//! Matches escape sequences that set terminal colors, e.g. "\x1b[32m".
inline const QRegularExpression ANSI_ESCAPE_REGEX(QStringLiteral("\\x1b\\[[0-9;]*m"));

//! Captures the LAN port in group 1.
inline const QRegularExpression LAN_STARTED_REGEX(
    QStringLiteral("^\\[[^\\]]*\\] \\[Server thread/[A-Z]+\\](?: \\[[^\\]]*\\])?: Started serving on ([0-9]{1,5})\\s*$"));

inline const QRegularExpression SERVER_STOPPING_REGEX(
    QStringLiteral("^\\[[^\\]]*\\] \\[Server thread/[A-Z]+\\](?: \\[[^\\]]*\\])?: Stopping server\\s*$"));

inline QString stripAnsiEscapes(QString line)
{
    return line.remove(ANSI_ESCAPE_REGEX);
}

//! Returns the LAN port if the line reports that the integrated server opened to LAN.
inline std::optional<quint16> parseLanStartedPort(const QString& line)
{
    const auto match = LAN_STARTED_REGEX.match(stripAnsiEscapes(line));
    if (!match.hasMatch())
        return std::nullopt;

    bool ok = false;
    const uint port = match.captured(1).toUInt(&ok);
    if (!ok || port < 1 || port > 65535)
        return std::nullopt;
    return static_cast<quint16>(port);
}

//! Returns true if the line reports that the integrated server is shutting down.
inline bool isServerStoppingLine(const QString& line)
{
    return SERVER_STOPPING_REGEX.match(stripAnsiEscapes(line)).hasMatch();
}
}  // namespace RelayLogMatcher
