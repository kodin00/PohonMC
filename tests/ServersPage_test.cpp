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

#include <tag_compound.h>
#include <tag_list.h>
#include <tag_primitive.h>
#include <tag_string.h>

#include <QAbstractItemModel>
#include <QComboBox>
#include <QLineEdit>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeView>

#include "FileSystem.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/ServersDat.h"
#include "settings/INISettingsObject.h"
#include "ui/pages/instance/ServersPage.h"

class ServersPageTest : public QObject {
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<INISettingsObject> m_globalSettings;
    std::unique_ptr<MinecraftInstance> m_instance;

    QString serversPath() const { return FS::PathCombine(m_instance->gameRoot(), "servers.dat"); }

    static nbt::tag_compound server(const std::string& name, const std::string& address)
    {
        nbt::tag_compound out;
        out.insert("name", name);
        out.insert("ip", address);
        return out;
    }

    void write(nbt::tag_list&& servers, nbt::tag_compound&& root = {}) const
    {
        root.insert("servers", nbt::value(std::move(servers)));
        QVERIFY(ServersDat::write(serversPath(), &root));
    }

    static QAbstractItemModel* model(const ServersPage& page) { return page.findChild<QTreeView*>("serversView")->model(); }

    // openedImpl() and closedImpl() need the application, so this is their part which concerns the list.
    static void open(const ServersPage& page) { QVERIFY(QMetaObject::invokeMethod(model(page), "observe")); }
    static void close(const ServersPage& page) { QVERIFY(QMetaObject::invokeMethod(model(page), "unobserve")); }

    static QStringList names(const QAbstractItemModel* model)
    {
        QStringList out;
        for (int row = 0; row < model->rowCount(); row++) {
            out << model->index(row, 0).data().toString();
        }
        return out;
    }

    static void select(const ServersPage& page, int row)
    {
        page.findChild<QTreeView*>("serversView")->setCurrentIndex(model(page)->index(row, 0));
    }

    // What a user does; setText() alone is not an edit.
    static void type(const ServersPage& page, const char* field, const QString& text)
    {
        auto* line = page.findChild<QLineEdit*>(field);
        line->selectAll();
        QTest::keyClicks(line, text);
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
        const auto root = m_dir->filePath("instance");
        m_instance = std::make_unique<MinecraftInstance>(m_globalSettings.get(),
                                                         std::make_unique<INISettingsObject>(FS::PathCombine(root, "instance.cfg")), root);
        QVERIFY(FS::ensureFolderPathExists(m_instance->gameRoot()));
    }

    void cleanup()
    {
        m_instance.reset();
        m_globalSettings.reset();
        m_dir.reset();
    }

    void editKeepsUnknownData()
    {
        auto first = server("First", "first.example.id");
        first.insert("icon", "aWNvbg==");
        first.insert("acceptTextures", nbt::tag_byte(1));
        first.insert("hidden", nbt::tag_byte(1));
        auto second = server("Second", "second.example.id");
        second.insert("acceptTextures", nbt::tag_byte(0));
        second.insert("hidden", nbt::tag_byte(1));
        nbt::tag_list servers;
        servers.push_back(std::move(first));
        servers.push_back(std::move(second));
        nbt::tag_compound root;
        root.insert("DataVersion", nbt::tag_int(4000));
        write(std::move(servers), std::move(root));

        {
            ServersPage page(m_instance.get());
            open(page);
            QCOMPARE(model(page)->rowCount(), 2);
            select(page, 1);
            type(page, "nameLine", "Renamed");
            page.findChild<QComboBox*>("resourceComboBox")->setCurrentIndex(0);
        }

        auto expectedFirst = server("First", "first.example.id");
        expectedFirst.insert("icon", "aWNvbg==");
        expectedFirst.insert("acceptTextures", nbt::tag_byte(1));
        expectedFirst.insert("hidden", nbt::tag_byte(1));
        auto expectedSecond = server("Renamed", "second.example.id");
        expectedSecond.insert("hidden", nbt::tag_byte(1));
        const auto saved = ServersDat::read(serversPath());
        QVERIFY(saved);
        const auto& list = saved->at("servers").as<nbt::tag_list>();
        QCOMPARE(list.size(), size_t(2));
        QVERIFY(list[0].as<nbt::tag_compound>() == expectedFirst);
        QVERIFY(list[1].as<nbt::tag_compound>() == expectedSecond);
        QVERIFY(saved->has_key("DataVersion", nbt::tag_type::Int));
    }

    void changesWhileClosedAreLoaded()
    {
        QVERIFY(ServersDat::addServer(serversPath(), "First", "first.example.id"));
        QVERIFY(ServersDat::addServer(serversPath(), "Second", "second.example.id"));
        {
            ServersPage page(m_instance.get());
            open(page);
            close(page);
            QVERIFY(ServersDat::addServer(serversPath(), "From the game", "game.example.id"));
            open(page);
            QCOMPARE(names(model(page)), QStringList({ "First", "Second", "From the game" }));
            select(page, 0);
            type(page, "nameLine", "Renamed");
        }
        const auto saved = ServersDat::read(serversPath());
        QVERIFY(saved);
        QCOMPARE(saved->at("servers").as<nbt::tag_list>().size(), size_t(3));
    }

    void unsavedEditSurvivesReopening()
    {
        QVERIFY(ServersDat::addServer(serversPath(), "First", "first.example.id"));
        ServersPage page(m_instance.get());
        open(page);
        select(page, 0);
        type(page, "nameLine", "Renamed");
        close(page);
        open(page);
        QCOMPARE(names(model(page)), QStringList({ "Renamed" }));
        QCOMPARE(page.findChild<QLineEdit*>("nameLine")->text(), QString("Renamed"));
    }

    void reloadKeepsOnlyTheSelectionThatIsStillThere()
    {
        QVERIFY(ServersDat::addServer(serversPath(), "First", "first.example.id"));
        QVERIFY(ServersDat::addServer(serversPath(), "Second", "second.example.id"));
        ServersPage page(m_instance.get());
        const auto* view = page.findChild<QTreeView*>("serversView");
        const auto* nameLine = page.findChild<QLineEdit*>("nameLine");
        open(page);
        select(page, 1);

        close(page);
        open(page);
        QCOMPARE(view->currentIndex().row(), 1);
        QVERIFY(nameLine->isEnabled());

        // The game deleted the first server and added another one: row 1 is a server that the user did not select.
        close(page);
        nbt::tag_list servers;
        servers.push_back(server("Second", "second.example.id"));
        servers.push_back(server("Third", "third.example.id"));
        write(std::move(servers));
        open(page);
        QVERIFY(!view->currentIndex().isValid());
        QVERIFY(!nameLine->isEnabled());
        QCOMPARE(nameLine->text(), QString());
        page.findChild<QLineEdit*>("addressLine")->setEnabled(true);
        type(page, "addressLine", "typed.example.id");
        QCOMPARE(model(page)->index(1, 1).data().toString(), QString("third.example.id"));
    }
};

QTEST_MAIN(ServersPageTest)
#include "ServersPage_test.moc"
