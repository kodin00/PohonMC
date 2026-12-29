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

#include "FileSystem.h"
#include "MMCZip.h"
#include "archive/ArchiveWriter.h"

// The pack installers rely on this to tell a broken archive from one without files
class ExtractDirTest : public QObject {
    Q_OBJECT

   private slots:
    void brokenArchiveIsAnError()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        FS::write(dir.filePath("pack.zip"), "<html>Please log in</html>");

        QVERIFY(!MMCZip::extractDir(dir.filePath("pack.zip"), dir.filePath("out")).has_value());
    }

    void missingArchiveIsAnError()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        QVERIFY(!MMCZip::extractDir(dir.filePath("missing.zip"), dir.filePath("out")).has_value());
    }

    void emptyArchiveIsNotAnError()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        FS::write(dir.filePath("pack.zip"), QByteArray("PK\x05\x06", 4) + QByteArray(18, '\0'));

        const auto extracted = MMCZip::extractDir(dir.filePath("pack.zip"), dir.filePath("out"));
        QVERIFY(extracted.has_value());
        QVERIFY(extracted->isEmpty());
    }

    void folderWithReplacedCharacters()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        MMCZip::ArchiveWriter zip(dir.filePath("world.zip"));
        QVERIFY(zip.open());
        QVERIFY(zip.addFile("My World!/level.dat", QByteArray("level")));
        QVERIFY(zip.addFile("My World!/data/map!.dat", QByteArray("map")));
        QVERIFY(zip.addFile("readme.txt", QByteArray("readme")));
        QVERIFY(zip.close());

        const auto extracted = MMCZip::extractDir(dir.filePath("world.zip"), "My World!/", dir.filePath("out"));
        QVERIFY(extracted.has_value());
        QCOMPARE(extracted->size(), 2);
        QCOMPARE(FS::read(dir.filePath("out/level.dat")), QByteArray("level"));
        QCOMPARE(FS::read(dir.filePath("out/data/map-.dat")), QByteArray("map"));
    }

    void folderWithSimilarNeighbours_data()
    {
        QTest::addColumn<QString>("folder");
        QTest::newRow("without slash") << "config";
        QTest::newRow("with slash") << "config/";
    }

    void folderWithSimilarNeighbours()
    {
        QFETCH(QString, folder);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        MMCZip::ArchiveWriter zip(dir.filePath("pack.zip"));
        QVERIFY(zip.open());
        QVERIFY(zip.addFile("config/a.cfg", QByteArray("a")));
        QVERIFY(zip.addFile("config2/b.cfg", QByteArray("b")));
        QVERIFY(zip.addFile("configs.txt", QByteArray("c")));
        QVERIFY(zip.close());

        const auto extracted = MMCZip::extractDir(dir.filePath("pack.zip"), folder, dir.filePath("out"));
        QVERIFY(extracted.has_value());
        QCOMPARE(QDir(dir.filePath("out")).entryList(QDir::AllEntries | QDir::NoDotAndDotDot), QStringList({ "a.cfg" }));
    }
};

QTEST_GUILESS_MAIN(ExtractDirTest)

#include "ExtractDir_test.moc"
