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
#include <QTemporaryDir>
#include <QTest>
#include <memory>

#include "FileSystem.h"
#include "InstanceCopyPrefs.h"
#include "InstanceCopyTask.h"
#include "minecraft/MinecraftInstance.h"
#include "settings/INISettingsObject.h"

class InstanceCopyTaskTest : public QObject {
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<INISettingsObject> m_globalSettings;
    std::unique_ptr<MinecraftInstance> m_instance;

    static QStringList files(const QString& root)
    {
        QStringList result;
        QDirIterator iter(root, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (iter.hasNext()) {
            result.append(QDir(root).relativeFilePath(iter.next()));
        }
        result.sort();
        return result;
    }

    QString staging() const { return m_dir->filePath("staging"); }

    bool copyInstance(const InstanceCopyPrefs& prefs)
    {
        InstanceCopyTask task(m_instance.get(), prefs);
        task.setParentSettings(m_globalSettings.get());
        task.setStagingPath(staging());
        task.setName("Copy");
        task.start();
        return QTest::qWaitFor([&task] { return task.isFinished(); }, 30000) && task.wasSuccessful();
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

        const auto root = m_dir->filePath("original");
        FS::write(FS::PathCombine(root, "instance.cfg"), "[General]\nname=Original\n");
        FS::write(FS::PathCombine(root, "minecraft/options.txt"), "options");
        FS::write(FS::PathCombine(root, "minecraft/saves/World/level.dat"), "level");
        FS::write(FS::PathCombine(root, "minecraft/saves/World/session.lock"), "lock");
        m_instance = std::make_unique<MinecraftInstance>(m_globalSettings.get(),
                                                         std::make_unique<INISettingsObject>(FS::PathCombine(root, "instance.cfg")), root);
    }

    // The running game keeps session.lock locked, which makes it unreadable on Windows
    void copyLeavesOutWorldLocks()
    {
        QVERIFY(copyInstance({}));
        QCOMPARE(files(staging()), QStringList({ "instance.cfg", "minecraft/options.txt", "minecraft/saves/World/level.dat" }));
    }

    void copyLeavesOutWorldLocksNextToOtherFilters()
    {
        InstanceCopyPrefs prefs;
        prefs.enableCopyGameOptions(false);
        QVERIFY(copyInstance(prefs));
        QCOMPARE(files(staging()), QStringList({ "instance.cfg", "minecraft/saves/World/level.dat" }));
    }

    // Hard linked worlds are the same worlds, so both instances have to see the same lock
    void linkedWorldsShareTheirLock()
    {
        InstanceCopyPrefs prefs;
        prefs.enableUseHardLinks(true);
        prefs.enableLinkRecursively(true);
        QVERIFY(copyInstance(prefs));
        QCOMPARE(FS::hardLinkCount(FS::PathCombine(staging(), "minecraft/saves/World/session.lock")), uintmax_t(2));
    }

    void unlinkedSavesAreCopied()
    {
        InstanceCopyPrefs prefs;
        prefs.enableUseHardLinks(true);
        prefs.enableLinkRecursively(true);
        prefs.enableDontLinkSaves(true);
        QVERIFY(copyInstance(prefs));
        QCOMPARE(files(FS::PathCombine(staging(), "minecraft")), QStringList({ "options.txt", "saves/World/level.dat" }));
        QCOMPARE(FS::hardLinkCount(FS::PathCombine(staging(), "minecraft/saves/World/level.dat")), uintmax_t(1));
        QCOMPARE(FS::hardLinkCount(FS::PathCombine(staging(), "minecraft/options.txt")), uintmax_t(2));
    }

    void unlinkedSavesStayInTheGameFolder()
    {
        QVERIFY(QDir().rename(m_dir->filePath("original/minecraft"), m_dir->filePath("original/.minecraft")));
        InstanceCopyPrefs prefs;
        prefs.enableUseHardLinks(true);
        prefs.enableLinkRecursively(true);
        prefs.enableDontLinkSaves(true);
        QVERIFY(copyInstance(prefs));
        QCOMPARE(files(staging()), QStringList({ ".minecraft/options.txt", ".minecraft/saves/World/level.dat", "instance.cfg" }));
        QCOMPARE(FS::hardLinkCount(FS::PathCombine(staging(), ".minecraft/saves/World/level.dat")), uintmax_t(1));
    }

    void unlinkedSavesMayBeMissing()
    {
        QVERIFY(QDir(m_dir->filePath("original/minecraft/saves")).removeRecursively());
        InstanceCopyPrefs prefs;
        prefs.enableUseHardLinks(true);
        prefs.enableLinkRecursively(true);
        prefs.enableDontLinkSaves(true);
        QVERIFY(copyInstance(prefs));
        QCOMPARE(files(staging()), QStringList({ "instance.cfg", "minecraft/options.txt" }));
    }
};

QTEST_GUILESS_MAIN(InstanceCopyTaskTest)

#include "InstanceCopyTask_test.moc"
