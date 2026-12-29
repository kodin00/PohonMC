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

#include <QDateTime>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <net/Download.h>
#include <net/NetJob.h>
#include <net/PasteUpload.h>
#include <net/Upload.h>

#include "HttpTestServer.h"

/* Refuses every chunk. Only used for testing. */
class RefusingValidator : public Net::Validator {
   public:
    bool init(QNetworkRequest&) override { return true; }
    bool write(QByteArray&) override { return false; }
    bool abort() override { return true; }
    bool validate(QNetworkReply&) override { return true; }
};

class NetRequestTest : public QObject {
    Q_OBJECT

    static constexpr int s_timeout = 20000;

    QNetworkAccessManager m_network;

    /// Runs the task and checks that it ends exactly once.
    void run(Task& task)
    {
        QSignalSpy finished(&task, &Task::finished);
        task.start();
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), s_timeout);
        // let a second signal arrive, if there is one
        QTest::qWait(100);
        QCOMPARE(finished.count(), 1);
    }

   private slots:
    void init()
    {
        m_network.setProxy(QNetworkProxy::NoProxy);
        m_network.setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
    }

    void test_createdWithLocationIsNotARedirect()
    {
        HttpTestServer server([](const HttpTestServer::Request& request) {
            if (request.target == "/codes") {
                return HttpTestServer::response("201 Created", { "Location: /codes/PM-1" }, R"({"code":"PM-1"})");
            }
            return HttpTestServer::response("405 Method Not Allowed");
        });
        auto [request, response] = Net::Upload::makeByteArray(server.url("/codes"), "{}");
        request->setNetwork(&m_network);

        run(*request);

        QCOMPARE(server.requests.size(), 1);
        QVERIFY2(request->wasSuccessful(), qPrintable(request->failReason()));
        QCOMPARE(request->replyStatusCode(), 201);
        QCOMPARE(*response, QByteArray(R"({"code":"PM-1"})"));
    }

    void test_redirectIsFollowed_data()
    {
        QTest::addColumn<QNetworkRequest::RedirectPolicy>("policy");

        QTest::newRow("by Qt") << QNetworkRequest::NoLessSafeRedirectPolicy;
        QTest::newRow("by NetRequest") << QNetworkRequest::ManualRedirectPolicy;
    }

    void test_redirectIsFollowed()
    {
        QFETCH(QNetworkRequest::RedirectPolicy, policy);
        m_network.setRedirectPolicy(policy);

        HttpTestServer server([](const HttpTestServer::Request& request) {
            if (request.target == "/start") {
                return HttpTestServer::response("302 Found", { "Location: /target" });
            }
            return HttpTestServer::response("200 OK", {}, "content");
        });
        auto [request, response] = Net::Download::makeByteArray(server.url("/start"));
        request->setNetwork(&m_network);

        run(*request);

        QVERIFY2(request->wasSuccessful(), qPrintable(request->failReason()));
        QCOMPARE(server.requests.size(), 2);
        QCOMPARE(server.requests.last().target, QByteArray("/target"));
        QCOMPARE(*response, QByteArray("content"));
    }

    void test_redirectLoopFails_data()
    {
        QTest::addColumn<QNetworkRequest::RedirectPolicy>("policy");

        QTest::newRow("by Qt") << QNetworkRequest::NoLessSafeRedirectPolicy;
        QTest::newRow("by NetRequest") << QNetworkRequest::ManualRedirectPolicy;
    }

    void test_redirectLoopFails()
    {
        QFETCH(QNetworkRequest::RedirectPolicy, policy);
        m_network.setRedirectPolicy(policy);

        HttpTestServer server([](const HttpTestServer::Request& request) {
            if (request.target == "/loop") {
                return HttpTestServer::response("302 Found", { "Location: /loop" });
            }
            return HttpTestServer::response("200 OK");
        });
        auto [request, response] = Net::Download::makeByteArray(server.url("/loop"));
        request->setNetwork(&m_network);

        run(*request);

        QCOMPARE(request->getState(), Task::State::Failed);
        QCOMPARE_LE(server.requests.size(), 100);
    }

    void test_rateLimitGivesUp()
    {
        HttpTestServer server(
            [](const HttpTestServer::Request&) { return HttpTestServer::response("429 Too Many Requests", { "Retry-After: 3600" }); });
        auto [request, response] = Net::Download::makeByteArray(server.url("/limited"));
        request->setNetwork(&m_network);
        request->enableAutoRetry(true);
        QSignalSpy failed(request.get(), &Task::failed);

        run(*request);

        QCOMPARE(server.requests.size(), 1);
        QCOMPARE(request->getState(), Task::State::Failed);
        QCOMPARE(failed.count(), 1);
        QVERIFY2(request->failReason().contains("Rate Limited"), qPrintable(request->failReason()));
        QCOMPARE(failed.first().first().toString(), request->failReason());
    }

    void test_rateLimitDate_data()
    {
        QTest::addColumn<QByteArray>("timeZone");
        QTest::addColumn<int>("offset");
        QTest::addColumn<int>("minimumWait");

        QTest::newRow("east of UTC") << QByteArray("WIB-7") << 4 << 1000;
        QTest::newRow("west of UTC") << QByteArray("EST5") << 4 << 1000;
        QTest::newRow("in the past") << QByteArray("UTC0") << -100 << 0;
    }

    void test_rateLimitDate()
    {
        QFETCH(QByteArray, timeZone);
        QFETCH(int, offset);
        QFETCH(int, minimumWait);

        const bool hadTimeZone = qEnvironmentVariableIsSet("TZ");
        const auto oldTimeZone = qgetenv("TZ");
        const auto restore = qScopeGuard([&] { hadTimeZone ? qputenv("TZ", oldTimeZone) : qunsetenv("TZ"); });
        qputenv("TZ", timeZone);

        int answered = 0;
        HttpTestServer server([&answered, offset](const HttpTestServer::Request&) {
            if (answered++ > 0) {
                return HttpTestServer::response("200 OK");
            }
            const auto date = QLocale::c().toString(QDateTime::currentDateTimeUtc().addSecs(offset), "ddd, dd MMM yyyy HH:mm:ss 'GMT'");
            return HttpTestServer::response("429 Too Many Requests", { "Retry-After: " + date.toLatin1() });
        });
        auto [request, response] = Net::Download::makeByteArray(server.url("/limited"));
        request->setNetwork(&m_network);
        request->enableAutoRetry(true);

        run(*request);

        QVERIFY2(request->wasSuccessful(), qPrintable(request->failReason()));
        QCOMPARE(server.requests.size(), 2);
        QCOMPARE_GE(server.requests[1].receivedAt - server.requests[0].receivedAt, minimumWait);
    }

    void test_abortWhileRateLimited()
    {
        HttpTestServer server(
            [](const HttpTestServer::Request&) { return HttpTestServer::response("429 Too Many Requests", { "Retry-After: 3" }); });
        auto [request, response] = Net::Download::makeByteArray(server.url("/limited"));
        request->setNetwork(&m_network);
        request->enableAutoRetry(true);
        QSignalSpy aborted(request.get(), &Task::aborted);
        QSignalSpy finished(request.get(), &Task::finished);

        request->start();
        QTRY_VERIFY_WITH_TIMEOUT(request->getStatus().contains("Rate Limited"), s_timeout);
        QVERIFY(request->abort());

        QCOMPARE(aborted.count(), 1);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(request->getState(), Task::State::AbortedByUser);

        // the retry must not happen any more
        QTest::qWait(5000);
        QCOMPARE(server.requests.size(), 1);
        QCOMPARE(aborted.count(), 1);
        QCOMPARE(finished.count(), 1);
    }

    void test_abortWhileDownloading()
    {
        HttpTestServer server([](const HttpTestServer::Request&) { return QByteArray(); });
        auto [request, response] = Net::Download::makeByteArray(server.url("/silent"));
        request->setNetwork(&m_network);
        QSignalSpy aborted(request.get(), &Task::aborted);
        QSignalSpy finished(request.get(), &Task::finished);

        request->start();
        QTRY_COMPARE_WITH_TIMEOUT(server.requests.size(), 1, s_timeout);
        QVERIFY(request->abort());

        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, s_timeout);
        QCOMPARE(aborted.count(), 1);
        QCOMPARE(request->getState(), Task::State::AbortedByUser);
    }

    void test_writeFailureIsNamed()
    {
        QTemporaryDir dir;
        HttpTestServer server([](const HttpTestServer::Request&) { return HttpTestServer::response("200 OK", {}, "content"); });
        auto request = Net::Download::makeFile(server.url("/file"), dir.filePath("file"));
        request->setNetwork(&m_network);
        request->addValidator(new RefusingValidator);

        run(*request);

        QCOMPARE(request->getState(), Task::State::Failed);
        QVERIFY2(request->failReason().contains("Failed writing into"), qPrintable(request->failReason()));
        QVERIFY(!QFile::exists(dir.filePath("file")));
    }

    void test_networkErrorIsNamed()
    {
        QTemporaryDir dir;
        HttpTestServer server([](const HttpTestServer::Request&) { return HttpTestServer::response("404 Not Found", {}, "missing"); });
        auto request = Net::Download::makeFile(server.url("/file"), dir.filePath("file"));
        request->setNetwork(&m_network);

        run(*request);

        QCOMPARE(request->getState(), Task::State::Failed);
        QCOMPARE(request->failReason(), request->errorString());
        QVERIFY(!QFile::exists(dir.filePath("file")));
    }

    void test_logUploadKeepsText()
    {
        const QString log = QString::fromUtf8("-XX:+UseG1GC a%20b & c=d \xC3\xA9\n1.20.1+build.10");
        HttpTestServer server([](const HttpTestServer::Request&) {
            return HttpTestServer::response("200 OK", {}, "{\"success\":true,\"url\":\"https://example.com/abc\"}");
        });
        PasteUpload upload(log, server.url("").toString(), PasteUpload::Mclogs);
        upload.setNetwork(&m_network);

        run(upload);

        QVERIFY2(upload.wasSuccessful(), qPrintable(upload.failReason()));
        QCOMPARE(upload.pasteLink(), QString("https://example.com/abc"));
        QCOMPARE(server.requests.size(), 1);
        // decode the body like a server decodes a form
        auto body = server.requests.first().body;
        QVERIFY(body.startsWith("content="));
        QVERIFY(!body.contains('&'));
        const auto received = QByteArray::fromPercentEncoding(body.mid(8).replace('+', ' '));
        QCOMPARE(QString::fromUtf8(received), log);
    }

    void test_logUploadNamesServerError()
    {
        HttpTestServer server([](const HttpTestServer::Request&) {
            return HttpTestServer::response("200 OK", {}, R"({"success":false,"error":"log is too large"})");
        });
        PasteUpload upload("log", server.url("").toString(), PasteUpload::Mclogs);
        upload.setNetwork(&m_network);
        QSignalSpy failed(&upload, &Task::failed);

        run(upload);

        QCOMPARE(upload.getState(), Task::State::Failed);
        QVERIFY2(upload.failReason().contains("log is too large"), qPrintable(upload.failReason()));
        QCOMPARE(failed.count(), 1);
        QCOMPARE(failed.first().first().toString(), upload.failReason());
    }

    void test_abortJobBeforeItsFirstRequest()
    {
        HttpTestServer server([](const HttpTestServer::Request&) { return HttpTestServer::response("200 OK", {}, "content"); });
        NetJob job("test", &m_network);
        auto [request, response] = Net::Download::makeByteArray(server.url("/file"));
        job.addNetAction(request);
        QSignalSpy aborted(&job, &Task::aborted);
        QSignalSpy finished(&job, &Task::finished);

        job.start();
        QVERIFY(job.abort());
        QTest::qWait(1000);

        QCOMPARE(aborted.count(), 1);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(job.getState(), Task::State::AbortedByUser);
        QCOMPARE(server.requests.size(), 0);
    }

    void test_abortJobWhileDownloading()
    {
        HttpTestServer server([](const HttpTestServer::Request&) { return QByteArray(); });
        NetJob job("test", &m_network);
        auto [first, firstResponse] = Net::Download::makeByteArray(server.url("/first"));
        auto [second, secondResponse] = Net::Download::makeByteArray(server.url("/second"));
        job.addNetAction(first);
        job.addNetAction(second);
        job.setMaxConcurrent(1);
        QSignalSpy aborted(&job, &Task::aborted);
        QSignalSpy finished(&job, &Task::finished);

        job.start();
        QTRY_COMPARE_WITH_TIMEOUT(server.requests.size(), 1, s_timeout);
        QVERIFY(job.abort());
        QTest::qWait(1000);

        QCOMPARE(aborted.count(), 1);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(job.getState(), Task::State::AbortedByUser);
        QCOMPARE(server.requests.size(), 1);
    }

    void test_jobRetriesFailedRequests()
    {
        HttpTestServer server([](const HttpTestServer::Request& request) {
            return HttpTestServer::response(request.target == "/missing" ? "404 Not Found" : "500 Internal Server Error");
        });
        NetJob job("test", &m_network);
        auto [missing, missingResponse] = Net::Download::makeByteArray(server.url("/missing"));
        auto [broken, brokenResponse] = Net::Download::makeByteArray(server.url("/broken"));
        job.addNetAction(missing);
        job.addNetAction(broken);

        run(job);

        QCOMPARE(job.getState(), Task::State::Failed);
        QCOMPARE(job.getFailedFiles().size(), 2);
        // three tries for the server error, one for the missing file
        QCOMPARE(server.requests.size(), 4);
    }
};

QTEST_GUILESS_MAIN(NetRequestTest)

#include "NetRequest_test.moc"
