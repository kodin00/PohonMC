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

#include "RelayFrameCodec.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonValue>
#include <QtEndian>

namespace {
constexpr qsizetype HEADER_LENGTH = 4;
}

namespace RelayProtocol {
QByteArray encodeFrame(const QJsonObject& object)
{
    const QByteArray payload = QJsonDocument(object).toJson(QJsonDocument::Compact);
    if (payload.isEmpty() || static_cast<quint64>(payload.size()) > MAX_FRAME_LENGTH)
        return {};

    QByteArray frame(HEADER_LENGTH, Qt::Uninitialized);
    qToBigEndian<quint32>(static_cast<quint32>(payload.size()), frame.data());
    frame.append(payload);
    return frame;
}
}  // namespace RelayProtocol

void RelayFrameReader::append(const QByteArray& data)
{
    if (hasError())
        return;
    m_buffer.append(data);
}

RelayFrameReader::Result RelayFrameReader::next(QJsonObject& frame)
{
    if (hasError())
        return Result::Error;
    if (m_buffer.size() < HEADER_LENGTH)
        return Result::NeedMoreData;

    const quint32 length = qFromBigEndian<quint32>(m_buffer.constData());
    if (length == 0 || length > RelayProtocol::MAX_FRAME_LENGTH)
        return fail(QCoreApplication::translate("RelayFrameReader", "Invalid frame length %1").arg(length));
    if (m_buffer.size() - HEADER_LENGTH < static_cast<qsizetype>(length))
        return Result::NeedMoreData;

    const QByteArray payload = m_buffer.mid(HEADER_LENGTH, length);
    m_buffer.remove(0, HEADER_LENGTH + length);

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError)
        return fail(QCoreApplication::translate("RelayFrameReader", "Invalid JSON in frame: %1").arg(parseError.errorString()));
    if (!document.isObject())
        return fail(QCoreApplication::translate("RelayFrameReader", "Frame is not a JSON object"));

    QJsonObject object = document.object();
    if (!object.value(QStringLiteral("type")).isString())
        return fail(QCoreApplication::translate("RelayFrameReader", "Frame has no string \"type\" field"));

    frame = object;
    return Result::FrameReady;
}

RelayFrameReader::Result RelayFrameReader::fail(const QString& error)
{
    m_error = error;
    m_buffer.clear();
    return Result::Error;
}
