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

#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QTemporaryDir>
#include <QTest>

#include <net/HttpMetaCache.h>
#include <net/NetUtils.h>

class HttpMetaCacheTest : public QObject {
    Q_OBJECT

    static void write(const QString& path, const QByteArray& data)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(data), data.size());
    }

    static void store(HttpMetaCache& cache, const QString& name)
    {
        auto entry = cache.resolveEntry("base", name);
        QVERIFY(entry);
        QVERIFY(entry->isStale());
        write(entry->getFullPath(), "content");
        entry->setMD5Sum("9a0364b9e99bb480dd25e1f0284c8555");
        entry->setETag("tag");
        entry->makeEternal(true);
        entry->setStale(false);
        QVERIFY(cache.updateEntry(entry));
    }

    static void verifyStored(const QString& index, const QString& base, const QString& name)
    {
        HttpMetaCache cache(index);
        cache.addBase("base", base);
        cache.Load();
        auto entry = cache.resolveEntry("base", name);
        QVERIFY(entry);
        QVERIFY(!entry->isStale());
        QCOMPARE(entry->getETag(), QString("tag"));
    }

   private slots:
    void test_entriesSurviveARestart()
    {
        QTemporaryDir dir;
        const auto index = dir.filePath("index.json");
        {
            HttpMetaCache cache(index);
            cache.addBase("base", dir.path());
            store(cache, "file");
        }
        verifyStored(index, dir.path(), "file");
    }

    void test_changedFileIsStale()
    {
        QTemporaryDir dir;
        const auto index = dir.filePath("index.json");
        HttpMetaCache cache(index);
        cache.addBase("base", dir.path());
        store(cache, "changed");
        store(cache, "removed");

        write(dir.filePath("changed"), "something else");
        QVERIFY(QFile::remove(dir.filePath("removed")));

        QVERIFY(cache.resolveEntry("base", "changed")->isStale());
        QVERIFY(cache.resolveEntry("base", "removed")->isStale());
    }

    void test_expiresHeader_data()
    {
        QTest::addColumn<QByteArray>("header");
        QTest::addColumn<qint64>("seconds");

        const auto now = QDateTime::currentDateTimeUtc();
        const auto header = [now](qint64 seconds) {
            return QLocale::c().toString(now.addSecs(seconds), "ddd, dd MMM yyyy HH:mm:ss 'GMT'").toLatin1();
        };
        QTest::newRow("in an hour") << header(3600) << qint64(3600);
        QTest::newRow("in a year") << header(365 * 24 * 3600) << qint64(365 * 24 * 3600);
        QTest::newRow("in the past") << header(-3600) << qint64(-3600);
        QTest::newRow("zero") << QByteArray("0") << qint64(0);
        QTest::newRow("minus one") << QByteArray("-1") << qint64(0);
        QTest::newRow("empty") << QByteArray() << qint64(0);
        QTest::newRow("unknown format") << QByteArray("2099-01-01T00:00:00Z") << qint64(0);
    }

    void test_expiresHeader()
    {
        QFETCH(QByteArray, header);
        QFETCH(qint64, seconds);

        const auto actual = Net::secondsUntil(header);
        QVERIFY2(qAbs(actual - seconds) <= 30, qPrintable(QString::number(actual)));
    }

    /// The file is used until the date that the server named, and requested again after it.
    void test_expiredFileIsStale()
    {
        QTemporaryDir dir;
        HttpMetaCache cache(dir.filePath("index.json"));
        cache.addBase("base", dir.path());
        store(cache, "file");
        auto entry = cache.resolveEntry("base", "file");
        const auto inAnHour = QDateTime::currentDateTimeUtc().addSecs(3600);
        entry->makeEternal(false);
        entry->setMaximumAge(Net::secondsUntil(QLocale::c().toString(inAnHour, "ddd, dd MMM yyyy HH:mm:ss 'GMT'").toLatin1()));
        QVERIFY(!cache.resolveEntry("base", "file")->isStale());

        QFile file(dir.filePath("file"));
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(-7200), QFileDevice::FileModificationTime));
        file.close();
        QVERIFY(cache.resolveEntry("base", "file")->isStale());
    }

    void test_damagedIndex_data()
    {
        QTest::addColumn<QByteArray>("content");

        QTest::newRow("empty") << QByteArray();
        QTest::newRow("cut off") << QByteArray("{\"version\":\"1\",\"entries\":[{\"base\":\"base\",\"path\":\"fi");
        QTest::newRow("zeros") << QByteArray(4096, '\0');
        QTest::newRow("not an object") << QByteArray("[1, 2, 3]");
        QTest::newRow("unknown version") << QByteArray("{\"version\":\"2\",\"entries\":[{\"base\":\"base\",\"path\":\"file\"}]}");
        QTest::newRow("entries of a wrong type") << QByteArray("{\"version\":\"1\",\"entries\":{\"base\":\"base\"}}");
        QTest::newRow("useless entries") << QByteArray(
            "{\"version\":\"1\",\"entries\":[null,7,[],{},{\"base\":\"base\"},{\"base\":\"other\",\"path\":\"file\"}]}");
        QTest::newRow("fields of a wrong type") << QByteArray(
            "{\"version\":\"1\",\"entries\":[{\"base\":\"base\",\"path\":\"file\",\"md5sum\":1,\"etag\":{},\"eternal\":\"x\"}]}");
    }

    /// A damaged index must cost no more than new downloads.
    void test_damagedIndex()
    {
        QFETCH(QByteArray, content);
        QTemporaryDir dir;
        const auto index = dir.filePath("index.json");
        write(index, content);
        write(dir.filePath("file"), "old content");
        {
            HttpMetaCache cache(index);
            cache.addBase("base", dir.path());
            cache.Load();
            store(cache, "file");
        }
        verifyStored(index, dir.path(), "file");
    }
};

QTEST_GUILESS_MAIN(HttpMetaCacheTest)

#include "HttpMetaCache_test.moc"
