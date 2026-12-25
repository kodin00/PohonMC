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
 * Recognizes the integrated server's "Open to LAN" log lines.
 *
 * The thread depends on how the world was opened: the button logs on the client's main thread ("Render thread",
 * or "Client thread" in old versions), the /publish command on the "Server thread". The text must directly follow
 * the prefix. Chat is logged as "[CHAT] ..." or "<Player> ...", so chat messages cannot trigger a tunnel.
 *
 * Messages by game version:
 *   Started on 12345                                    (1.12.2 and older)
 *   Started serving on 12345                            (up to 1.21.11)
 *   Published LAN server on port 12345                  (26.2 and newer)
 *   Unpublishing integrated server (was on port 12345)  (26.2 and newer, LAN turned off while the world stays open)
 *
 * Supported prefixes:
 *   [12:34:56] [Render thread/INFO]: ...                                                               (vanilla, Fabric, Quilt)
 *   [02Dec2026 12:34:56.789] [Render thread/INFO] [net.minecraft.client.server.IntegratedServer/]: ... (Forge, NeoForge)
 *   [12:34:56] [Render thread/INFO] [net.minecraft.client.server.IntegratedServer]: ...                (log4j XML, reformatted)
 */
namespace RelayLogMatcher {
//! Matches escape sequences that set terminal colors, e.g. "\x1b[32m".
inline const QRegularExpression ANSI_ESCAPE_REGEX(QStringLiteral("\\x1b\\[[0-9;]*m"));

/*!
 * Captures the LAN port in group 1. "Started on" is generic, so it is not accepted from the
 * "Render thread", which the versions that log it do not have.
 */
inline const QRegularExpression LAN_STARTED_REGEX(
    QStringLiteral("^\\[[^\\]]*\\] \\[(?:"
                   "(?:Server|Client|Render) thread/[A-Z]+\\](?: \\[[^\\]]*\\])?: (?:Started serving on|Published LAN server on port)"
                   "|(?:Server|Client) thread/[A-Z]+\\](?: \\[[^\\]]*\\])?: Started on"
                   ") ([0-9]{1,5})\\s*$"));

inline const QRegularExpression LAN_STOPPED_REGEX(
    QStringLiteral("^\\[[^\\]]*\\] \\[(?:"
                   "Server thread/[A-Z]+\\](?: \\[[^\\]]*\\])?: Stopping server"
                   "|(?:Server|Render) thread/[A-Z]+\\](?: \\[[^\\]]*\\])?: Unpublishing integrated server \\(was on port [0-9]+\\)"
                   ")\\s*$"));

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

//! Returns true if the line reports that the world is no longer open to LAN.
inline bool isLanStoppedLine(const QString& line)
{
    return LAN_STOPPED_REGEX.match(stripAnsiEscapes(line)).hasMatch();
}
}  // namespace RelayLogMatcher
