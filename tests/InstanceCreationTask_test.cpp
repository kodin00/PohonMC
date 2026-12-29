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
#include <functional>
#include <memory>
#include <new>

#include "FileSystem.h"
#include "InstanceCreationTask.h"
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
    int installedInstanceUpdates = 0;

    using InstanceCreationTask::emitAborted;
    using InstanceCreationTask::emitFailed;
    using InstanceCreationTask::m_shouldDeleteSaves;
    using InstanceCreationTask::scheduleToDelete;
    using InstanceCreationTask::setOverride;

   protected:
    bool updateInstance() override { return onUpdate(*this); }
    std::unique_ptr<MinecraftInstance> createInstance() override { return onCreate(*this); }
    void updateInstalledInstance(MinecraftInstance& /*newInstance*/) override { installedInstanceUpdates++; }
};

}  // namespace

class InstanceCreationTaskTest : public QObject {
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<INISettingsObject> m_globalSettings;

    std::unique_ptr<MinecraftInstance> makeInstance() const
    {
        const auto root = m_dir->filePath("staging");
        return std::make_unique<MinecraftInstance>(m_globalSettings.get(),
                                                   std::make_unique<INISettingsObject>(FS::PathCombine(root, "instance.cfg")), root);
    }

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
        QVERIFY(!QFile::exists(oldMod));
        QVERIFY(!QFile::exists(otherOldMod));
        QCOMPARE(task.installedInstanceUpdates, 1);
        QCOMPARE(task.warnings().size(), 1);
        QVERIFY2(task.warnings().first().contains(locked), qPrintable(task.warnings().first()));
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
