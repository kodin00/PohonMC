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
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <new>

#include "FileSystem.h"
#include "InstanceCreationTask.h"
#include "InstanceList.h"
#include "StringUtils.h"
#include "minecraft/MinecraftInstance.h"
#include "modplatform/flame/FlameInstanceCreationTask.h"
#include "modplatform/modrinth/ModrinthInstanceCreationTask.h"
#include "settings/INISettingsObject.h"

namespace {

class UpdateTask : public InstanceCreationTask {
    Q_OBJECT
   public:
    std::function<bool(UpdateTask&)> onUpdate = [](UpdateTask&) { return false; };
    std::function<std::unique_ptr<MinecraftInstance>(UpdateTask&)> onCreate = [](UpdateTask&) { return nullptr; };
    std::function<void(MinecraftInstance&)> onInstalled = [](MinecraftInstance&) {};
    int installedInstanceUpdates = 0;

    using InstanceCreationTask::emitAborted;
    using InstanceCreationTask::emitFailed;
    using InstanceCreationTask::m_shouldDeleteSaves;
    using InstanceCreationTask::m_stagingPath;
    using InstanceCreationTask::scheduleToDelete;
    using InstanceCreationTask::setOverride;

   protected:
    bool updateInstance() override { return onUpdate(*this); }
    std::unique_ptr<MinecraftInstance> createInstance() override { return onCreate(*this); }
    void updateInstalledInstance(MinecraftInstance& newInstance) override
    {
        installedInstanceUpdates++;
        onInstalled(newInstance);
    }
};

}  // namespace

class InstanceCreationTaskTest : public QObject {
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<INISettingsObject> m_globalSettings;

    std::unique_ptr<MinecraftInstance> makeInstance() const { return makeInstance(m_dir->filePath("staging")); }

    std::unique_ptr<MinecraftInstance> makeInstance(const QString& root) const
    {
        return std::make_unique<MinecraftInstance>(m_globalSettings.get(),
                                                   std::make_unique<INISettingsObject>(FS::PathCombine(root, "instance.cfg")), root);
    }

    // In the game folder of the installed instance
    QString installed(const QString& path) const { return m_dir->filePath("instances/one/minecraft/" + path); }

    // An installed pack in a real instance list, and the task which updates it
    struct Update {
        std::unique_ptr<InstanceList> list;
        std::unique_ptr<Task> staging;
        UpdateTask* task = nullptr;
    };

    Update makeUpdate(const QStringList& oldFiles, const QStringList& newFiles) const
    {
        const auto root = m_dir->filePath("instances");
        FS::write(FS::PathCombine(root, "one/instance.cfg"), "[General]\nConfigVersion=1.2\nInstanceType=OneSix\nname=Mine\n");
        for (const auto& file : oldFiles) {
            FS::write(installed(file), "old");
        }

        Update update;
        update.list = std::make_unique<InstanceList>(m_globalSettings.get(), root);
        update.list->loadList();
        auto* instance = update.list->getInstanceById("one");
        instance->setManagedPack("modrinth", "pack", "Pack", "v1", "1.0");

        update.task = new UpdateTask;
        update.task->setName("Pack");
        update.task->onUpdate = [this, oldFiles](UpdateTask& self) {
            self.setOverride(true, "one");
            for (const auto& file : oldFiles) {
                self.scheduleToDelete(nullptr, QDir(installed("")), file);
            }
            return false;
        };
        update.task->onCreate = [this, newFiles](UpdateTask& self) {
            for (const auto& file : newFiles) {
                FS::write(FS::PathCombine(self.m_stagingPath, "minecraft", file), "new");
            }
            auto created = makeInstance(self.m_stagingPath);
            created->setManagedPack("modrinth", "pack", "Pack", "v2", "2.0");
            created->setName("Pack 2.0");
            return created;
        };
        update.task->onInstalled = [instance](MinecraftInstance& created) {
            instance->setManagedPack(created.getManagedPackType(), created.getManagedPackID(), created.getManagedPackName(),
                                     created.getManagedPackVersionID(), created.getManagedPackVersionName());
        };
        update.staging.reset(update.list->wrapInstanceTask(update.task));
        return update;
    }

    // What the launcher reads after a restart
    QString installedVersion() const { return makeInstance(m_dir->filePath("instances/one"))->getManagedPackVersionID(); }
    QString installedName() const { return makeInstance(m_dir->filePath("instances/one"))->name(); }

   private slots:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        m_globalSettings = std::make_unique<INISettingsObject>(m_dir->filePath("global.cfg"));
        for (const auto* id : { "ShowGameTime", "RecordGameTime", "PreLaunchCommand", "WrapperCommand", "PostExitCommand", "ShowConsole",
                                "AutoCloseConsole", "ShowConsoleOnError", "LogPrePostOutput", "ConsoleMaxLines", "ConsoleOverflowStop" }) {
            m_globalSettings->registerSetting(QString(id));
        }
        m_globalSettings->registerSetting("DownloadGameFilesDuringInstanceCreation", false);
    }

    void cancelledUpdateKeepsOldFiles_data()
    {
        QTest::addColumn<bool>("byUser");

        QTest::newRow("aborted from outside") << true;
        QTest::newRow("aborted by the task itself") << false;
    }

    void cancelledUpdateKeepsOldFiles()
    {
        QFETCH(bool, byUser);

        const auto oldMod = m_dir->filePath("live/mods/old.jar");
        FS::write(oldMod, "old");

        UpdateTask task;
        task.onUpdate = [this](UpdateTask& self) {
            self.setOverride(true, "live");
            self.scheduleToDelete(nullptr, QDir(m_dir->filePath("live")), "mods/old.jar");
            return false;
        };
        task.onCreate = [this, byUser](UpdateTask& self) {
            if (byUser) {
                self.abort();
            } else {
                self.emitAborted();
            }
            return makeInstance();
        };
        QSignalSpy aborted(&task, &Task::aborted);
        QSignalSpy finished(&task, &Task::finished);
        task.start();

        QVERIFY(QFile::exists(oldMod));
        QCOMPARE(aborted.count(), 1);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(task.getState(), Task::State::AbortedByUser);
    }

    void failedGameFilesKeepInstalledVersion()
    {
        m_globalSettings->set("DownloadGameFilesDuringInstanceCreation", true);
        const auto oldMod = m_dir->filePath("live/mods/old.jar");
        FS::write(oldMod, "old");

        UpdateTask task;
        task.setParentSettings(m_globalSettings.get());
        task.onUpdate = [this](UpdateTask& self) {
            self.setOverride(true, "live");
            self.scheduleToDelete(nullptr, QDir(m_dir->filePath("live")), "mods/old.jar");
            return false;
        };
        task.onCreate = [this](UpdateTask&) {
            // Lets the first step of the game file update fail, as an unreachable server does
            FS::write(m_dir->filePath("staging/mmc-pack.json"), "damaged");
            return makeInstance();
        };
        QSignalSpy finished(&task, &Task::finished);
        task.start();
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 30000);

        QCOMPARE(task.getState(), Task::State::Failed);
        QVERIFY2(task.failReason().contains("mmc-pack.json"), qPrintable(task.failReason()));
        QVERIFY(QFile::exists(oldMod));
        QCOMPARE(task.installedInstanceUpdates, 0);
    }

    void successfulUpdateRemovesOldFiles()
    {
        const auto oldMod = m_dir->filePath("live/mods/old.jar");
        const auto otherOldMod = m_dir->filePath("live/mods/other.jar");
        FS::write(oldMod, "old");
        FS::write(otherOldMod, "old");
        // Exists, but can not be removed like a file
        const auto locked = m_dir->filePath("live/mods/locked.jar");
        QVERIFY(QDir().mkpath(locked));

        UpdateTask task;
        task.setParentSettings(m_globalSettings.get());
        task.onUpdate = [this](UpdateTask& self) {
            self.setOverride(true, "live");
            for (const auto* file : { "mods/old.jar", "mods/locked.jar", "mods/other.jar" }) {
                self.scheduleToDelete(nullptr, QDir(m_dir->filePath("live")), file);
            }
            return false;
        };
        task.onCreate = [this](UpdateTask&) { return makeInstance(); };
        task.start();

        QCOMPARE(task.getState(), Task::State::Succeeded);
        QVERIFY(QFile::exists(oldMod));
        QCOMPARE(task.installedInstanceUpdates, 0);

        task.committed();
        QVERIFY(!QFile::exists(oldMod));
        QVERIFY(!QFile::exists(otherOldMod));
        QCOMPARE(task.installedInstanceUpdates, 1);
        QCOMPARE(task.warnings().size(), 1);
        QVERIFY2(task.warnings().first().contains(locked), qPrintable(task.warnings().first()));
    }

    void failedCommitKeepsOldFiles()
    {
        const QStringList indexes{ "../mrpack/modrinth.index.json", "../flame/manifest.json" };
        auto update = makeUpdate({ "mods/old.jar" }, QStringList{ "mods/new.jar", "config/new.cfg", "../mmc-pack.json" } + indexes);
        for (const auto& file : indexes + QStringList{ "../mmc-pack.json" }) {
            FS::write(installed(file), "old");
        }
        // Not a file of the pack, so it stays and is in the way of the new folder
        FS::write(installed("config"), "mine");
        QSignalSpy finished(update.staging.get(), &Task::finished);
        update.staging->start();
        QCOMPARE(finished.count(), 0);
        QVERIFY(!update.staging->canAbort());
        // Stands in for the four retries, without the time between them
        for (int retry = 0; retry < 4; retry++) {
            emit update.task->succeeded();
        }

        QCOMPARE(finished.count(), 1);
        QCOMPARE(update.staging->getState(), Task::State::Failed);
        QVERIFY(QFile::exists(installed("mods/old.jar")));
        QCOMPARE(update.task->installedInstanceUpdates, 0);
        QCOMPARE(installedVersion(), QString("v1"));
        QCOMPARE(installedName(), QString("Mine"));
        // The next try finds the files to replace by comparing with these
        for (const auto& file : indexes) {
            QCOMPARE(FS::read(installed(file)), QByteArray("old"));
        }
        QCOMPARE(FS::read(installed("../mmc-pack.json")), QByteArray("old"));

        // Nothing is in the way any more
        QVERIFY(QFile::remove(installed("config")));
        const auto staged = m_dir->filePath("second");
        for (const auto& file : indexes) {
            FS::write(FS::PathCombine(staged, "minecraft", file), "new");
        }
        update.task->setOverride(true, "one");
        QVERIFY(update.list->commitStagedInstance(staged, *update.task, {}, *update.task));
        for (const auto& file : indexes) {
            QCOMPARE(FS::read(installed(file)), QByteArray("new"));
        }
    }

    void newFilesBelowALinkedFolderStay()
    {
        auto update = makeUpdate({ "config/a.cfg" }, { "defaults/a.cfg" });
        const auto onCreate = update.task->onCreate;
        std::error_code err;
        update.task->onCreate = [onCreate, &err](UpdateTask& self) {
            auto created = onCreate(self);
            std::filesystem::create_directory_symlink(
                "defaults", StringUtils::toStdString(FS::PathCombine(self.m_stagingPath, "minecraft/config")), err);
            return created;
        };
        update.staging->start();
        if (err) {
            QSKIP("This system does not allow symbolic links");
        }

        QCOMPARE(update.staging->getState(), Task::State::Succeeded);
        QVERIFY(QFile::exists(installed("config/a.cfg")));
        QCOMPARE(FS::read(installed("config/a.cfg")), QByteArray("new"));
    }

    void committedUpdateReplacesOldFiles()
    {
        auto update =
            makeUpdate({ "mods/old.jar", "mods/same.jar", "mods/Case.jar" }, { "mods/new.jar", "mods/same.jar", "mods/case.jar" });
        // The user removed this one, so it is not there yet when the update looks for the files both versions have
        QVERIFY(QFile::remove(installed("mods/same.jar")));
        const auto onInstalled = update.task->onInstalled;
        bool newFilesFirst = false;
        update.task->onInstalled = [this, onInstalled, &newFilesFirst](MinecraftInstance& created) {
            newFilesFirst = QFile::exists(installed("mods/new.jar"));
            onInstalled(created);
        };
        update.staging->start();

        QCOMPARE(update.staging->getState(), Task::State::Succeeded);
        QVERIFY(newFilesFirst);
        QVERIFY(!QFile::exists(installed("mods/old.jar")));
        QCOMPARE(FS::read(installed("mods/new.jar")), QByteArray("new"));
        QCOMPARE(FS::read(installed("mods/same.jar")), QByteArray("new"));
        // One file, whether or not the file system sees a difference between the two names
        QCOMPARE(FS::read(installed("mods/case.jar")), QByteArray("new"));
        QCOMPARE(QDir(installed("mods")).entryList(QDir::Files).size(), 3);
        QCOMPARE(update.staging->warnings(), QStringList());
        QCOMPARE(installedVersion(), QString("v2"));
        QCOMPARE(installedName(), QString("Mine"));
    }

    void fileCanBecomeAFolder()
    {
        auto update = makeUpdate({ "config/mod" }, { "config/mod/common.toml" });
        update.staging->start();

        QCOMPARE(update.staging->getState(), Task::State::Succeeded);
        QCOMPARE(FS::read(installed("config/mod/common.toml")), QByteArray("new"));
        QCOMPARE(update.staging->warnings(), QStringList());
    }

    void updateLeavesLinkedInstanceAlone_data()
    {
        QTest::addColumn<bool>("hardLink");

        QTest::newRow("hard link") << true;
        QTest::newRow("symbolic link") << false;
    }

    void updateLeavesLinkedInstanceAlone()
    {
        QFETCH(bool, hardLink);
        auto update = makeUpdate({ "config/a.cfg" }, { "config/a.cfg" });
        const auto linked = m_dir->filePath("other/a.cfg");
        FS::write(linked, "old");
        QVERIFY(QFile::remove(installed("config/a.cfg")));
        FS::create_link link(linked, installed("config/a.cfg"));
        if (!link.useHardLinks(hardLink)()) {
            QSKIP("This kind of link can not be created here");
        }
        update.staging->start();

        QCOMPARE(update.staging->getState(), Task::State::Succeeded);
        QCOMPARE(FS::read(installed("config/a.cfg")), QByteArray("new"));
        QCOMPARE(FS::read(linked), QByteArray("old"));
    }

    void readOnlyFileIsReplaced()
    {
        auto update = makeUpdate({ "options.txt" }, { "options.txt" });
        const auto options = installed("options.txt");
        QVERIFY(QFile::setPermissions(options, QFile::ReadOwner | QFile::ReadUser));
        update.staging->start();

        QCOMPARE(update.staging->getState(), Task::State::Succeeded);
        QCOMPARE(FS::read(options), QByteArray("new"));
    }

    void leftoverFileIsAWarning()
    {
        auto update = makeUpdate({}, { "mods/new.jar" });
        // Exists, but can not be removed like a file
        const auto locked = installed("mods/locked.jar");
        QVERIFY(QDir().mkpath(locked));
        update.task->onUpdate = [this](UpdateTask& self) {
            self.setOverride(true, "one");
            self.scheduleToDelete(nullptr, QDir(installed("")), "mods/locked.jar");
            return false;
        };
        QStringList warnings;
        connect(update.staging.get(), &Task::succeeded, this, [&] { warnings = update.staging->warnings(); });
        update.staging->start();

        QCOMPARE(update.staging->getState(), Task::State::Succeeded);
        QCOMPARE(warnings.size(), 1);
        QVERIFY2(warnings.first().contains(locked), qPrintable(warnings.first()));
        QCOMPARE(installedVersion(), QString("v2"));
    }

    void abortDuringUpdateStageIsReportedOnce()
    {
        UpdateTask task;
        bool created = false;
        task.onUpdate = [](UpdateTask& self) {
            self.abort();
            return false;
        };
        task.onCreate = [&created](UpdateTask&) {
            created = true;
            return nullptr;
        };
        QSignalSpy aborted(&task, &Task::aborted);
        task.start();

        QCOMPARE(aborted.count(), 1);
        QVERIFY(!created);
    }

    void asksAboutSavesFirst()
    {
        // Memory that was used before, so that a member without an initial value is noticed
        alignas(UpdateTask) std::byte storage[sizeof(UpdateTask)];
        std::memset(storage, 1, sizeof(storage));
        auto* task = new (storage) UpdateTask;
        const auto answer = task->m_shouldDeleteSaves;
        task->~UpdateTask();

        QCOMPARE(answer, ShouldDeleteSaves::NotAsked);
    }

    void failureReportedByCreationIsNotReportedAgain()
    {
        UpdateTask task;
        task.onCreate = [](UpdateTask& self) {
            self.emitFailed("No loader version");
            return nullptr;
        };
        QSignalSpy failed(&task, &Task::failed);
        task.start();

        QCOMPARE(failed.count(), 1);
        QCOMPARE(task.failReason(), QString("No loader version"));
    }

    void unknownModrinthFormatIsNamed()
    {
        FS::write(m_dir->filePath("staging/modrinth.index.json"), R"({"formatVersion": 42})");

        ModrinthCreationTask task(m_dir->filePath("staging"), m_globalSettings.get(), nullptr, QString());
        task.setCreateOnly();
        task.start();

        QCOMPARE(task.getState(), Task::State::Failed);
        QVERIFY2(task.failReason().contains("Unknown format version: 42"), qPrintable(task.failReason()));
    }

    void unreadableIndexIsAnError()
    {
        const auto staging = m_dir->filePath("staging");

        ModrinthCreationTask modrinth(staging, m_globalSettings.get(), nullptr, QString());
        modrinth.setCreateOnly();
        modrinth.start();
        QCOMPARE(modrinth.getState(), Task::State::Failed);
        QVERIFY2(modrinth.failReason().contains("Could not understand pack index"), qPrintable(modrinth.failReason()));

        FlameCreationTask flame(staging, m_globalSettings.get(), nullptr, QString(), QString());
        QVERIFY(!flame.createInstance());
    }
};

QTEST_GUILESS_MAIN(InstanceCreationTaskTest)

#include "InstanceCreationTask_test.moc"
