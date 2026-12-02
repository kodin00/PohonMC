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

#include <QJsonObject>
#include <QtEndian>

#include "relay/RelayFrameCodec.h"

class RelayFrameCodecTest : public QObject {
    Q_OBJECT

   private:
    static QByteArray rawFrame(const QByteArray& payload)
    {
        QByteArray frame(4, Qt::Uninitialized);
        qToBigEndian<quint32>(static_cast<quint32>(payload.size()), frame.data());
        return frame + payload;
    }

    //! A valid JSON object whose serialized size is exactly `size` bytes.
    static QByteArray paddedPayload(int size)
    {
        const QByteArray prefix = "{\"type\":\"x\",\"pad\":\"";
        const QByteArray suffix = "\"}";
        return prefix + QByteArray(size - prefix.size() - suffix.size(), 'a') + suffix;
    }

   private slots:
    void roundTrip()
    {
        const QJsonObject object{ { "type", "hello" }, { "protocol", 1 }, { "token", QJsonValue::Null } };
        const QByteArray encoded = RelayProtocol::encodeFrame(object);
        QVERIFY(encoded.size() > 4);
        QCOMPARE(qFromBigEndian<quint32>(encoded.constData()), static_cast<quint32>(encoded.size() - 4));

        RelayFrameReader reader;
        reader.append(encoded);
        QJsonObject out;
        QCOMPARE(reader.next(out), RelayFrameReader::Result::FrameReady);
        QCOMPARE(out, object);
        QCOMPARE(reader.next(out), RelayFrameReader::Result::NeedMoreData);
        QVERIFY(!reader.hasError());
    }

    void splitFrame()
    {
        const QByteArray encoded = RelayProtocol::encodeFrame({ { "type", "welcome" }, { "domain", "a.example.com" } });
        RelayFrameReader reader;
        QJsonObject out;
        // Feed one byte at a time; the frame must only complete with the last byte.
        for (int i = 0; i < encoded.size() - 1; i++) {
            reader.append(encoded.mid(i, 1));
            QCOMPARE(reader.next(out), RelayFrameReader::Result::NeedMoreData);
        }
        reader.append(encoded.right(1));
        QCOMPARE(reader.next(out), RelayFrameReader::Result::FrameReady);
        QCOMPARE(out.value("domain").toString(), QString("a.example.com"));
    }

    void concatenatedFrames()
    {
        RelayFrameReader reader;
        reader.append(RelayProtocol::encodeFrame({ { "type", "a" } }) + RelayProtocol::encodeFrame({ { "type", "b" } }) +
                      RelayProtocol::encodeFrame({ { "type", "c" } }));
        QJsonObject out;
        for (const QString& type : { "a", "b", "c" }) {
            QCOMPARE(reader.next(out), RelayFrameReader::Result::FrameReady);
            QCOMPARE(out.value("type").toString(), type);
        }
        QCOMPARE(reader.next(out), RelayFrameReader::Result::NeedMoreData);
    }

    void maxLengthAccepted()
    {
        RelayFrameReader reader;
        reader.append(rawFrame(paddedPayload(65536)));
        QJsonObject out;
        QCOMPARE(reader.next(out), RelayFrameReader::Result::FrameReady);
        QCOMPARE(out.value("type").toString(), QString("x"));
        QVERIFY(!reader.hasError());
    }

    void tooLongRejected()
    {
        RelayFrameReader reader;
        reader.append(rawFrame(paddedPayload(65537)));
        QJsonObject out;
        QCOMPARE(reader.next(out), RelayFrameReader::Result::Error);
        QVERIFY(reader.hasError());
    }

    void tooLongRejectedFromHeaderAlone()
    {
        // The reader must not wait for 65537 bytes of payload before rejecting the frame.
        QByteArray header(4, Qt::Uninitialized);
        qToBigEndian<quint32>(65537, header.data());
        RelayFrameReader reader;
        reader.append(header);
        QJsonObject out;
        QCOMPARE(reader.next(out), RelayFrameReader::Result::Error);
    }

    void encodeRejectsOversizedObject()
    {
        const QJsonObject big{ { "type", "x" }, { "pad", QString(65536, 'a') } };
        QVERIFY(RelayProtocol::encodeFrame(big).isEmpty());
    }

    void zeroLengthRejected()
    {
        RelayFrameReader reader;
        reader.append(rawFrame({}));
        QJsonObject out;
        QCOMPARE(reader.next(out), RelayFrameReader::Result::Error);
    }

    void invalidJsonRejected()
    {
        RelayFrameReader reader;
        reader.append(rawFrame("{not json"));
        QJsonObject out;
        QCOMPARE(reader.next(out), RelayFrameReader::Result::Error);
        QVERIFY(!reader.errorString().isEmpty());
    }

    void nonObjectRejected()
    {
        for (const QByteArray& payload : { QByteArray("[1,2]"), QByteArray("\"text\""), QByteArray("42") }) {
            RelayFrameReader reader;
            reader.append(rawFrame(payload));
            QJsonObject out;
            QCOMPARE(reader.next(out), RelayFrameReader::Result::Error);
        }
    }

    void missingTypeRejected()
    {
        RelayFrameReader reader;
        reader.append(rawFrame("{\"domain\":\"x\"}"));
        QJsonObject out;
        QCOMPARE(reader.next(out), RelayFrameReader::Result::Error);
    }

    void nonStringTypeRejected()
    {
        RelayFrameReader reader;
        reader.append(rawFrame("{\"type\":5}"));
        QJsonObject out;
        QCOMPARE(reader.next(out), RelayFrameReader::Result::Error);
    }

    void errorIsSticky()
    {
        RelayFrameReader reader;
        reader.append(rawFrame({}));
        QJsonObject out;
        QCOMPARE(reader.next(out), RelayFrameReader::Result::Error);
        reader.append(RelayProtocol::encodeFrame({ { "type", "a" } }));
        QCOMPARE(reader.next(out), RelayFrameReader::Result::Error);
    }
};

QTEST_GUILESS_MAIN(RelayFrameCodecTest)

#include "RelayFrameCodec_test.moc"
