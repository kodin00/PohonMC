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

#include <QTest>

#include "relay/RelayLogMatcher.h"

class RelayLogMatchTest : public QObject {
    Q_OBJECT

   private slots:
    void startedLine_data()
    {
        QTest::addColumn<QString>("line");
        QTest::addColumn<int>("port");  // 0 means no match

        QTest::newRow("vanilla") << "[12:34:56] [Server thread/INFO]: Started serving on 12345" << 12345;
        QTest::newRow("forge") << "[02Dec2026 12:34:56.789] [Server thread/INFO] [net.minecraft.client.server.IntegratedServer/]: Started "
                                  "serving on 12345"
                               << 12345;
        QTest::newRow("xml reformatted")
            << "[12:34:56] [Server thread/INFO] [net.minecraft.client.server.IntegratedServer]: Started serving on 12345" << 12345;
        QTest::newRow("trailing newline") << "[12:34:56] [Server thread/INFO]: Started serving on 12345\r\n" << 12345;
        QTest::newRow("ansi wrapped") << "\x1b[32m[12:34:56] [Server thread/INFO]: Started serving on 12345\x1b[0m" << 12345;
        QTest::newRow("button") << "[12:34:56] [Render thread/INFO]: Started serving on 12345" << 12345;
        QTest::newRow("button, forge")
            << "[02Dec2026 12:34:56.789] [Render thread/INFO] [net.minecraft.client.server.IntegratedServer/]: Started serving on 12345"
            << 12345;
        QTest::newRow("button, 26.2") << "[12:34:56] [Render thread/INFO]: Published LAN server on port 12345" << 12345;
        QTest::newRow("command, 26.2") << "[12:34:56] [Server thread/INFO]: Published LAN server on port 12345" << 12345;
        QTest::newRow("button, 1.12") << "[12:34:56] [Client thread/INFO]: Started on 12345" << 12345;
        QTest::newRow("button, 1.12 forge")
            << "[12:34:56] [Client thread/INFO] [net.minecraft.server.integrated.IntegratedServer]: Started on 12345" << 12345;
        QTest::newRow("generic text on render thread") << "[12:34:56] [Render thread/INFO]: Started on 12345" << 0;
        QTest::newRow("other thread") << "[12:34:56] [Worker-Main-1/INFO]: Started serving on 12345" << 0;
        QTest::newRow("port 1") << "[12:34:56] [Server thread/INFO]: Started serving on 1" << 1;
        QTest::newRow("port 65535") << "[12:34:56] [Server thread/INFO]: Started serving on 65535" << 65535;
        QTest::newRow("port 0") << "[12:34:56] [Server thread/INFO]: Started serving on 0" << 0;
        QTest::newRow("port 65536") << "[12:34:56] [Server thread/INFO]: Started serving on 65536" << 0;
        QTest::newRow("port too many digits") << "[12:34:56] [Server thread/INFO]: Started serving on 123456" << 0;
        QTest::newRow("chat spoof") << "[12:34:56] [Render thread/INFO]: [CHAT] Started serving on 12345" << 0;
        QTest::newRow("chat spoof, 26.2") << "[12:34:56] [Render thread/INFO]: [CHAT] Published LAN server on port 12345" << 0;
        QTest::newRow("chat spoof, 1.12") << "[12:34:56] [Client thread/INFO]: [CHAT] Started on 12345" << 0;
        QTest::newRow("chat spoof, forge") << "[02Dec2026 12:34:56.789] [Render thread/INFO] "
                                              "[net.minecraft.client.gui.components.ChatComponent/]: [CHAT] Started serving on 12345"
                                           << 0;
        QTest::newRow("chat spoof on server thread") << "[12:34:56] [Server thread/INFO]: <Player> Started serving on 12345" << 0;
        QTest::newRow("unrelated") << "[12:34:56] [Server thread/INFO]: Done (1.2s)!" << 0;
    }

    void startedLine()
    {
        QFETCH(QString, line);
        QFETCH(int, port);

        const auto result = RelayLogMatcher::parseLanStartedPort(line);
        if (port == 0) {
            QVERIFY(!result.has_value());
        } else {
            QVERIFY(result.has_value());
            QCOMPARE(static_cast<int>(*result), port);
        }
    }

    void stoppingLine_data()
    {
        QTest::addColumn<QString>("line");
        QTest::addColumn<bool>("matches");

        QTest::newRow("vanilla") << "[12:34:56] [Server thread/INFO]: Stopping server" << true;
        QTest::newRow("forge") << "[02Dec2026 12:34:56.789] [Server thread/INFO] [net.minecraft.server.MinecraftServer/]: Stopping server"
                               << true;
        QTest::newRow("xml reformatted") << "[12:34:56] [Server thread/INFO] [net.minecraft.server.MinecraftServer]: Stopping server"
                                         << true;
        QTest::newRow("ansi wrapped") << "\x1b[33m[12:34:56] [Server thread/INFO]: Stopping server\x1b[m" << true;
        QTest::newRow("chat spoof") << "[12:34:56] [Render thread/INFO]: [CHAT] Stopping server" << false;
        QTest::newRow("unpublished") << "[12:34:56] [Render thread/INFO]: Unpublishing integrated server (was on port 12345)" << true;
        QTest::newRow("unpublished by command")
            << "[12:34:56] [Server thread/INFO]: Unpublishing integrated server (was on port 12345)" << true;
        QTest::newRow("unpublish chat spoof")
            << "[12:34:56] [Render thread/INFO]: [CHAT] Unpublishing integrated server (was on port 12345)" << false;
        QTest::newRow("prefix only") << "[12:34:56] [Server thread/INFO]: Stopping server now" << false;
        QTest::newRow("unrelated") << "[12:34:56] [Server thread/INFO]: Started serving on 12345" << false;
    }

    void stoppingLine()
    {
        QFETCH(QString, line);
        QFETCH(bool, matches);
        QCOMPARE(RelayLogMatcher::isLanStoppedLine(line), matches);
    }
};

QTEST_GUILESS_MAIN(RelayLogMatchTest)

#include "RelayLogMatch_test.moc"
