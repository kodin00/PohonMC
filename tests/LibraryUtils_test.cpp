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

#include <QFileInfo>
#include <QRegularExpression>
#include <QTest>

#include <LibraryUtils.h>

class LibraryUtilsTest : public QObject {
    Q_OBJECT

   private slots:
    void initTestCase()
    {
#ifndef __GLIBC__
        QSKIP("Only implemented for glibc");
#endif
    }

    void test_findSystemLibrary()
    {
        const auto path = LibraryUtils::find("libc.so.6");
        QVERIFY(path.endsWith("/libc.so.6"));
        QVERIFY(QFileInfo::exists(path));
    }

    void test_findMissingLibrary()
    {
        // memory of this size is unmapped as soon as it is freed, so this crashes when the name does not live long enough
        const QString name(1024 * 1024, 'x');
        QTest::ignoreMessage(QtCriticalMsg, QRegularExpression("dlopen"));
        QCOMPARE(LibraryUtils::find(name), QString());
    }
};

QTEST_GUILESS_MAIN(LibraryUtilsTest)

#include "LibraryUtils_test.moc"
