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

#include <QDir>
#include <QTemporaryDir>
#include <QTest>

#include "FileSystem.h"
#include "modplatform/helpers/OverrideUtils.h"

class OverrideUtilsTest : public QObject {
    Q_OBJECT

    static QStringList recorded(const QString& name, const QString& folder)
    {
        auto entries = Override::readOverrides(name, folder);
        entries.removeAll(QString());
        entries.sort();
        return entries;
    }

   private slots:
    void recordsPathsRelativeToTheOverridesFolder_data()
    {
        QTest::addColumn<QString>("folder");

        QTest::newRow("default folder") << "overrides";
        QTest::newRow("folder named by the manifest") << "files";
        QTest::newRow("trailing slash") << "overrides/";
        QTest::newRow("nested folder") << "pack/overrides";
    }

    void recordsPathsRelativeToTheOverridesFolder()
    {
        QFETCH(QString, folder);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QStringList paths{ "config/a.cfg", "config/overrides/options.txt", "config/x-overrides/b.txt", "mods/overrides-1.0.jar",
                           "options.txt" };
        for (const auto& path : paths) {
            FS::write(FS::PathCombine(dir.path(), folder, path), "x");
        }

        Override::createOverrides("overrides", dir.filePath("list"), FS::PathCombine(dir.path(), folder));

        paths.sort();
        QCOMPARE(recorded("overrides", dir.filePath("list")), paths);
    }

    void readsListsOfOlderVersions()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        FS::write(dir.filePath("client-overrides.txt"), "config/a.cfg\nmods/b.jar\n");

        QCOMPARE(recorded("client-overrides", dir.path()), QStringList({ "config/a.cfg", "mods/b.jar" }));
        QVERIFY(Override::readOverrides("overrides", dir.path()).isEmpty());
    }
};

QTEST_GUILESS_MAIN(OverrideUtilsTest)

#include "OverrideUtils_test.moc"
