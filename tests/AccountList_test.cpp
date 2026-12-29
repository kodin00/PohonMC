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

#ifdef Q_OS_LINUX
#include <sys/resource.h>
#include <csignal>
#endif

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

    void test_failedSaveKeepsTheList()
    {
#ifndef Q_OS_LINUX
        QSKIP("Needs a limit for the size of written files");
#else
        const QByteArray contents = R"({"formatVersion": 3, "accounts": [{"type": "Offline"}, {"type": "Future"}]})";
        QTemporaryDir dir;
        const auto path = dir.filePath("accounts.json");
        FS::write(path, contents);

        AccountList list;
        list.setListFilePath(path, true);
        QVERIFY(list.loadList());

        // Every write fails now, like on a full disk.
        rlimit oldLimit{};
        QCOMPARE(getrlimit(RLIMIT_FSIZE, &oldLimit), 0);
        auto* const oldHandler = signal(SIGXFSZ, SIG_IGN);
        auto noWrites = oldLimit;
        noWrites.rlim_cur = 0;
        QCOMPARE(setrlimit(RLIMIT_FSIZE, &noWrites), 0);
        const bool saved = list.saveList();
        setrlimit(RLIMIT_FSIZE, &oldLimit);
        signal(SIGXFSZ, oldHandler);

        QVERIFY(!saved);
        QCOMPARE(files(dir), QStringList{ "accounts.json" });
        QCOMPARE(FS::read(path), contents);

        // The next save that works still keeps the original.
        QVERIFY(list.saveList());
        QCOMPARE(FS::read(dir.filePath("accounts.json.broken")), contents);
#endif
    }

    void test_skippedAccountsArePreserved_data()
    {
        QTest::addColumn<QByteArray>("contents");
        QTest::addColumn<int>("count");
        QTest::newRow("unknown type") << QByteArray(R"({"formatVersion": 3, "accounts": [{"type": "Offline"}, {"type": "Future"}]})") << 1;
        QTest::newRow("no type") << QByteArray(R"({"formatVersion": 3, "accounts": [{"typ": "MSA"}, {"type": "Offline"}]})") << 1;
        QTest::newRow("not an object") << QByteArray(R"({"formatVersion": 3, "accounts": [["MSA"]]})") << 0;
        QTest::newRow("accounts is an object") << QByteArray(R"({"formatVersion": 3, "accounts": {"type": "MSA"}})") << 0;
    }

    void test_skippedAccountsArePreserved()
    {
        QFETCH(QByteArray, contents);
        QFETCH(int, count);
        QTemporaryDir dir;
        const auto path = dir.filePath("accounts.json");
        FS::write(path, contents);

        AccountList list;
        list.setListFilePath(path, true);
        QVERIFY(list.loadList());
        QCOMPARE(list.count(), count);
        QCOMPARE(files(dir), QStringList{ "accounts.json" });

        QVERIFY(list.saveList());
        QVERIFY(list.saveList());
        QCOMPARE(files(dir), (QStringList{ "accounts.json", "accounts.json.broken" }));
        QCOMPARE(FS::read(dir.filePath("accounts.json.broken")), contents);
    }

    void test_validListIsReplaced_data()
    {
        QTest::addColumn<QByteArray>("contents");
        QTest::addColumn<int>("count");
        QTest::newRow("empty") << QByteArray(R"({"formatVersion": 3, "accounts": []})") << 0;
        QTest::newRow("all types") << QByteArray(
                                          R"({"formatVersion": 3, "accounts": [{"type": "MSA"}, {"type": "Ely"}, {"type": "Offline"}]})")
                                   << 3;
        QTest::newRow("incomplete profile") << QByteArray(R"({"formatVersion": 3, "accounts": [{"type": "MSA", "profile": {"id": "1"}}]})")
                                            << 1;
        QTest::newRow("same profile twice") << QByteArray(R"({"formatVersion": 3, "accounts": [
            {"type": "Offline", "profile": {"id": "1", "name": "a", "skin": {"id": "", "url": "", "variant": ""}, "capes": []}},
            {"type": "Offline", "profile": {"id": "1", "name": "a", "skin": {"id": "", "url": "", "variant": ""}, "capes": []}}]})")
                                            << 1;
    }

    void test_validListIsReplaced()
    {
        QFETCH(QByteArray, contents);
        QFETCH(int, count);
        QTemporaryDir dir;
        const auto path = dir.filePath("accounts.json");
        FS::write(path, contents);

        AccountList list;
        list.setListFilePath(path, true);
        QVERIFY(list.loadList());
        QCOMPARE(list.count(), count);
        QVERIFY(list.saveList());
        QCOMPARE(files(dir), QStringList{ "accounts.json" });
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
