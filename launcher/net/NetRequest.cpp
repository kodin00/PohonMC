// SPDX-License-Identifier: GPL-3.0-only
/*
 *  Prism Launcher - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *  Copyright (C) 2023 TheKodeToad <TheKodeToad@proton.me>
 *  Copyright (C) 2023 Rachel Powers <508861+Ryex@users.noreply.github.com>
 *  Copyright (c) 2023 Trial97 <alexandru.tripon97@gmail.com>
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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "NetRequest.h"

#include <QDateTime>
#include <QFileInfo>
#include <QLocale>
#include <QNetworkReply>
#include <QTimeZone>
#include <QUrl>
#include <cstdint>
#include <memory>
#include <utility>

#if defined(LAUNCHER_APPLICATION)
#include "Application.h"
#include "settings/SettingsObject.h"
#endif
#include "BuildConfig.h"

#include "MMCTime.h"
#include "StringUtils.h"

namespace Net {

// redirects that are followed here because Qt did not do it
constexpr int MAX_REDIRECTS = 10;

static bool isSameServer(const QUrl& a, const QUrl& b)
{
    const auto port = [](const QUrl& url) { return url.port(url.scheme() == "https" ? 443 : 80); };
    return a.scheme() == b.scheme() && a.host() == b.host() && port(a) == port(b);
}

NetRequest::NetRequest() : Task()
{
    connect(&m_retryTimer, &QTimer::timeout, this, &NetRequest::executeTask);
}

void NetRequest::addValidator(Validator* v)
{
    m_sink->addValidator(v);
}

void NetRequest::executeTask()
{
    setStatus(tr("Requesting %1").arg(StringUtils::truncateUrlHumanFriendly(m_url, 80)));

    if (getState() == Task::State::AbortedByUser) {
        qCWarning(logCat) << getUid().toString() << "Attempt to start an aborted Request:" << m_url.toString();
        emit aborted();
        emit finished();
        return;
    }

    m_failReason.clear();
    m_redirectError = QNetworkReply::NoError;

    const auto redirect = std::exchange(m_redirect, std::nullopt);
    if (!redirect) {
        m_redirectCount = 0;
    }

    QNetworkRequest request(redirect ? redirect->url : m_url);
    m_state = m_sink->init(request);
    switch (m_state) {
        case State::Succeeded:
            qCDebug(logCat) << getUid().toString() << "Request cache hit" << m_url.toString();
            emit succeeded();
            emit finished();
            return;
        case State::Running:
            qCDebug(logCat) << getUid().toString() << "Running" << m_url.toString();
            break;
        case State::Inactive:
        case State::Failed:
            m_failReason = m_sink->failReason();
            emit failed(m_sink->failReason());
            emit finished();
            return;
        case State::AbortedByUser:
            emit aborted();
            emit finished();
            return;
    }

#if defined(LAUNCHER_APPLICATION)
    auto user_agent = APPLICATION->getUserAgent();
#else
    auto user_agent = BuildConfig.USER_AGENT;
#endif

    const bool sameServer = isSameServer(request.url(), m_url);
    for (auto& header_proxy : m_headerProxies) {
        if (sameServer || header_proxy->checksServer()) {
            header_proxy->writeHeaders(request);
        }
    }
    const bool hasApiKey = request.hasRawHeader("x-api-key");
    // We don't want to share our user agent in case the official launcher key is used.
    if (!hasApiKey && !(redirect && redirect->hideUserAgent)) {
        request.setHeader(QNetworkRequest::UserAgentHeader, user_agent.toUtf8());
    }
    if (hasApiKey || request.hasRawHeader("Authorization")) {
        // Qt sends all headers to every server that it is redirected to
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    }

#if defined(LAUNCHER_APPLICATION)
    request.setTransferTimeout(APPLICATION->settings()->get("RequestTimeout").toInt() * 1000);
#else
    request.setTransferTimeout();
#endif

    request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);

    m_last_progress_time = m_clock.now();
    m_last_progress_bytes = 0;

    QNetworkReply* rep = nullptr;
    if (redirect && redirect->useGet) {
        // nothing is sent any more
        request.setRawHeader("Content-Type", QByteArray());
        rep = m_network->get(request);
    } else {
        rep = getReply(request);
    }
    if (rep == nullptr)  // it failed
        return;
    if (m_reply) {
        // this can be called by a signal of the old reply
        m_reply->disconnect(this);
        m_reply.release()->deleteLater();
    }
    m_reply.reset(rep);
    connect(rep, &QNetworkReply::uploadProgress, this, &NetRequest::onProgress);
    connect(rep, &QNetworkReply::downloadProgress, this, &NetRequest::onProgress);
    connect(rep, &QNetworkReply::finished, this, &NetRequest::downloadFinished);
    connect(rep, &QNetworkReply::errorOccurred, this, &NetRequest::downloadError);
    connect(rep, &QNetworkReply::sslErrors, this, &NetRequest::sslErrors);
    connect(rep, &QNetworkReply::readyRead, this, &NetRequest::downloadReadyRead);
}

void NetRequest::onProgress(qint64 bytesReceived, qint64 bytesTotal)
{
    auto now = m_clock.now();
    auto elapsed = now - m_last_progress_time;

    // use milliseconds for speed precision
    auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed);
    auto bytes_received_since = bytesReceived - m_last_progress_bytes;
    auto dl_speed_bps = (double)bytes_received_since / elapsed_ms.count() * 1000;
    auto remaining_time_s = (bytesTotal - bytesReceived) / dl_speed_bps;

    //: Current amount of bytes downloaded, out of the total amount of bytes in the download
    QString dl_progress =
        tr("%1 / %2").arg(StringUtils::humanReadableFileSize(bytesReceived)).arg(StringUtils::humanReadableFileSize(bytesTotal));

    QString dl_speed_str;
    if (elapsed_ms.count() > 0) {
        auto str_eta = bytesTotal > 0 ? Time::humanReadableDuration(remaining_time_s) : tr("unknown");
        //: Download speed, in bytes per second (remaining download time in parenthesis)
        dl_speed_str = tr("%1 /s (%2)").arg(StringUtils::humanReadableFileSize(dl_speed_bps)).arg(str_eta);
    } else {
        //: Download speed at 0 bytes per second
        dl_speed_str = tr("0 B/s");
    }

    setDetails(dl_progress + "\n" + dl_speed_str);

    setProgress(bytesReceived, bytesTotal);
}

void NetRequest::downloadError(QNetworkReply::NetworkError error)
{
    if (error == QNetworkReply::OperationCanceledError) {
        qCCritical(logCat) << getUid().toString() << "Aborted" << m_url.toString();
        m_state = State::Failed;
    } else if (replyStatusCode() == 429 /* HTTP Too Many Requests*/ && m_options & Option::AutoRetry) {
        qCDebug(logCat) << getUid().toString() << "Rate Limited!";
        int64_t delay = 10 * std::pow(2, m_retryCount);
        if (m_reply->hasRawHeader("Retry-After")) {
            auto retryAfter = m_reply->rawHeader("Retry-After");
            if (retryAfter.trimmed().endsWith("GMT")) /* HTTP Date format */ {
                auto afterTimestamp = QDateTime::fromString(QString::fromUtf8(retryAfter.trimmed()), "ddd, dd MMM yyyy HH:mm:ss 'GMT'");
                afterTimestamp.setTimeZone(QTimeZone::UTC);
                auto now = QDateTime::currentDateTimeUtc();
                delay = now.secsTo(afterTimestamp);
            } else {
                delay = retryAfter.toLong();
            }
        }
        handleAutoRetry(qMax<int64_t>(delay, 0));
    } else {
        if (m_options & Option::AcceptLocalFiles) {
            if (m_sink->hasLocalData()) {
                m_state = State::Succeeded;
                return;
            }
        }
        // error happened during download.
        qCCritical(logCat) << getUid().toString() << "Failed" << m_url.toString() << "with error" << error;
        if (m_reply)
            qCCritical(logCat) << getUid().toString() << "HTTP status:" << replyStatusCode() << errorString();
        if (m_errorResponse.size() > 0)
            qCCritical(logCat) << getUid().toString() << "Response from server:" << m_errorResponse;
        m_state = State::Failed;
    }
}

void NetRequest::sslErrors(const QList<QSslError>& errors)
{
    int i = 1;
    for (auto error : errors) {
        qCCritical(logCat).nospace() << getUid().toString() << " Request " << m_url.toString() << " SSL Error #" << i << ": "
                                     << error.errorString();
        auto cert = error.certificate();
        qCCritical(logCat) << getUid().toString() << "Certificate in question:\n" << cert.toText();
        i++;
    }
}

auto NetRequest::handleRedirect() -> bool
{
    // Location is also valid in other answers, for example to name the resource that a 201 Created is about
    const int status = replyStatusCode();
    if (status < 300 || status > 399 || m_state == State::AbortedByUser) {
        return false;
    }
    // Qt has already followed as many redirects as it allows, or it has refused one
    if (m_reply->error() == QNetworkReply::TooManyRedirectsError || m_reply->error() == QNetworkReply::InsecureRedirectError) {
        return false;
    }

    QUrl redirect = m_reply->header(QNetworkRequest::LocationHeader).toUrl();
    if (!redirect.isValid()) {
        if (!m_reply->hasRawHeader("Location")) {
            // no redirect -> it's fine to continue
            return false;
        }
        // there is a Location header, but it's not correct. we need to apply some workarounds...
        QByteArray redirectBA = m_reply->rawHeader("Location");
        if (redirectBA.size() == 0) {
            // empty, yet present redirect header? WTF?
            return false;
        }
        const QString redirectStr = QString::fromUtf8(redirectBA);

        /*
         * Make sure the URL is parsed in tolerant mode. Qt doesn't parse the location header in tolerant mode, which causes issues.
         * FIXME: report Qt bug for this
         */
        redirect = QUrl(redirectStr, QUrl::TolerantMode);
        if (redirect.isValid()) {
            // it can be relative to the current URL, see http://tools.ietf.org/html/rfc3986#section-4.2
            redirect = m_reply->url().resolved(redirect);
        }
        if (!redirect.isValid()) {
            qCWarning(logCat) << getUid().toString() << "Failed to parse redirect URL:" << redirectStr;
            downloadError(QNetworkReply::ProtocolFailure);
            return false;
        }
        qCDebug(logCat) << getUid().toString() << "Fixed location header:" << redirect;
    } else {
        qCDebug(logCat) << getUid().toString() << "Location header:" << redirect;
    }

    if (redirect.scheme() == "http" && m_reply->url().scheme() == "https") {
        refuseRedirect(QNetworkReply::InsecureRedirectError, tr("Insecure redirect"));
        return false;
    }
    if (redirect.scheme() != "http" && redirect.scheme() != "https") {
        refuseRedirect(QNetworkReply::ProtocolUnknownError, tr("Unsupported redirect"));
        return false;
    }
    if (m_redirectCount >= MAX_REDIRECTS) {
        refuseRedirect(QNetworkReply::TooManyRedirectsError, tr("Too many redirects"));
        return false;
    }
    m_redirectCount++;

    // like Qt, only repeat the request when the status asks for that
    const bool useGet = m_reply->operation() == QNetworkAccessManager::GetOperation || (status != 307 && status != 308);
    m_redirect = Redirect{ redirect, useGet, !m_reply->request().hasRawHeader("User-Agent") };
    qCDebug(logCat) << getUid().toString() << "Following redirect to" << redirect.toString();
    executeTask();

    return true;
}

void NetRequest::refuseRedirect(QNetworkReply::NetworkError error, const QString& reason)
{
    m_redirectError = error;
    m_failReason = reason;
    downloadError(error);
}

void NetRequest::handleAutoRetry(int64_t delay)
{
    m_retryCount++;
    if (delay > 60 || m_retryCount > 4) {
        /* 1 minute is too long to wait for retry, fail for now */
        m_state = State::Failed;
        auto retryAfter = QDateTime::currentDateTime().addSecs(delay);
        // reported by downloadFinished(), which always follows
        m_failReason = tr("Request Rate Limited for %n second(s): Retry After %1", "seconds", delay)
                           .arg(retryAfter.toLocalTime().toString(QLocale::system().dateTimeFormat(QLocale::ShortFormat)));
        return;
    } else {
        qCDebug(logCat) << getUid().toString() << "Retyring Request in" << delay << "seconds";
        setStatus(tr("Rate Limited: Waiting %n second(s)", "seconds", delay));
        m_retryTimer.setTimerType(Qt::VeryCoarseTimer);
        m_retryTimer.setSingleShot(true);
        m_retryTimer.setInterval(delay * 1000);
        m_retryTimer.start();
    }
}

void NetRequest::downloadFinished()
{
    // currently waiting for retry
    if (m_retryTimer.isActive()) {
        return;
    }

    // handle HTTP redirection first
    if (handleRedirect()) {
        qCDebug(logCat) << getUid().toString() << "Request redirected:" << m_url.toString();
        return;
    }

    // if the download failed before this point ...
    if (m_state == State::Succeeded)  // pretend to succeed so we continue processing :)
    {
        qCDebug(logCat) << getUid().toString() << "Request failed but we are allowed to proceed:" << m_url.toString();
        m_sink->abort();
        emit succeeded();
        emit finished();
        return;
    } else if (m_state == State::Failed) {
        qCDebug(logCat) << getUid().toString() << "Request failed in previous step:" << m_url.toString();
        if (m_failReason.isEmpty() && m_reply->error() == QNetworkReply::NoError) {
            // the transfer was fine, so it was the sink that failed; aborting it can replace its reason
            m_failReason = m_sink->failReason();
        }
        m_sink->abort();
        if (m_failReason.isEmpty()) {
            m_failReason = m_reply->errorString();
        }
        emit failed(m_failReason);
        emit finished();
        return;
    } else if (m_state == State::AbortedByUser) {
        qCDebug(logCat) << getUid().toString() << "Request aborted in previous step:" << m_url.toString();
        m_sink->abort();
        emit aborted();
        emit finished();
        return;
    }

    // make sure we got all the remaining data, if any
    auto data = m_reply->readAll();
    if (data.size()) {
        qCDebug(logCat) << getUid().toString() << "Writing extra" << data.size() << "bytes";
        m_state = m_sink->write(data);
        if (m_state != State::Succeeded) {
            qCDebug(logCat) << getUid().toString() << "Request failed to write:" << m_url.toString();
            m_failReason = m_sink->failReason();
            m_sink->abort();
            emit failed(m_failReason);
            emit finished();
            return;
        }
    }

    // otherwise, finalize the whole graph
    m_state = m_sink->finalize(*m_reply.get());
    if (m_state != State::Succeeded) {
        qCDebug(logCat) << getUid().toString() << "Request failed to finalize:" << m_url.toString();
        m_failReason = m_sink->failReason();
        m_sink->abort();
        emit failed(m_failReason);
        emit finished();
        return;
    }

    qCDebug(logCat) << getUid().toString() << "Request succeeded:" << m_url.toString();
    emit succeeded();
    emit finished();
}

void NetRequest::downloadReadyRead()
{
    const int status = replyStatusCode();
    if (status >= 300 && status <= 399 && m_reply->hasRawHeader("Location")) {
        // the text of a redirect is not the content, downloadFinished() handles it
        return;
    }

    if (m_state == State::Running) {
        auto data = m_reply->readAll();
        m_state = m_sink->write(data);
        if (replyStatusCode() >= 400) {
            m_errorResponse.append(data);
        }
        if (m_state == State::Failed) {
            qCCritical(logCat) << getUid().toString() << "Failed to process response chunk:" << m_sink->failReason();
        }
        // qDebug() << "Request" << m_url.toString() << "gained" << data.size() << "bytes";
    } else {
        qCCritical(logCat) << getUid().toString() << "Cannot write download data! illegal status" << m_status;
    }
}

auto NetRequest::abort() -> bool
{
    m_state = State::AbortedByUser;

    const bool waitingForRetry = m_retryTimer.isActive();
    m_retryTimer.stop();
    if (waitingForRetry && m_reply->isFinished()) {
        // the reply has nothing left to abort, so it will not lead to downloadFinished()
        m_sink->abort();
        emit aborted();
        emit finished();
        return true;
    }

    if (m_reply) {
        disconnect(m_reply.get(), &QNetworkReply::errorOccurred, nullptr, nullptr);
        m_reply->abort();
    }
    return true;
}

int NetRequest::replyStatusCode() const
{
    return m_reply ? m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() : -1;
}

QNetworkReply::NetworkError NetRequest::error() const
{
    if (m_redirectError != QNetworkReply::NoError) {
        return m_redirectError;
    }
    return m_reply ? m_reply->error() : QNetworkReply::NoError;
}

QUrl NetRequest::url() const
{
    return m_url;
}

QString NetRequest::errorString() const
{
    if (m_redirectError != QNetworkReply::NoError) {
        return m_failReason;
    }
    return m_reply ? m_reply->errorString() : "";
}

void NetRequest::enableAutoRetry(bool enable)
{
    if (enable) {
        m_options |= Option::AutoRetry;
    } else {
        m_options &= ~static_cast<int>(Option::AutoRetry);
    }
}

}  // namespace Net
