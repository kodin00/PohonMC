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

#include <QString>

#include "settings/SettingsObject.h"

namespace RelaySettings {
constexpr int DEFAULT_CONTROL_PORT = 25575;

/**
 * Registers the global PohonRelay settings. Sharing is off until the user turns it on,
 * even in builds that come with a default relay host.
 */
inline void registerSettings(SettingsObject& settings, const QString& defaultHost)
{
    settings.registerSetting("PohonRelayEnabled", false);
    settings.registerSetting("PohonRelayHost", defaultHost);
    settings.registerSetting("PohonRelayControlPort", DEFAULT_CONTROL_PORT);
    settings.registerSetting("PohonRelayToken", "");
}
}  // namespace RelaySettings
