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

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

#include "minecraft/OneSixVersionFormat.h"

class OneSixVersionFormatTest : public QObject {
    Q_OBJECT

   private slots:
    void modsSurviveSaving()
    {
        const QJsonArray mods{ QJsonObject{ { "name", "example:mod:1.0" } } };
        const QJsonArray jarMods{ QJsonObject{ { "name", "example:jarmod:1.0" } }, QJsonObject{ { "name", "example:jarmod:2.0" } } };
        const QJsonObject component{ { "formatVersion", 1 }, { "uid", "example" }, { "mods", mods }, { "jarMods", jarMods } };

        const auto file = OneSixVersionFormat::versionFileFromJson(QJsonDocument(component), "example.json", false);
        const auto saved = OneSixVersionFormat::versionFileToJson(file).object();

        QCOMPARE(saved["mods"].toArray(), mods);
        QCOMPARE(saved["jarMods"].toArray(), jarMods);
    }
};

QTEST_GUILESS_MAIN(OneSixVersionFormatTest)

#include "OneSixVersionFormat_test.moc"
