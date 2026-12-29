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
#include <net/RawHeaderProxy.h>
#include <net/Upload.h>

#include "BuildConfig.h"
#include "HttpTestServer.h"

/* Refuses every chunk. Only used for testing. */
class RefusingValidator : public Net::Validator {
   public:
    bool init(QNetworkRequest&) override { return true; }
    bool write(QByteArray&) override { return false; }
    bool abort() override { return true; }
    bool validate(QNetworkReply&) override { return true; }
};

/* An answer which redirects a request to an HTTPS address. Only used for testing. */
class RedirectingReply : public QNetworkReply {
   public:
    RedirectingReply(const QNetworkRequest& request, const QByteArray& target, QObject* parent) : QNetworkReply(parent)
    {
        setRequest(request);
        setUrl(request.url());
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, 302);
        setRawHeader("Location", target);
        open(QIODevice::ReadOnly);
        QMetaObject::invokeMethod(this, [this] { finish(); }, Qt::QueuedConnection);
    }
    void abort() override {}

   protected:
    qint64 readData(char*, qint64) override { return -1; }

   private:
    void finish()
    {
        setFinished(true);
        emit finished();
    }
};

/* Redirects every HTTPS request and sends the others. Only used for testing. */
class RedirectingNetwork : public QNetworkAccessManager {
   public:
    QByteArray target;

   protected:
    QNetworkReply* createRequest(Operation operation, const QNetworkRequest& request, QIODevice* data) override
    {
        if (request.url().scheme() == "https") {
            return new RedirectingReply(request, target, this);
        }
        return QNetworkAccessManager::createRequest(operation, request, data);
    }
};

class NetRequestTest : public QObject {
    Q_OBJECT

    static constexpr int s_timeout = 20000;

    QNetworkAccessManager m_network;
    RedirectingNetwork m_redirectingNetwork;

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

    /// The requests as Qt sends them, without what is expected to differ.
    static QStringList describe(const QList<HttpTestServer::Request>& requests)
    {
        QStringList out;
        for (auto request : requests) {
            for (const auto* name : { "host", "authorization", "x-api-key", "user-agent" }) {
                request.headers.remove(name);
            }
            QStringList headers;
            for (auto it = request.headers.cbegin(); it != request.headers.cend(); ++it) {
                headers << it.key() + ": " + it.value();
            }
            out << QString("%1 %2 [%3] %4").arg(request.method, request.target, headers.join(", "), request.body);
        }
        return out;
    }

    Net::NetRequest::Ptr makeRequest(bool post, const QUrl& url, const QList<Net::HeaderPair>& headers)
    {
        Net::NetRequest::Ptr request;
        if (post) {
            request = Net::Upload::makeByteArray(url, "{}").first;
        } else {
            request = Net::Download::makeByteArray(url).first;
        }
        request->setNetwork(&m_network);
        request->addHeaderProxy(std::make_unique<Net::RawHeaderProxy>(headers));
        return request;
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

    void test_credentialsStayOnTheirServer_data()
    {
        QTest::addColumn<QByteArray>("header");
        QTest::addColumn<bool>("post");
        QTest::addColumn<QByteArray>("status");

        for (const QByteArray header : { "Authorization", "x-api-key" }) {
            for (const bool post : { false, true }) {
                for (const QByteArray status : { "301", "302", "303", "307", "308" }) {
                    QTest::addRow("%s %s %s", header.constData(), post ? "POST" : "GET", status.constData()) << header << post << status;
                }
            }
        }
    }

    void test_credentialsStayOnTheirServer()
    {
        QFETCH(QByteArray, header);
        QFETCH(bool, post);
        QFETCH(QByteArray, status);

        HttpTestServer other([](const HttpTestServer::Request&) { return HttpTestServer::response("200 OK"); });
        HttpTestServer server([&other, status](const HttpTestServer::Request& request) {
            if (request.target == "/away") {
                return HttpTestServer::response(status + " Redirect", { "Location: " + other.url("/target?a=1&b=%2F").toEncoded() },
                                                "moved");
            }
            if (request.target == "/start") {
                return HttpTestServer::response(status + " Redirect", { "Location: /dir/next?a=b%2Fc" }, "moved");
            }
            if (request.target.startsWith("/dir/next")) {
                return HttpTestServer::response(status + " Redirect", { "Location: target" }, "moved");
            }
            return HttpTestServer::response("200 OK");
        });
        const QByteArray secret = "dummy";
        QList<Net::HeaderPair> headers{ { "Accept", "application/json" } };
        if (post) {
            headers.append(Net::HeaderPair{ "Content-Type", "text/plain" });
        }

        // without a credential, Qt follows the redirects
        const auto plain = makeRequest(post, server.url("/start"), headers);
        run(*plain);
        QVERIFY2(plain->wasSuccessful(), qPrintable(plain->failReason()));
        const auto expected = describe(std::exchange(server.requests, {}));
        QCOMPARE(expected.size(), 3);

        const auto within = makeRequest(post, server.url("/start"), headers + QList<Net::HeaderPair>{ { header, secret } });
        run(*within);
        QVERIFY2(within->wasSuccessful(), qPrintable(within->failReason()));
        QCOMPARE(within->url(), server.url("/start"));
        QCOMPARE(describe(server.requests), expected);
        for (const auto& request : std::as_const(server.requests)) {
            QCOMPARE(request.headers.value(header.toLower()), secret);
        }

        const auto plainAway = makeRequest(post, server.url("/away"), {});
        run(*plainAway);
        const auto expectedAway = describe(std::exchange(other.requests, {}));
        QCOMPARE(expectedAway.size(), 1);

        const auto away = makeRequest(post, server.url("/away"), { { header, secret } });
        run(*away);
        QVERIFY2(away->wasSuccessful(), qPrintable(away->failReason()));
        QCOMPARE(describe(other.requests), expectedAway);
        QCOMPARE(server.requests.last().headers.value(header.toLower()), secret);
        QVERIFY(!other.requests.first().headers.contains(header.toLower()));
        // the user agent stays hidden from the servers behind the official key
        const auto userAgent = other.requests.first().headers.value("user-agent");
        QCOMPARE(userAgent == BuildConfig.USER_AGENT.toUtf8(), header != "x-api-key");
    }

    void test_redirectWithCredentialsIsLimited()
    {
        HttpTestServer server([](const HttpTestServer::Request&) { return HttpTestServer::response("302 Found", { "Location: /loop" }); });
        const auto request = makeRequest(false, server.url("/loop"), { { "Authorization", "dummy" } });

        run(*request);

        QCOMPARE(request->getState(), Task::State::Failed);
        QCOMPARE(request->error(), QNetworkReply::TooManyRedirectsError);
        QCOMPARE_LE(server.requests.size(), 100);
    }

    void test_redirectBodyIsNotSaved()
    {
        QTemporaryDir dir;
        HttpTestServer server([](const HttpTestServer::Request& request) {
            if (request.target == "/file") {
                return HttpTestServer::response("302 Found", { "Location: /other" }, "moved");
            }
            return HttpTestServer::response("200 OK", {}, "content");
        });
        const auto request = Net::Download::makeFile(server.url("/file"), dir.filePath("file"));
        request->setNetwork(&m_network);
        request->addHeaderProxy(std::make_unique<Net::RawHeaderProxy>(QList<Net::HeaderPair>{ { "Authorization", "dummy" } }));

        run(*request);

        QVERIFY2(request->wasSuccessful(), qPrintable(request->failReason()));
        QFile file(dir.filePath("file"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("content"));
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden), QStringList{ "file" });
    }

    void test_redirectToUnsafeAddressIsRefused_data()
    {
        QTest::addColumn<bool>("local");

        QTest::newRow("http") << false;
        QTest::newRow("local file") << true;
    }

    void test_redirectToUnsafeAddressIsRefused()
    {
        QFETCH(bool, local);

        QTemporaryDir dir;
        QFile secret(dir.filePath("secret"));
        QVERIFY(secret.open(QIODevice::WriteOnly));
        secret.write("local");
        secret.close();
        HttpTestServer server([](const HttpTestServer::Request&) { return HttpTestServer::response("200 OK"); });
        m_redirectingNetwork.setProxy(QNetworkProxy::NoProxy);
        m_redirectingNetwork.target = (local ? QUrl::fromLocalFile(secret.fileName()) : server.url("/target")).toEncoded();
        auto [request, response] = Net::Download::makeByteArray(QUrl("https://example.invalid/start"));
        request->setNetwork(&m_redirectingNetwork);

        run(*request);

        QCOMPARE(request->getState(), Task::State::Failed);
        QCOMPARE(request->error(), local ? QNetworkReply::ProtocolUnknownError : QNetworkReply::InsecureRedirectError);
        QCOMPARE(server.requests.size(), 0);
        QCOMPARE(*response, QByteArray());
        QVERIFY(!request->failReason().isEmpty());
        QCOMPARE(request->errorString(), request->failReason());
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

    void test_abortJobBeforeTheStartOfItsRequest_data()
    {
        QTest::addColumn<bool>("nested");

        QTest::newRow("job") << false;
        QTest::newRow("job in a group") << true;
    }

    void test_abortJobBeforeTheStartOfItsRequest()
    {
        QFETCH(bool, nested);

        QTemporaryDir dir;
        HttpTestServer server([](const HttpTestServer::Request&) { return HttpTestServer::response("200 OK", {}, "content"); });
        auto job = makeShared<NetJob>("test", &m_network);
        job->addNetAction(Net::Download::makeFile(server.url("/file"), dir.filePath("file")));
        ConcurrentTask group;
        group.addTask(job);
        Task& task = nested ? static_cast<Task&>(group) : *job;
        QSignalSpy aborted(&task, &Task::aborted);
        QSignalSpy finished(&task, &Task::finished);
        // the job reports its progress right before it queues the start of the request
        connect(
            job.get(), &Task::progress, &task, [&task] { task.abort(); },
            Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));

        task.start();
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, s_timeout);
        QTest::qWait(1000);

        QCOMPARE(aborted.count(), 1);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(server.requests.size(), 0);
        QVERIFY(!QFile::exists(dir.filePath("file")));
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
