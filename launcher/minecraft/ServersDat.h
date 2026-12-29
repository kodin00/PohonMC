// SPDX-License-Identifier: GPL-3.0-only
/*
 *  Prism Launcher - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *  Copyright (C) 2023 TheKodeToad <TheKodeToad@proton.me>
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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <memory>
#include <optional>

namespace nbt {
class tag_compound;
}

// Reading and writing a game directory's servers.dat (the Multiplayer server list).
namespace ServersDat {
// Parses the file; nullptr when it is missing, unreadable or not a server list.
std::unique_ptr<nbt::tag_compound> read(const QString& filename);
// Like read(), for a caller that writes the list back. A missing or empty file is an empty list; nullptr means that the
// file holds something this launcher could not read, so it must not be overwritten.
std::unique_ptr<nbt::tag_compound> readForEditing(const QString& filename);
struct Entry {
    QString name;
    QString address;
    QByteArray icon;
    std::optional<bool> acceptTextures;
    // The entry as it is in the file, with the data that this launcher does not know.
    std::shared_ptr<const nbt::tag_compound> original;
};
// The servers in a parsed file. Without a list there are none, and a text that an entry lacks is empty; nullopt when the
// list holds something other than servers.
std::optional<QList<Entry>> entries(const nbt::tag_compound& serverList);
bool write(const QString& filename, nbt::tag_compound* serverList);
// Appends a server to the list in `filename`, creating the file when needed. Does nothing (and succeeds) when an entry
// with the same address is already there.
bool addServer(const QString& filename, const QString& name, const QString& address);
}  // namespace ServersDat
