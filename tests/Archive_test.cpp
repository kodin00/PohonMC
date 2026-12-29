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

#include <QDirIterator>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <FileSystem.h>
#include <MMCZip.h>
#include <archive/ArchiveReader.h>
#include <archive/ArchiveWriter.h>
#include <archive/ExportToZipTask.h>
#include <archive/ExtractZipTask.h>

#ifdef Q_OS_UNIX
#include <signal.h>
#include <sys/resource.h>
#endif

namespace {
using Entries = QList<std::pair<QString, QByteArray>>;

bool writeZip(const QString& path, const Entries& entries)
{
    MMCZip::ArchiveWriter zip(path);
    if (!zip.open()) {
        return false;
    }
    for (const auto& [name, data] : entries) {
        if (!zip.addFile(name, data)) {
            return false;
        }
    }
    return zip.close();
}

QByteArray readFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QStringList filesIn(const QString& root)
{
    QStringList files;
    QDirIterator it(root, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        files << QDir(root).relativeFilePath(it.next());
    }
    files.sort();
    return files;
}

#ifdef Q_OS_UNIX
rlimit s_fileSizeLimit{};

void restoreFileSizeLimit(int)
{
    setrlimit(RLIMIT_FSIZE, &s_fileSizeLimit);
}

// Makes the first write past the given file size fail. The limit is lifted at that moment, because on a full disk
// libarchive can still extend the file to its full size with ftruncate afterwards.
class FailingWrite {
   public:
    explicit FailingWrite(rlim_t maxFileSize)
    {
        getrlimit(RLIMIT_FSIZE, &s_fileSizeLimit);
        m_oldHandler = signal(SIGXFSZ, &restoreFileSizeLimit);
        auto limit = s_fileSizeLimit;
        limit.rlim_cur = maxFileSize;
        m_active = setrlimit(RLIMIT_FSIZE, &limit) == 0;
    }
    ~FailingWrite()
    {
        setrlimit(RLIMIT_FSIZE, &s_fileSizeLimit);
        signal(SIGXFSZ, m_oldHandler);
    }
    bool isActive() const { return m_active; }

   private:
    void (*m_oldHandler)(int) = SIG_DFL;
    bool m_active = false;
};
#endif

bool runTask(Task& task)
{
    QSignalSpy finished(&task, &Task::finished);
    task.start();
    if (!task.isFinished() && !finished.wait(30000)) {
        return false;
    }
    return task.wasSuccessful();
}
}  // namespace

class ArchiveTest : public QObject {
    Q_OBJECT

   private slots:
    void test_extractDir_failsWhenDiskIsFull()
    {
#ifndef Q_OS_UNIX
        QSKIP("There is no portable way to make a write fail here");
#else
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString zip = tempDir.filePath("big.zip");
        const QString target = tempDir.filePath("out");
        QVERIFY(writeZip(zip, { { "small.txt", "small" }, { "big.bin", QByteArray(1024 * 1024, 'x') } }));
        QVERIFY(QDir().mkpath(target));

        std::optional<QStringList> extracted;
        {
            FailingWrite failingWrite(64 * 1024);
            QVERIFY(failingWrite.isActive());
            extracted = MMCZip::extractDir(zip, target);
        }
        QVERIFY(!extracted.has_value());
        QCOMPARE(filesIn(target), QStringList());

        extracted = MMCZip::extractDir(zip, target);
        QVERIFY(extracted.has_value());
        QCOMPARE(readFile(FS::PathCombine(target, "big.bin")).size(), 1024 * 1024);
#endif
    }

    void test_damagedArchive_data()
    {
        QTest::addColumn<int>("keepAfterMatch");
        QTest::addColumn<QByteArray>("replacement");

        // each row damages the archive at its fourth local file header
        QTest::newRow("cut before a header") << 0 << QByteArray();
        QTest::newRow("cut inside a header") << 10 << QByteArray();
        QTest::newRow("overwritten header") << -1 << QByteArray("JUNK");
    }

    void test_damagedArchive()
    {
        QFETCH(int, keepAfterMatch);
        QFETCH(QByteArray, replacement);

        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString zip = tempDir.filePath("pack.zip");
        const QString target = tempDir.filePath("out");
        QVERIFY(QDir().mkpath(target));
        Entries entries;
        for (int i = 0; i < 6; i++) {
            entries.append({ QString("file%1.txt").arg(i), QByteArray("contents") });
        }
        QVERIFY(writeZip(zip, entries));
        QVERIFY(MMCZip::ArchiveReader(zip).collectFiles());
        auto data = readFile(zip);

        const QByteArray header("PK\x03\x04", 4);
        qsizetype position = -1;
        for (int i = 0; i < 4; i++) {
            position = data.indexOf(header, position + 1);
            QVERIFY(position >= 0);
        }
        if (keepAfterMatch >= 0) {
            data.truncate(position + keepAfterMatch);
        } else {
            data.replace(position, replacement.size(), replacement);
        }
        const QString damagedZip = tempDir.filePath("damaged.zip");
        FS::write(damagedZip, data);

        MMCZip::ArchiveReader reader(damagedZip);
        QVERIFY(!reader.collectFiles());
        QVERIFY(!MMCZip::extractDir(damagedZip, target).has_value());
        QCOMPARE(filesIn(target), QStringList());

        // a callback that found what it needs before the damage is not affected
        QString found;
        QVERIFY(MMCZip::ArchiveReader(damagedZip).parse([&found](MMCZip::ArchiveReader::File* file, bool& stop) {
            found = file->filename();
            stop = true;
            return true;
        }));
        QCOMPARE(found, QString("file0.txt"));

        QCOMPARE(MMCZip::extractDir(zip, target).value_or(QStringList()).size(), 6);
    }

    void test_inconsistentHeaderDoesNotEndArchive()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString zip = tempDir.filePath("pack.zip");
        QVERIFY(writeZip(zip, { { "a.txt", "a" }, { "b.txt", "b" }, { "c.txt", "c" } }));
        auto data = readFile(zip);
        const QByteArray header("PK\x03\x04", 4);
        const auto second = data.indexOf(header, 1);
        QVERIFY(second > 0);
        // The checksum no longer matches the one in the central directory. libarchive only warns about that.
        data[second + 14] = 1;
        FS::write(zip, data);

        MMCZip::ArchiveReader reader(zip);
        QVERIFY(reader.collectFiles());
        QCOMPARE(reader.getFiles(), QStringList({ "a.txt", "b.txt", "c.txt" }));
        QVERIFY(reader.goToFile("c.txt"));
    }

    void test_extractDir_failsOnWrongChecksum()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString zip = tempDir.filePath("pack.zip");
        const QString target = tempDir.filePath("out");
        QVERIFY(QDir().mkpath(target));
        QVERIFY(writeZip(zip, { { "a.txt", "contents a" }, { "b.txt", "contents b" } }));
        auto data = readFile(zip);
        const auto centralHeader = data.indexOf(QByteArray("PK\x01\x02", 4));
        QVERIFY(centralHeader > 0);
        data[centralHeader + 16] = static_cast<char>(~data.at(centralHeader + 16));
        FS::write(zip, data);

        QVERIFY(!MMCZip::extractDir(zip, target).has_value());
        QCOMPARE(filesIn(target), QStringList());
    }

    void test_failedExtraction_removesFilesAfterFolders()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString zip = tempDir.filePath("pack.zip");
        const QString target = tempDir.filePath("out");
        QVERIFY(QDir().mkpath(target));
        QVERIFY(writeZip(zip, { { "mods/", {} }, { "mods/a.jar", "a" }, { "mods/b.jar", "b" }, { "../outside.txt", "c" } }));

        QVERIFY(!MMCZip::extractDir(zip, target).has_value());
        QCOMPARE(filesIn(target), QStringList());
    }

    void test_export_containsEveryFile()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString source = tempDir.filePath("source");
        const QString output = tempDir.filePath("out.zip");
        QFileInfoList files;
        for (const auto* name : { "a.txt", "mods/b.jar", "config/c.cfg" }) {
            const QString path = FS::PathCombine(source, name);
            FS::write(path, name);
            files.append(QFileInfo(path));
        }

        MMCZip::ExportToZipTask task(output, source, files, "pack/");
        task.addExtraFile("extra.json", "{}");
        QVERIFY2(runTask(task), qPrintable(task.failReason()));

        MMCZip::ArchiveReader reader(output);
        QVERIFY(reader.collectFiles());
        auto exported = reader.getFiles();
        exported.sort();
        QCOMPARE(exported, QStringList({ "extra.json", "pack/a.txt", "pack/config/c.cfg", "pack/mods/b.jar" }));
    }

    void test_failedExport_removesOutput()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString source = tempDir.filePath("source");
        const QString output = tempDir.filePath("out.zip");
        const QString existing = FS::PathCombine(source, "a.txt");
        const QString missing = FS::PathCombine(source, "missing.txt");
        FS::write(existing, "a");

        MMCZip::ExportToZipTask task(output, source, { QFileInfo(existing), QFileInfo(missing) });
        QVERIFY(!runTask(task));
        QVERIFY(task.isFinished());
        QVERIFY(!QFileInfo::exists(output));
#ifdef Q_OS_LINUX
        // Windows can not remove a file that is still open. Linux can, so look at the open files of this process.
        const QDir openFiles("/proc/self/fd");
        for (const auto& entry : openFiles.entryList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot)) {
            const auto target = QFile::symLinkTarget(openFiles.filePath(entry));
            QVERIFY2(!target.startsWith(output), qPrintable(target));
        }
#endif
    }

    void test_extractTask_takesOnlyTheRootFolder_data()
    {
        QTest::addColumn<QString>("root");
        QTest::addColumn<QStringList>("expected");

        QTest::newRow("folder") << "pack" << QStringList{ "instance.cfg", "mods/a.jar" };
        QTest::newRow("folder with slash") << "pack/" << QStringList{ "instance.cfg", "mods/a.jar" };
        QTest::newRow("nested folder") << "pack/mods" << QStringList{ "a.jar" };
        QTest::newRow("everything") << "" << QStringList{ "pack/instance.cfg", "pack/mods/a.jar", "pack2/b.txt", "packed.txt" };
    }

    void test_extractTask_takesOnlyTheRootFolder()
    {
        QFETCH(QString, root);
        QFETCH(QStringList, expected);

        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString zip = tempDir.filePath("pack.zip");
        const QString target = tempDir.filePath("out");
        QVERIFY(QDir().mkpath(target));
        QVERIFY(writeZip(
            zip,
            { { "pack/", {} }, { "pack/instance.cfg", "a" }, { "pack/mods/a.jar", "b" }, { "pack2/b.txt", "c" }, { "packed.txt", "d" } }));

        MMCZip::ExtractZipTask task(zip, QDir(target), root);
        QVERIFY2(runTask(task), qPrintable(task.failReason()));
        QCOMPARE(filesIn(target), expected);
    }
};

QTEST_GUILESS_MAIN(ArchiveTest)

#include "Archive_test.moc"
