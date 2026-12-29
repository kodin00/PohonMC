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

#include "launch/LaunchTask.h"
#include "launch/steps/PostLaunchCommand.h"
#include "launch/steps/PreLaunchCommand.h"
#include "minecraft/MinecraftInstance.h"
#include "settings/INISettingsObject.h"

namespace {
class TestInstance : public MinecraftInstance {
   public:
    using MinecraftInstance::MinecraftInstance;
    void saveNow() override {}
    void loadSpecificSettings() override { setSpecificSettingsLoaded(true); }
    QProcessEnvironment createEnvironment() override { return {}; }
};
}  // namespace

class LaunchCommandTest : public QObject {
    Q_OBJECT

   private slots:
    void emptyCommandIsSkipped_data()
    {
        QTest::addColumn<QString>("command");
        QTest::addColumn<bool>("postExit");
        QTest::newRow("pre-launch, space") << " " << false;
        QTest::newRow("pre-launch, empty quotes") << "\"\"" << false;
        QTest::newRow("post-exit, space") << " " << true;
        QTest::newRow("post-exit, empty quotes") << "\"\"" << true;
    }

    void emptyCommandIsSkipped()
    {
        QFETCH(QString, command);
        QFETCH(bool, postExit);

        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        INISettingsObject global(temp.filePath("global.cfg"));
        for (const auto& id : { "ShowGameTime", "RecordGameTime", "PreLaunchCommand", "WrapperCommand", "PostExitCommand", "ShowConsole",
                                "AutoCloseConsole", "ShowConsoleOnError", "LogPrePostOutput", "ConsoleMaxLines", "ConsoleOverflowStop" }) {
            global.registerSetting(id);
        }
        global.set("ConsoleMaxLines", 100);
        global.set("PreLaunchCommand", command);
        global.set("PostExitCommand", command);

        TestInstance instance(&global, std::make_unique<INISettingsObject>(temp.filePath("instance.cfg")), temp.path());
        auto launch = LaunchTask::create(&instance);

        if (postExit)
            launch->appendStep(makeShared<PostLaunchCommand>(launch.get()));
        else
            launch->appendStep(makeShared<PreLaunchCommand>(launch.get()));
        launch->start();
        QVERIFY(launch->wasSuccessful());
    }
};

QTEST_GUILESS_MAIN(LaunchCommandTest)

#include "LaunchCommand_test.moc"
