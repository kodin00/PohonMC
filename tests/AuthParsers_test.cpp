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

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

#include "minecraft/auth/Parsers.h"

class AuthParsersTest : public QObject {
    Q_OBJECT

    static QByteArray profileReply(const QByteArray& textures)
    {
        const QJsonObject property{ { "name", "textures" }, { "value", QString::fromLatin1(textures.toBase64()) } };
        return QJsonDocument(QJsonObject{ { "id", "a" }, { "name", "b" }, { "properties", QJsonArray{ property } } }).toJson();
    }

   private slots:
    void unexpectedMojangProfileIsRejected_data()
    {
        QTest::addColumn<QByteArray>("reply");
        QTest::newRow("reply is an array") << QByteArray("[]");
        QTest::newRow("textures are an array") << profileReply("[]");
    }

    void unexpectedMojangProfileIsRejected()
    {
        QFETCH(QByteArray, reply);
        MinecraftProfile profile;
        QVERIFY(!Parsers::parseMinecraftProfileMojang(reply, profile));
    }

    void mojangProfileIsRead()
    {
        const QJsonObject skin{ { "url", "http://textures.minecraft.net/texture/1" } };
        const QJsonObject textures{ { "textures", QJsonObject{ { "SKIN", skin } } } };
        auto reply = profileReply(QJsonDocument(textures).toJson());
        MinecraftProfile profile;
        QVERIFY(Parsers::parseMinecraftProfileMojang(reply, profile));
        QCOMPARE(profile.name, QString("b"));
        QCOMPARE(profile.skin.url, QString("https://textures.minecraft.net/texture/1"));
    }
};

QTEST_GUILESS_MAIN(AuthParsersTest)

#include "AuthParsers_test.moc"
