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

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <FileSystem.h>
#include <minecraft/MinecraftInstance.h>
#include <minecraft/PackProfile.h>
#include <settings/INISettingsObject.h>

namespace {
class TestInstance : public MinecraftInstance {
   public:
    using MinecraftInstance::MinecraftInstance;
    void saveNow() override {}
    void loadSpecificSettings() override { setSpecificSettingsLoaded(true); }
};
}  // namespace

class PackProfileTest : public QObject {
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<INISettingsObject> m_globalSettings;
    std::unique_ptr<TestInstance> m_instance;

    /// Gives the instance components that only exist as local files, so that no metadata is needed.
    void writeComponents(const QStringList& uids, const QJsonObject& extra = {})
    {
        QJsonArray components;
        for (const auto& uid : uids) {
            components.append(QJsonObject{ { "uid", uid }, { "version", "1" } });
            QJsonObject patch{ { "formatVersion", 1 }, { "uid", uid }, { "name", uid }, { "version", "1" } };
            for (auto it = extra.begin(); it != extra.end(); ++it) {
                patch.insert(it.key(), it.value());
            }
            FS::write(m_dir->filePath("patches/" + uid + ".json"), QJsonDocument(patch).toJson());
        }
        FS::write(m_dir->filePath("mmc-pack.json"), QJsonDocument({ { "formatVersion", 1 }, { "components", components } }).toJson());
    }

   private slots:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        m_globalSettings = std::make_unique<INISettingsObject>(m_dir->filePath("global.cfg"));
        for (const auto& id : { "ShowGameTime", "RecordGameTime", "PreLaunchCommand", "WrapperCommand", "PostExitCommand", "ShowConsole",
                                "AutoCloseConsole", "ShowConsoleOnError", "LogPrePostOutput", "ConsoleMaxLines", "ConsoleOverflowStop" }) {
            m_globalSettings->registerSetting(id);
        }
        m_instance = std::make_unique<TestInstance>(m_globalSettings.get(),
                                                    std::make_unique<INISettingsObject>(m_dir->filePath("instance.cfg")), m_dir->path());
    }

    void test_everyUpdateActionIsApplied()
    {
        writeComponents({ "first", "second", "third", "fourth" });
        PackProfile profile(m_instance.get());
        QVERIFY(profile.reload(Net::Mode::Offline));
        QCOMPARE(profile.rowCount(QModelIndex()), 4);
        const auto third = profile.getComponent("third");
        profile.getComponent("second")->setUpdateAction(UpdateActionRemove{});
        third->setUpdateAction(UpdateActionChangeVersion{ "2" });
        profile.getComponent("fourth")->setUpdateAction(UpdateActionRemove{});

        profile.resolve(Net::Mode::Offline);

        QCOMPARE(profile.rowCount(QModelIndex()), 2);
        QVERIFY(!profile.getComponent("second"));
        QVERIFY(!profile.getComponent("fourth"));
        QCOMPARE(third->m_version, QString("2"));
        QVERIFY(std::holds_alternative<UpdateActionNone>(third->getUpdateAction()));
    }

    void test_volatileFlagSurvivesARestart()
    {
        writeComponents({ "component" }, { { "volatile", true } });
        {
            PackProfile profile(m_instance.get());
            QVERIFY(profile.reload(Net::Mode::Offline));
        }

        PackProfile profile(m_instance.get());
        QSignalSpy changed(&profile, &PackProfile::dataChanged);
        QVERIFY(profile.reload(Net::Mode::Offline));

        QVERIFY(profile.getComponent("component")->m_cachedVolatile);
        // only the problems were reset, everything else was in the file
        QCOMPARE(changed.count(), 1);
    }
};

QTEST_GUILESS_MAIN(PackProfileTest)

#include "PackProfile_test.moc"
