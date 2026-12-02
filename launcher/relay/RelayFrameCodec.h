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

#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>

namespace RelayProtocol {
//! Version of the lanrelay protocol sent in the hello frame.
constexpr int PROTOCOL_VERSION = 1;
//! Largest allowed frame payload in bytes.
constexpr quint32 MAX_FRAME_LENGTH = 65536;

/**
 * Encodes a JSON object as a control-port frame: u32 big-endian length followed by compact UTF-8 JSON.
 * Returns an empty array if the payload would exceed MAX_FRAME_LENGTH.
 */
QByteArray encodeFrame(const QJsonObject& object);
}  // namespace RelayProtocol

/**
 * Collects bytes from the control connection and splits them into frames.
 * A frame is valid when its length is 1..MAX_FRAME_LENGTH and its payload is a JSON object
 * with a string "type". Any violation puts the reader into a permanent error state.
 */
class RelayFrameReader {
   public:
    enum class Result { NeedMoreData, FrameReady, Error };

    void append(const QByteArray& data);

    //! Extracts the next complete frame into `frame`. Call repeatedly until it stops returning FrameReady.
    Result next(QJsonObject& frame);

    bool hasError() const { return !m_error.isEmpty(); }
    QString errorString() const { return m_error; }

   private:
    Result fail(const QString& error);

    QByteArray m_buffer;
    QString m_error;
};
