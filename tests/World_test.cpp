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

#include <QSemaphore>
#include <QTemporaryDir>
#include <QTest>
#include <QThreadPool>

#include <FileSystem.h>
#include <GZip.h>
#include <archive/ArchiveWriter.h>
#include <minecraft/World.h>
#include <minecraft/WorldList.h>

class WorldTest : public QObject {
    Q_OBJECT

    // The smallest level.dat the launcher accepts: { Data: { LevelName: <name> } }
    static QByteArray levelDat(const QByteArray& name)
    {
        QByteArray nbt;
        nbt.append('\x0a').append(2, '\0');
        nbt.append('\x0a').append('\0').append('\x04').append("Data");
        nbt.append('\x08').append('\0').append('\x09').append("LevelName");
        nbt.append(static_cast<char>(name.size() >> 8)).append(static_cast<char>(name.size() & 0xff)).append(name);
        nbt.append(2, '\0');
        QByteArray compressed;
        GZip::zip(nbt, compressed);
        return compressed;
    }

    static void createWorld(const QString& path, const QByteArray& name) { FS::write(FS::PathCombine(path, "level.dat"), levelDat(name)); }

    static QStringList entries(const QString& path) { return QDir(path).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot); }

    QTemporaryDir m_dataHome;

   private slots:
    void initTestCase()
    {
        // A regular file in place of the data folder leaves no usable trash on Linux, so worlds are deleted for real.
        FS::write(m_dataHome.filePath("file"), "");
        qputenv("XDG_DATA_HOME", m_dataHome.filePath("file").toLocal8Bit());
    }

    void test_destroyKeepsLinkTarget()
    {
#ifdef Q_OS_WIN32
        QSKIP("Creating symbolic links needs extra privileges on Windows");
#else
        QTemporaryDir tmp;
        const auto target = tmp.filePath("real");
        const auto link = tmp.filePath("saves/link");
        createWorld(target, "Shared");
        FS::write(FS::PathCombine(target, "region/r.0.0.mca"), "region");
        QVERIFY(QDir().mkpath(tmp.filePath("saves")));
        QVERIFY(QFile::link(target, link));

        World world{ QFileInfo(link) };
        QVERIFY(world.isValid());
        const bool destroyed = world.destroy();

        QVERIFY(QFile::exists(FS::PathCombine(target, "level.dat")));
        QVERIFY(QFile::exists(FS::PathCombine(target, "region/r.0.0.mca")));
        QVERIFY(!QFileInfo(link).isSymLink());
        QVERIFY(destroyed);
#endif
    }

    void test_deleteWorldInFolderAfterRowsShifted()
    {
        QTemporaryDir saves;
        createWorld(saves.filePath("B"), "Bravo");
        WorldList list(saves.path(), nullptr);
        QVERIFY(list.update());
        QCOMPARE(list.size(), size_t(1));

        // A world that sorts before the chosen one appears while the user is still deciding.
        createWorld(saves.filePath("A"), "Alpha");
        QVERIFY(list.update());
        QCOMPARE(list.allWorlds().at(0).folderName(), QString("A"));

        QVERIFY(list.deleteWorldInFolder("B"));
        QCOMPARE(list.size(), size_t(1));
        QCOMPARE(entries(saves.path()), QStringList{ "A" });

        QVERIFY(!list.deleteWorldInFolder("B"));
        QCOMPARE(entries(saves.path()), QStringList{ "A" });
    }

    void test_sizeIsCalculated()
    {
        QTemporaryDir saves;
        createWorld(saves.filePath("A"), "Alpha");
        WorldList list(saves.path(), nullptr);
        QVERIFY(list.update());
        QTRY_COMPARE_WITH_TIMEOUT(list.allWorlds().at(0).bytes(), int64_t(levelDat("Alpha").size()), 15000);
    }

    void test_sizeCalculationOutlivesList()
    {
        QTemporaryDir saves;
        createWorld(saves.filePath("A"), "Alpha");

        // Occupy the only pool thread so the calculation cannot start before the list is gone.
        auto* pool = QThreadPool::globalInstance();
        const int oldThreadCount = pool->maxThreadCount();
        pool->setMaxThreadCount(1);
        QSemaphore gate;
        pool->start([&gate] { gate.acquire(); });
        {
            WorldList list(saves.path(), nullptr);
            list.update();
        }
        gate.release();
        pool->waitForDone();
        pool->setMaxThreadCount(oldThreadCount);
        QCoreApplication::processEvents();
    }

    void test_installZip()
    {
        QTemporaryDir tmp;
        const auto zipPath = tmp.filePath("world.zip");
        MMCZip::ArchiveWriter zip(zipPath);
        QVERIFY(zip.open());
        QVERIFY(zip.addFile("inner/level.dat", levelDat("Original")));
        QVERIFY(zip.addFile("inner/region/r.0.0.mca", QByteArray("region")));
        QVERIFY(zip.close());
        const auto saves = tmp.filePath("saves");

        World world{ QFileInfo(zipPath) };
        QVERIFY(world.isValid());
        QVERIFY(world.install(saves, "New name"));

        QCOMPARE(entries(saves), QStringList{ "New name" });
        QVERIFY(QFile::exists(FS::PathCombine(saves, "New name", "region/r.0.0.mca")));
        World installed{ QFileInfo(FS::PathCombine(saves, "New name")) };
        QVERIFY(installed.isValid());
        QCOMPARE(installed.name(), QString("New name"));
    }

    void test_zipWithUnreadableLevelDatIsInvalid()
    {
        QTemporaryDir tmp;
        const auto zipPath = tmp.filePath("world.zip");
        MMCZip::ArchiveWriter zip(zipPath);
        QVERIFY(zip.open());
        QVERIFY(zip.addFile("level.dat", QByteArray("this is not NBT data")));
        QVERIFY(zip.close());

        QVERIFY(!World{ QFileInfo(zipPath) }.isValid());
    }

    void test_failedZipInstallLeavesNothingBehind()
    {
        QTemporaryDir tmp;
        const auto zipPath = tmp.filePath("world.zip");
        MMCZip::ArchiveWriter zip(zipPath);
        QVERIFY(zip.open());
        QVERIFY(zip.addFile("level.dat", levelDat("Original")));
        QVERIFY(zip.addFile("region/r.0.0.mca", QByteArray("region")));
        QVERIFY(zip.addFile("../evil", QByteArray("evil")));
        QVERIFY(zip.close());
        const auto saves = tmp.filePath("saves");
        createWorld(FS::PathCombine(saves, "Other"), "Other");

        World world{ QFileInfo(zipPath) };
        QVERIFY(world.isValid());
        QVERIFY(!world.install(saves));

        QCOMPARE(entries(saves), QStringList{ "Other" });
    }

    void test_failedFolderInstallLeavesNothingBehind()
    {
        QTemporaryDir tmp;
        const auto source = tmp.filePath("source");
        const auto saves = tmp.filePath("saves");
        createWorld(source, "Original");
        World world{ QFileInfo(source) };
        QVERIFY(world.isValid());

        QVERIFY(QDir(source).removeRecursively());
        QVERIFY(!world.install(saves));
        QCOMPARE(entries(saves), QStringList{});
    }

    // The running game keeps session.lock locked, which makes it unreadable on Windows
    void test_folderInstallLeavesOutLock()
    {
        QTemporaryDir tmp;
        const auto source = tmp.filePath("source");
        const auto saves = tmp.filePath("saves");
        createWorld(source, "Original");
        FS::write(FS::PathCombine(source, "session.lock"), "lock");
        FS::write(FS::PathCombine(source, "region/r.0.0.mca"), "region");

        World world{ QFileInfo(source) };
        QVERIFY(world.install(saves));
        QCOMPARE(entries(FS::PathCombine(saves, "Original")), QStringList({ "level.dat", "region" }));
        QVERIFY(QFile::exists(FS::PathCombine(saves, "Original", "region/r.0.0.mca")));
        QVERIFY(QFile::exists(FS::PathCombine(source, "session.lock")));
    }

    void test_rename()
    {
        QTemporaryDir saves;
        createWorld(saves.filePath("Old"), "Old");
        World world{ QFileInfo(saves.filePath("Old")) };
        QVERIFY(world.rename("New"));
        QCOMPARE(entries(saves.path()), QStringList{ "New" });
        QCOMPARE(World{ QFileInfo(saves.filePath("New")) }.name(), QString("New"));
    }

    void test_renameReportsUnwritableLevelDat()
    {
        QTemporaryDir saves;
        createWorld(saves.filePath("Old"), "Old");
        const auto levelDatPath = saves.filePath("Old/level.dat");
        QVERIFY(QFile::setPermissions(levelDatPath, QFile::ReadOwner | QFile::ReadUser));
        if (QFileInfo(levelDatPath).isWritable()) {
            QSKIP("File permissions do not apply to this user");
        }

        World world{ QFileInfo(saves.filePath("Old")) };
        const bool renamed = world.rename("New");
        const auto folders = entries(saves.path());
        QFile::setPermissions(levelDatPath, QFile::ReadOwner | QFile::WriteOwner);

        QVERIFY(!renamed);
        QCOMPARE(world.name(), QString("Old"));
        QCOMPARE(folders, QStringList{ "Old" });
    }

    void test_renameReportsFailedFolderRename()
    {
        QTemporaryDir saves;
        createWorld(saves.filePath("Old"), "Old");
        World world{ QFileInfo(saves.filePath("Old")) };
        // No supported file system allows a folder name this long.
        QVERIFY(!world.rename(QString(300, 'x')));
        QCOMPARE(entries(saves.path()), QStringList{ "Old" });
    }

    void test_deleteWorldsKeepsFailedRows()
    {
        QTemporaryDir saves;
        for (const auto* name : { "A", "B", "C" }) {
            createWorld(saves.filePath(name), name);
        }
        WorldList list(saves.path(), nullptr);
        QVERIFY(list.update());
        QCOMPARE(list.size(), size_t(3));

        // An invalid world refuses to be destroyed.
        list[1] = World{ QFileInfo(saves.filePath("missing")) };
        QVERIFY(!list.deleteWorlds(0, 2));
        QCOMPARE(list.size(), size_t(1));
        QCOMPARE(list.allWorlds().at(0).folderName(), QString("missing"));
        QCOMPARE(entries(saves.path()), QStringList{ "B" });

        QVERIFY(list.update());
        QVERIFY(list.deleteWorlds(0, 0));
        QVERIFY(list.empty());
        QCOMPARE(entries(saves.path()), QStringList{});
    }
};

QTEST_GUILESS_MAIN(WorldTest)

#include "World_test.moc"
