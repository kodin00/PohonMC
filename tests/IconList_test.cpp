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
#include <QFile>
#include <QImage>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>

#include "icons/IconList.h"

class IconListTest : public QObject {
    Q_OBJECT

    static bool writeIcon(const QString& path)
    {
        QImage image(16, 16, QImage::Format_ARGB32);
        image.fill(Qt::green);
        return image.save(path, "PNG");
    }

   private slots:
    void subfolderChangeKeepsRoot()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QDir dir(temp.path());
        QVERIFY(dir.mkpath("icons/sub"));
        QVERIFY(writeIcon(dir.filePath("icons/root.png")));
        QVERIFY(writeIcon(dir.filePath("icons/sub/one.png")));

        IconList list({}, dir.filePath("icons"));
        const auto directory = list.getDirectory();
        QVERIFY(list.icon("root"));
        QVERIFY(list.icon("one"));

        // move the finished file in, so that the watcher never sees a half written image
        QVERIFY(writeIcon(dir.filePath("two.png")));
        QVERIFY(QFile::rename(dir.filePath("two.png"), dir.filePath("icons/sub/two.png")));

        QTRY_VERIFY_WITH_TIMEOUT(list.icon("two"), 20000);
        QCOMPARE(list.getDirectory(), directory);
        QVERIFY(list.icon("root"));
        QVERIFY(list.icon("one"));
    }

    void failedInstallIsLogged()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QDir dir(temp.path());
        QVERIFY(dir.mkpath("icons"));
        QVERIFY(writeIcon(dir.filePath("icons/taken.png")));
        QVERIFY(writeIcon(dir.filePath("taken.png")));

        IconList list({}, dir.filePath("icons"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("^Failed to install icon .*taken\\.png"));
        list.installIcon(dir.filePath("taken.png"), {});
    }
};

QTEST_MAIN(IconListTest)

#include "IconList_test.moc"
