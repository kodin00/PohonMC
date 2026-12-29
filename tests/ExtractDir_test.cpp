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
};

QTEST_GUILESS_MAIN(ExtractDirTest)

#include "ExtractDir_test.moc"
