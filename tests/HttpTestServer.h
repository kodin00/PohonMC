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

#include <QElapsedTimer>
#include <QHostAddress>
#include <QList>
#include <QMap>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>

#include <functional>
#include <memory>
#include <utility>

/* Answers HTTP/1.1 requests on localhost and records them. Only used for testing. */
class HttpTestServer : public QTcpServer {
   public:
    struct Request {
        QByteArray method;
        QByteArray target;
        QByteArray body;
        qint64 receivedAt = 0;
        /// by name in lower case
        QMap<QByteArray, QByteArray> headers;
    };
    /// Returns the raw response. An empty one leaves the request unanswered.
    using Handler = std::function<QByteArray(const Request&)>;

    explicit HttpTestServer(Handler handler) : m_handler(std::move(handler))
    {
        m_clock.start();
        connect(this, &QTcpServer::newConnection, this, &HttpTestServer::acceptConnections);
        listen(QHostAddress::LocalHost);
    }

    QUrl url(const QString& path) const { return QUrl(QString("http://127.0.0.1:%1%2").arg(serverPort()).arg(path)); }

    static QByteArray response(const QByteArray& status, const QList<QByteArray>& headers = {}, const QByteArray& body = {})
    {
        QByteArray out = "HTTP/1.1 " + status + "\r\n";
        for (const auto& header : headers) {
            out += header + "\r\n";
        }
        return out + "Content-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
    }

    QList<Request> requests;

   private:
    void acceptConnections()
    {
        while (auto* socket = nextPendingConnection()) {
            auto buffer = std::make_shared<QByteArray>();
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QTcpSocket::readyRead, this, [this, socket, buffer] {
                buffer->append(socket->readAll());
                handle(socket, *buffer);
            });
        }
    }

    void handle(QTcpSocket* socket, QByteArray& buffer)
    {
        const auto headerEnd = buffer.indexOf("\r\n\r\n");
        if (headerEnd < 0) {
            return;
        }
        const auto lines = buffer.left(headerEnd).split('\n');
        qsizetype length = 0;
        for (const auto& line : lines) {
            if (line.toLower().startsWith("content-length:")) {
                length = line.mid(line.indexOf(':') + 1).trimmed().toLongLong();
            }
        }
        if (buffer.size() < headerEnd + 4 + length) {
            return;
        }
        const auto requestLine = lines.first().trimmed().split(' ');
        Request request{ requestLine.value(0), requestLine.value(1), buffer.mid(headerEnd + 4, length), m_clock.elapsed(), {} };
        for (const auto& line : lines.sliced(1)) {
            const auto colon = line.indexOf(':');
            request.headers.insert(line.left(colon).toLower(), line.mid(colon + 1).trimmed());
        }
        buffer.clear();
        requests.append(request);

        const auto answer = m_handler(request);
        if (!answer.isEmpty()) {
            socket->write(answer);
            socket->disconnectFromHost();
        }
    }

    Handler m_handler;
    QElapsedTimer m_clock;
};
