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

#include <QTest>

#include "updater/prismupdater/GitHubRelease.h"

class UpdaterAssetTest : public QObject {
    Q_OBJECT

   private slots:
    // the names come from .github/workflows/release.yml
    void architecture_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("isArm");
        QTest::newRow("linux") << "PohonMC-Linux-Qt6-Portable-1.0.0.tar.gz" << false;
        QTest::newRow("linux aarch64") << "PohonMC-Linux-aarch64-Qt6-Portable-1.0.0.tar.gz" << true;
        QTest::newRow("appimage") << "PohonMC-Linux-x86_64.AppImage" << false;
        QTest::newRow("appimage aarch64") << "PohonMC-Linux-aarch64.AppImage" << true;
        QTest::newRow("mingw") << "PohonMC-Windows-MinGW-w64-Portable-1.0.0.zip" << false;
        QTest::newRow("mingw arm64") << "PohonMC-Windows-MinGW-arm64-Portable-1.0.0.zip" << true;
        QTest::newRow("msvc") << "PohonMC-Windows-MSVC-Setup-1.0.0.exe" << false;
        QTest::newRow("msvc arm64") << "PohonMC-Windows-MSVC-arm64-Setup-1.0.0.exe" << true;
    }

    void architecture()
    {
        QFETCH(QString, name);
        QTEST(isArmAsset(name), "isArm");
    }
};

QTEST_GUILESS_MAIN(UpdaterAssetTest)

#include "UpdaterAsset_test.moc"
