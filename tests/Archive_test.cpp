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
#include <QTemporaryDir>
#include <QTest>

#include <FileSystem.h>
#include <MMCZip.h>
#include <archive/ArchiveWriter.h>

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
};

QTEST_GUILESS_MAIN(ArchiveTest)

#include "Archive_test.moc"
