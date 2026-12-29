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
#include <QTemporaryDir>
#include <QTest>

#include "Exception.h"
#include "FileSystem.h"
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

    void damagedManifestIsNotLoaded_data()
    {
        QTest::addColumn<QByteArray>("content");

        const QJsonObject manifest{ { "manifestType", "minecraftModpack" },
                                    { "manifestVersion", 1 },
                                    { "minecraft", QJsonObject{ { "version", "1.21" } } },
                                    { "files", QJsonArray{ QJsonObject{} } } };
        const auto json = QJsonDocument(manifest).toJson();
        QTest::newRow("truncated") << json.left(json.size() / 2);
        QTest::newRow("broken file entry") << json;
    }

    void damagedManifestIsNotLoaded()
    {
        QFETCH(QByteArray, content);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        FS::write(dir.filePath("manifest.json"), content);

        Flame::Manifest manifest;
        QVERIFY_THROWS_EXCEPTION(Exception, Flame::loadManifest(manifest, dir.filePath("manifest.json")));
        QVERIFY(!manifest.is_loaded);
    }

    void loadsFileVersions_data()
    {
        QTest::addColumn<QList<int>>("ids");

        QTest::newRow("one file") << QList<int>{ 7 };
        QTest::newRow("two files") << QList<int>{ 7, 8 };
    }

    void loadsFileVersions()
    {
        QFETCH(QList<int>, ids);

        // The reply has a list for any number of files
        QJsonArray data;
        for (int id : ids) {
            data.append(QJsonObject{ { "id", id },
                                     { "modId", id * 10 },
                                     { "fileDate", "2026-01-01T00:00:00Z" },
                                     { "displayName", "Example" },
                                     { "fileName", QString("example-%1.jar").arg(id) },
                                     { "releaseType", 1 },
                                     { "gameVersions", QJsonArray{ "1.21" } } });
        }

        auto files = filesWithIds(ids);
        Flame::loadFileVersions(files, QJsonDocument(QJsonObject{ { "data", data } }));

        QCOMPARE(files.keys(), ids);
        for (int id : ids) {
            QCOMPARE(files[id].version.fileName, QString("example-%1.jar").arg(id));
            QCOMPARE(files[id].targetFolder, QString("mods"));
        }
    }
};

QTEST_GUILESS_MAIN(FlamePackManifestTest)

#include "FlamePackManifest_test.moc"
