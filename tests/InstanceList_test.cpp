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

#include <QFileSystemWatcher>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>

#include <FileSystem.h>
#include <InstanceList.h>
#include <InstanceTask.h>
#include <settings/INISettingsObject.h>
#include <settings/Setting.h>

// Replaces an instance. Finishing more than once stands in for the commit retries, without the time between them.
class OverrideTask : public InstanceTask {
   public:
    OverrideTask(const QString& target, int attempts) : m_attempts(attempts)
    {
        setName(target);
        setOverride(true, target);
    }

   protected:
    void executeTask() override
    {
        FS::write(FS::PathCombine(m_stagingPath, "payload"), "");
        for (int attempt = 0; attempt < m_attempts; attempt++) {
            emit succeeded();
        }
    }

   private:
    int m_attempts;
};

class InstanceListTest : public QObject {
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<INISettingsObject> m_settings;

    QString path(const QString& name) const { return FS::PathCombine(QFileInfo(m_dir->path()).canonicalFilePath(), name); }

    static void createInstance(const QString& instDir, const QString& id)
    {
        FS::write(FS::PathCombine(instDir, id, "instance.cfg"),
                  "[General]\nConfigVersion=1.2\nInstanceType=Test\nname=" + id.toUtf8() + "\n");
    }

    void changeFolder(InstanceList& list, const QString& folder)
    {
        list.on_InstFolderChanged(*m_settings->getSetting("ShowConsole"), folder);
    }

   private slots:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        m_settings = std::make_unique<INISettingsObject>(path("launcher.cfg"));
        for (const auto* name :
             { "ShowGameTime", "RecordGameTime", "PreLaunchCommand", "WrapperCommand", "PostExitCommand", "ShowConsole", "AutoCloseConsole",
               "ShowConsoleOnError", "LogPrePostOutput", "ConsoleMaxLines", "ConsoleOverflowStop" }) {
            m_settings->registerSetting(name, QVariant());
        }

        // Keep trashed instances out of the real trash on Linux.
        QVERIFY(QDir().mkpath(path("data")));
        qputenv("XDG_DATA_HOME", path("data").toLocal8Bit());
    }

    void test_damagedGroupsArePreserved_data()
    {
        QTest::addColumn<QByteArray>("contents");
        QTest::newRow("trailing comma") << QByteArray(R"({"formatVersion": "1", "groups": {"G": {"instances": ["one"]},}})");
        QTest::newRow("root is an array") << QByteArray(R"(["one"])");
        QTest::newRow("unknown version") << QByteArray(R"({"formatVersion": "2", "groups": {"G": {"instances": ["one"]}}})");
        QTest::newRow("groups is an array") << QByteArray(R"({"formatVersion": "1", "groups": ["one"]})");
    }

    void test_damagedGroupsArePreserved()
    {
        QFETCH(QByteArray, contents);
        const auto groupFile = path("instances/instgroups.json");
        const auto brokenFile = path("instances/instgroups.json.broken");
        createInstance(path("instances"), "one");
        createInstance(path("instances"), "two");
        FS::write(groupFile, contents);

        InstanceList list(m_settings.get(), path("instances"));
        list.loadList();
        QCOMPARE(list.count(), 2);
        QVERIFY(!QFile::exists(brokenFile));

        list.setInstanceGroup("two", "New");
        QVERIFY(QFile::exists(brokenFile));
        QCOMPARE(FS::read(brokenFile), contents);
        list.setInstanceGroup("one", "New");
        QCOMPARE(FS::read(brokenFile), contents);
        QVERIFY(!QFile::exists(brokenFile + "(1)"));

        InstanceList reloaded(m_settings.get(), path("instances"));
        reloaded.loadList();
        QCOMPARE(reloaded.getInstanceGroup("one"), QString("New"));
        QCOMPARE(reloaded.getInstanceGroup("two"), QString("New"));
    }

    void test_changeToMissingFolderCreatesIt()
    {
        InstanceList list(m_settings.get(), path("old"));
        list.loadList();
        changeFolder(list, path("new/nested"));
        QVERIFY(QFileInfo(path("new/nested")).isDir());

        const auto staged = list.getStagedInstancePath();
        QVERIFY2(QFileInfo(staged).canonicalFilePath().startsWith(path("new/nested") + '/'), qPrintable(staged));
        FS::deletePath(staged);
    }

    void test_changeToImpossibleFolderKeepsTheOldOne()
    {
        createInstance(path("old"), "one");
        FS::write(path("file"), "");
        InstanceList list(m_settings.get(), path("old"));
        list.loadList();
        changeFolder(list, path("file/nested"));

        QCOMPARE(list.count(), 1);
        const auto staged = list.getStagedInstancePath();
        QVERIFY2(QFileInfo(staged).canonicalFilePath().startsWith(path("old") + '/'), qPrintable(staged));
        FS::deletePath(staged);
    }

    void test_changeFolderInvalidatesInstances()
    {
        createInstance(path("old"), "one");
        createInstance(path("old"), "two");
        createInstance(path("new"), "three");
        InstanceList list(m_settings.get(), path("old"));
        list.loadList();
        QCOMPARE(list.count(), 2);

        int gone = 0;
        for (int i = 0; i < list.count(); i++) {
            connect(list.at(i), &BaseInstance::statusChanged, this, [&gone](BaseInstance::Status, BaseInstance::Status status) {
                if (status == BaseInstance::Status::Gone)
                    gone++;
            });
        }
        int lastRemoved = -1;
        connect(&list, &QAbstractItemModel::rowsAboutToBeRemoved, this,
                [&lastRemoved](const QModelIndex&, int, int last) { lastRemoved = last; });
        changeFolder(list, path("new"));

        QCOMPARE(gone, 2);
        QCOMPARE(lastRemoved, 1);
        QCOMPARE(list.count(), 1);
        QVERIFY(list.getInstanceById("three"));
    }

    void test_changeFolderWaitsForRunningInstances()
    {
        createInstance(path("old"), "one");
        createInstance(path("old"), "two");
        createInstance(path("new"), "three");
        InstanceList list(m_settings.get(), path("old"));
        list.loadList();
        auto* running = list.getInstanceById("two");
        QVERIFY(running);
        running->setRunning(true);
        changeFolder(list, path("new"));

        QCOMPARE(list.count(), 2);
        QCOMPARE(list.getInstanceById("two"), running);
        QCOMPARE(running->currentStatus(), BaseInstance::Status::Present);
        QCOMPARE(list.findChild<QFileSystemWatcher*>()->directories(), QStringList{ path("old") });

        running->setRunning(false);
        changeFolder(list, path("new"));
        QCOMPARE(list.count(), 1);
        QVERIFY(list.getInstanceById("three"));
    }

    void test_changeFolderWatchesTheNewOne()
    {
        InstanceList list(m_settings.get(), path("old"));
        list.loadList();
        QVERIFY(QDir().mkpath(path("new")));
        changeFolder(list, path("new"));

        const auto* watcher = list.findChild<QFileSystemWatcher*>();
        QVERIFY(watcher);
        QCOMPARE(watcher->directories(), QStringList{ path("new") });
    }

    void test_impossibleFolderAtStartIsNotReplaced()
    {
        FS::write(path("file"), "");
        InstanceList list(m_settings.get(), path("file/nested"));
        list.loadList();
        QCOMPARE(list.count(), 0);

        // Nothing may be created relative to the current directory instead.
        const auto staged = list.getStagedInstancePath();
        QVERIFY2(staged.isNull(), qPrintable(staged));
    }

    void test_changeFolderForgetsOldGroups_data()
    {
        QTest::addColumn<QByteArray>("contents");
        QTest::newRow("no group file") << QByteArray();
        QTest::newRow("damaged group file") << QByteArray("{");
    }

    void test_changeFolderForgetsOldGroups()
    {
        QFETCH(QByteArray, contents);
        createInstance(path("old"), "one");
        createInstance(path("new"), "one");
        createInstance(path("new"), "two");
        if (!contents.isEmpty()) {
            FS::write(path("new/instgroups.json"), contents);
        }
        InstanceList list(m_settings.get(), path("old"));
        list.loadList();
        list.setInstanceGroup("one", "G");
        list.on_GroupStateChanged("G", true);
        changeFolder(list, path("new"));

        QCOMPARE(list.count(), 2);
        QCOMPARE(list.getInstanceGroup("one"), QString());
        QCOMPARE(list.getGroups(), QStringList());
        QVERIFY(!list.isGroupCollapsed("G"));

        InstanceList old(m_settings.get(), path("old"));
        old.loadList();
        QCOMPARE(old.getInstanceGroup("one"), QString("G"));
        QVERIFY(old.isGroupCollapsed("G"));
    }

    void test_failedTrashKeepsTheGroup()
    {
        createInstance(path("instances"), "one");
        InstanceList list(m_settings.get(), path("instances"));
        list.loadList();
        list.setInstanceGroup("one", "G");

        // A folder that is gone cannot be moved to the trash.
        QVERIFY(QDir().rename(path("instances/one"), path("elsewhere")));
        QVERIFY(!list.trashInstance("one"));
        QVERIFY(QDir().rename(path("elsewhere"), path("instances/one")));
        QCOMPARE(list.getInstanceGroup("one"), QString("G"));

        InstanceList reloaded(m_settings.get(), path("instances"));
        reloaded.loadList();
        QCOMPARE(reloaded.getInstanceGroup("one"), QString("G"));
    }

    void test_failedDeleteKeepsTheGroup()
    {
        createInstance(path("instances"), "one");
        InstanceList list(m_settings.get(), path("instances"));
        list.loadList();
        list.setInstanceGroup("one", "G");

        const auto root = path("instances/one");
        const auto permissions = QFile::permissions(root);
        QVERIFY(QFile::setPermissions(root, QFile::ReadOwner | QFile::ExeOwner));
        const auto restore = qScopeGuard([&] { QFile::setPermissions(root, permissions); });
        if (QFile(FS::PathCombine(root, "probe")).open(QIODevice::WriteOnly)) {
            QSKIP("Folders cannot be protected here");
        }
        list.deleteInstance("one");
        QVERIFY(QFile::exists(path("instances/one/instance.cfg")));
        QCOMPARE(list.getInstanceGroup("one"), QString("G"));
    }

    void test_deleteRemovesTheGroup()
    {
        createInstance(path("instances"), "one");
        createInstance(path("instances"), "two");
        InstanceList list(m_settings.get(), path("instances"));
        list.loadList();
        list.setInstanceGroup("one", "G");
        list.setInstanceGroup("two", "H");
        list.deleteInstance("one");

        QVERIFY(!QFile::exists(path("instances/one")));
        QCOMPARE(list.getGroups(), QStringList{ "H" });
        QVERIFY(!FS::read(path("instances/instgroups.json")).contains("\"G\""));
    }

    void test_stagingFolderIsRemoved_data()
    {
        QTest::addColumn<QString>("target");
        QTest::addColumn<int>("attempts");
        QTest::addColumn<bool>("succeeds");
        QTest::newRow("update") << "one" << 1 << true;
        QTest::newRow("commit fails") << "file" << 5 << false;
    }

    void test_stagingFolderIsRemoved()
    {
        QFETCH(QString, target);
        QFETCH(int, attempts);
        QFETCH(bool, succeeds);
        createInstance(path("instances"), "one");
        FS::write(path("instances/file"), "");
        InstanceList list(m_settings.get(), path("instances"));
        list.loadList();

        std::unique_ptr<Task> task(list.wrapInstanceTask(new OverrideTask(target, attempts)));
        task->start();
        QTRY_VERIFY(task->isFinished());
        QCOMPARE(task->wasSuccessful(), succeeds);
        QCOMPARE(QFile::exists(path("instances/one/payload")), succeeds);
        QCOMPARE(QDir(path("instances/.tmp")).entryList(QDir::Dirs | QDir::NoDotAndDotDot), QStringList());
    }

    void test_undoTrashCanBeRetried()
    {
        createInstance(path("instances"), "one");
        InstanceList list(m_settings.get(), path("instances"));
        list.loadList();
        if (!list.trashInstance("one")) {
            QSKIP("There is no usable trash here");
        }

        // The instance cannot be moved back while its parent folder is missing.
        QVERIFY(QDir(path("instances")).removeRecursively());
        QVERIFY(!list.undoTrashInstance());
        QVERIFY(list.trashedSomething());

        QVERIFY(QDir().mkpath(path("instances")));
        QVERIFY(list.undoTrashInstance());
        QVERIFY(QFile::exists(path("instances/one/instance.cfg")));
        QVERIFY(!list.trashedSomething());
    }

    void test_undoTrashSkipsEmptiedTrash()
    {
        createInstance(path("instances"), "one");
        InstanceList list(m_settings.get(), path("instances"));
        list.loadList();
        if (!list.trashInstance("one") || !QFileInfo(path("data/Trash")).isDir()) {
            QSKIP("There is no usable trash here");
        }

        // An older entry must stay reachable when this one is gone for good.
        QVERIFY(QDir(path("data/Trash")).removeRecursively());
        QVERIFY(!list.undoTrashInstance());
        QVERIFY(!list.trashedSomething());
    }
};

QTEST_GUILESS_MAIN(InstanceListTest)

#include "InstanceList_test.moc"
