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

#include "modplatform/flame/PackManifest.h"

class FlamePackManifestTest : public QObject {
    Q_OBJECT

    static QMap<int, Flame::File> filesWithIds(const QList<int>& ids)
    {
        QMap<int, Flame::File> files;
        for (int id : ids) {
            Flame::File file;
            file.projectId = id * 10;
            file.fileId = id;
            files.insert(id, file);
        }
        return files;
    }

   private slots:
    void removesUnchangedFiles_data()
    {
        QTest::addColumn<QList<int>>("oldIds");
        QTest::addColumn<QList<int>>("newIds");
        QTest::addColumn<QList<int>>("toDelete");
        QTest::addColumn<QList<int>>("toDownload");

        using Ids = QList<int>;
        QTest::newRow("only file unchanged") << Ids{ 1 } << Ids{ 1 } << Ids{} << Ids{};
        QTest::newRow("all unchanged") << Ids{ 1, 2, 3 } << Ids{ 1, 2, 3 } << Ids{} << Ids{};
        QTest::newRow("first unchanged") << Ids{ 1, 2 } << Ids{ 1, 3 } << Ids{ 2 } << Ids{ 3 };
        QTest::newRow("last unchanged") << Ids{ 1, 3 } << Ids{ 2, 3 } << Ids{ 1 } << Ids{ 2 };
        QTest::newRow("nothing in common") << Ids{ 1 } << Ids{ 2 } << Ids{ 1 } << Ids{ 2 };
        QTest::newRow("both empty") << Ids{} << Ids{} << Ids{} << Ids{};
    }

    void removesUnchangedFiles()
    {
        QFETCH(QList<int>, oldIds);
        QFETCH(QList<int>, newIds);
        QFETCH(QList<int>, toDelete);
        QFETCH(QList<int>, toDownload);

        auto oldFiles = filesWithIds(oldIds);
        auto newFiles = filesWithIds(newIds);
        Flame::removeUnchangedFiles(oldFiles, newFiles);

        QCOMPARE(oldFiles.keys(), toDelete);
        QCOMPARE(newFiles.keys(), toDownload);
    }
};

QTEST_GUILESS_MAIN(FlamePackManifestTest)

#include "FlamePackManifest_test.moc"
