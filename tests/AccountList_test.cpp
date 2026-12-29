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

#include <FileSystem.h>
#include <minecraft/auth/AccountList.h>

class AccountListTest : public QObject {
    Q_OBJECT

    static QStringList files(const QTemporaryDir& dir) { return QDir(dir.path()).entryList(QDir::Files | QDir::Hidden, QDir::Name); }

   private slots:
    void test_damagedListIsPreserved_data()
    {
        QTest::addColumn<QByteArray>("contents");
        QTest::newRow("trailing comma") << QByteArray(R"({"formatVersion": 3, "accounts": [{"type": "MSA"},]})");
        QTest::newRow("root is an array") << QByteArray(R"([{"type": "MSA"}])");
    }

    void test_damagedListIsPreserved()
    {
        QFETCH(QByteArray, contents);
        QTemporaryDir dir;
        const auto path = dir.filePath("accounts.json");
        FS::write(path, contents);

        for (int start = 0; start < 2; start++) {
            AccountList list;
            list.setListFilePath(path, true);
            QVERIFY(!list.loadList());
            // Starting the launcher alone must not move the file, so it can still be repaired by hand.
            QCOMPARE(files(dir), QStringList{ "accounts.json" });
        }

        AccountList list;
        list.setListFilePath(path, true);
        QVERIFY(!list.loadList());
        QVERIFY(list.saveList());
        QCOMPARE(files(dir), (QStringList{ "accounts.json", "accounts.json.broken" }));
        QCOMPARE(FS::read(dir.filePath("accounts.json.broken")), contents);

        // Later saves replace the good file as usual.
        QVERIFY(list.saveList());
        QCOMPARE(files(dir), (QStringList{ "accounts.json", "accounts.json.broken" }));

        // A second accident does not replace the first copy.
        FS::write(path, "{");
        AccountList second;
        second.setListFilePath(path, true);
        QVERIFY(!second.loadList());
        QVERIFY(second.saveList());
        QCOMPARE(FS::read(dir.filePath("accounts.json.broken")), contents);
        QCOMPARE(FS::read(dir.filePath("accounts.json.broken(1)")), QByteArray("{"));

        AccountList reloaded;
        reloaded.setListFilePath(path, true);
        QVERIFY(reloaded.loadList());
    }

    void test_unknownFormatIsPreserved()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("accounts.json");
        for (const auto* contents : { R"({"formatVersion": 98})", R"({"formatVersion": 99})" }) {
            FS::write(path, contents);
            AccountList list;
            list.setListFilePath(path, true);
            QVERIFY(!list.loadList());
            QVERIFY(list.saveList());
        }
        QCOMPARE(files(dir), (QStringList{ "accounts-old.json", "accounts-old.json(1)", "accounts.json" }));
        QCOMPARE(FS::read(dir.filePath("accounts-old.json")), QByteArray(R"({"formatVersion": 98})"));
        QCOMPARE(FS::read(dir.filePath("accounts-old.json(1)")), QByteArray(R"({"formatVersion": 99})"));
    }
};

QTEST_GUILESS_MAIN(AccountListTest)

#include "AccountList_test.moc"
