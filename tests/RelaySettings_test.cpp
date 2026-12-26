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

#include <QTemporaryDir>
#include <QTest>

#include "relay/RelaySettings.h"
#include "settings/INISettingsObject.h"

class RelaySettingsTest : public QObject {
    Q_OBJECT

   private slots:
    void sharingIsOffByDefault()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        INISettingsObject settings(directory.filePath("test.cfg"));
        RelaySettings::registerSettings(settings, "relay.example.com");

        // A default host from the build must not turn sharing on.
        QCOMPARE(settings.get("PohonRelayHost").toString(), QString("relay.example.com"));
        QCOMPARE(settings.get("PohonRelayEnabled").toBool(), false);
    }
};

QTEST_GUILESS_MAIN(RelaySettingsTest)

#include "RelaySettings_test.moc"
