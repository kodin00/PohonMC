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

#include "ServersDat.h"

#include <io/stream_reader.h>
#include <io/stream_writer.h>
#include <tag_compound.h>
#include <tag_list.h>
#include <tag_primitive.h>
#include <tag_string.h>
#include <QFileInfo>
#include <sstream>

#include "FileSystem.h"

std::unique_ptr<nbt::tag_compound> ServersDat::read(const QString& filename)
{
    try {
        QByteArray input = FS::read(filename);
        std::istringstream foo(std::string(input.constData(), input.size()));
        auto pair = nbt::io::read_compound(foo);

        if (pair.first != "")
            return nullptr;

        if (pair.second == nullptr)
            return nullptr;

        return std::move(pair.second);
    } catch (...) {
        return nullptr;
    }
}

std::unique_ptr<nbt::tag_compound> ServersDat::readForEditing(const QString& filename)
{
    auto serverList = read(filename);
    if (serverList)
        return serverList;
    const QFileInfo file(filename);
    return !file.exists() || file.size() == 0 ? std::make_unique<nbt::tag_compound>() : nullptr;
}

std::optional<QList<ServersDat::Entry>> ServersDat::entries(const nbt::tag_compound& serverList)
{
    QList<Entry> out;
    if (!serverList.has_key("servers"))
        return out;
    try {
        for (const auto& value : serverList.at("servers").as<nbt::tag_list>()) {
            const auto& server = value.as<nbt::tag_compound>();
            const auto text = [&server](const char* key) {
                return server.has_key(key, nbt::tag_type::String) ? QString::fromStdString(server.at(key).as<nbt::tag_string>().get())
                                                                  : QString();
            };
            Entry entry;
            entry.original = std::make_shared<const nbt::tag_compound>(server);
            entry.name = text("name");
            entry.address = text("ip");
            entry.icon = QByteArray::fromBase64(text("icon").toUtf8());
            if (server.has_key("acceptTextures", nbt::tag_type::Byte))
                entry.acceptTextures = server.at("acceptTextures").as<nbt::tag_byte>().get() != 0;
            out.append(entry);
        }
        return out;
    } catch (...) {
        return std::nullopt;
    }
}

bool ServersDat::write(const QString& filename, nbt::tag_compound* serverList)
{
    try {
        if (!FS::ensureFilePathExists(filename)) {
            return false;
        }
        std::ostringstream s;
        nbt::io::write_tag("", *serverList, s);
        QByteArray val(s.str().data(), (int)s.str().size());
        FS::write(filename, val);
        return true;
    } catch (...) {
        return false;
    }
}

bool ServersDat::addServer(const QString& filename, const QString& name, const QString& address)
{
    try {
        auto serverList = QFileInfo::exists(filename) ? read(filename) : std::make_unique<nbt::tag_compound>();
        if (!serverList)
            return false;
        if (!serverList->has_key("servers", nbt::tag_type::List))
            serverList->put("servers", nbt::tag_list(nbt::tag_type::Compound));
        auto& servers = serverList->at("servers").as<nbt::tag_list>();
        if (servers.el_type() != nbt::tag_type::Null && servers.el_type() != nbt::tag_type::Compound)
            return false;

        const auto ip = address.trimmed().toUtf8().toStdString();
        for (auto& entry : servers) {
            auto& server = entry.as<nbt::tag_compound>();
            if (server.has_key("ip", nbt::tag_type::String) && server.at("ip").as<nbt::tag_string>().get() == ip)
                return true;
        }
        nbt::tag_compound server;
        server.insert("name", name.trimmed().toUtf8().toStdString());
        server.insert("ip", ip);
        servers.push_back(std::move(server));
        return write(filename, serverList.get());
    } catch (...) {
        return false;
    }
}
