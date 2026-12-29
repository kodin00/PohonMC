// SPDX-License-Identifier: GPL-3.0-only
#include "modplatform/share/SharePack.h"
#include <tag_compound.h>
#include <tag_list.h>
#include <tag_primitive.h>
#include <tag_string.h>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>
#include "minecraft/ServersDat.h"

class SharePackTest : public QObject {
    Q_OBJECT
    QJsonObject manifest() const
    {
        QJsonObject file{ { "path", "mods/example.jar" },
                          { "downloads", QJsonArray{ "https://cdn.modrinth.com/data/a/versions/b/example.jar" } },
                          { "hashes", QJsonObject{ { "sha512", QString(128, 'a') } } },
                          { "env", QJsonObject{ { "client", "required" }, { "server", "required" } } },
                          { "pohonServerRequirement", "required" } };
        return { { "formatVersion", 1 },
                 { "game", "minecraft" },
                 { "name", "Example" },
                 { "dependencies", QJsonObject{ { "minecraft", "1.21" }, { "fabric-loader", "0.16" } } },
                 { "files", QJsonArray{ file } } };
    }

    static QJsonObject downloadable(const QString& path)
    {
        return { { "path", path },
                 { "downloads", QJsonArray{ "https://cdn.modrinth.com/data/a/versions/b/example.jar" } },
                 { "hashes", QJsonObject{ { "sha512", QString(128, 'a') } } },
                 { "pohonServerRequirement", "required" } };
    }
    QJsonObject withFiles(const QJsonArray& files) const
    {
        auto m = manifest();
        m["files"] = files;
        return m;
    }
    // Older launchers made these codes; this one only opens them.
    static QString encode(const QJsonObject& manifest)
    {
        if (!SharePack::validate(manifest))
            return {};
        const auto json = QJsonDocument(manifest).toJson(QJsonDocument::Compact);
        return "POHON1:" + QString::fromLatin1(qCompress(json, 9).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    }
    static QJsonObject readJson(const QString& path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return {};
        return QJsonDocument::fromJson(file.readAll()).object();
    }
    static QString fixtures() { return QFINDTESTDATA("../server/share-codes/fixtures"); }
    static QString actionName(SharePack::LauncherAction action)
    {
        switch (action) {
            case SharePack::LauncherAction::Install:
                return "install";
            case SharePack::LauncherAction::SkipServerOnly:
                return "skip_server_only";
            case SharePack::LauncherAction::UploadYourself:
                return "upload_yourself";
        }
        return {};
    }
    static QString encodeRaw(const QByteArray& json, quint32 declared)
    {
        QByteArray raw = qCompress(json);  // 4-byte big-endian length + zlib stream
        qToBigEndian<quint32>(declared, reinterpret_cast<uchar*>(raw.data()));
        return "POHON1:" + QString::fromLatin1(raw.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    }

   private slots:
    void exportSanitisesAwkwardText()
    {
        auto file = downloadable("mods/a.jar");
        file["name"] = QString("Evil\nName\t\x01 ") + QString(300, 'x');
        file["version"] = "\n\t \x7f";
        auto sanitised = SharePack::sanitizeForExport(withFiles({ file, downloadable("mods/b.jar") }));
        QString error;
        QVERIFY2(SharePack::validate(sanitised, &error), qPrintable(error));
        QVERIFY(!encode(sanitised).isEmpty());
        const auto out = sanitised["files"].toArray()[0].toObject();
        QVERIFY(out["name"].toString().startsWith("EvilName"));
        QVERIFY(out["name"].toString().size() <= 256);
        QVERIFY(!out.contains("version"));
        QCOMPARE(SharePack::sanitizeText("  \n\t "), QString());
        QCOMPARE(SharePack::sanitizeText(" a\tb\n "), QString("ab"));
    }
    void exportRemovesC1Controls()
    {
        // The service refuses U+0080 to U+009F as well. Mangled Windows-1252 punctuation ends up there.
        auto file = downloadable("mods/a.jar");
        file["name"] = "Don" + QString(QChar(0x92)) + "t Panic";
        file["version"] = QString(QChar(0x80)) + QChar(0x9f);
        auto m = withFiles({ file });
        m["name"] = "Pack" + QString(QChar(0x99));
        const auto sanitised = SharePack::sanitizeForExport(m);
        QVERIFY(SharePack::validate(sanitised));
        QCOMPARE(sanitised["name"].toString(), QString("Pack"));
        const auto out = sanitised["files"].toArray()[0].toObject();
        QCOMPARE(out["name"].toString(), QString("Dont Panic"));
        QVERIFY(!out.contains("version"));
        QCOMPARE(SharePack::sanitizeText(QString(QChar(0xa0)) + QChar(0xa1)), QString(QChar(0xa1)));
    }
    void exportReplacesUnpairedSurrogates()
    {
        // JSON can hold a cut-off emoji as an escape, and the service refuses it.
        const auto text = QJsonDocument::fromJson(R"({"name":"Bad \u0007\ud83d"})").object()["name"].toString();
        QVERIFY(!text.isValidUtf16());
        auto file = downloadable("mods/a.jar");
        file["name"] = text;
        auto m = withFiles({ file });
        m["name"] = QString(QChar(0xde00)) + "Pack";
        const auto sanitised = SharePack::sanitizeForExport(m);
        QVERIFY(SharePack::validate(sanitised));
        QCOMPARE(sanitised["name"].toString(), QString(QChar(0xfffd)) + "Pack");
        QCOMPARE(sanitised["files"].toArray()[0].toObject()["name"].toString(), "Bad " + QString(QChar(0xfffd)));
        const QString emoji = QString::fromUtf8("\xf0\x9f\x98\x80");
        QCOMPARE(SharePack::sanitizeText(emoji), emoji);
    }
    void exportHandlesUnshippableEntries()
    {
        auto badHash = downloadable("mods/hash.jar");
        badHash["hashes"] = QJsonObject{ { "sha512", "bad" } };
        QJsonObject manualWithName{ { "path", "mods/m.jar" }, { "pohonManualDownload", true }, { "name", "Ok" } };
        QJsonArray files{ downloadable("mods/ok.jar"),
                          downloadable("mods/bad!name.jar"),
                          downloadable("mods/" + QString(300, 'a') + ".jar"),
                          downloadable("mods/OK.jar"),
                          badHash,
                          manualWithName,
                          downloadable("other/x.jar") };
        QStringList skipped;
        auto sanitised = SharePack::sanitizeForExport(withFiles(files), &skipped);
        QString error;
        QVERIFY2(SharePack::validate(sanitised, &error), qPrintable(error));
        QCOMPARE(skipped.size(), 4);
        const auto out = sanitised["files"].toArray();
        QCOMPARE(out.size(), 3);
        QCOMPARE(out[0].toObject()["path"].toString(), QString("mods/ok.jar"));
        QVERIFY(!SharePack::requiresManualDownload(out[0].toObject()));
        QCOMPARE(out[1].toObject()["path"].toString(), QString("mods/hash.jar"));
        QVERIFY(SharePack::requiresManualDownload(out[1].toObject()));
        QVERIFY(!out[1].toObject().contains("hashes"));
        QCOMPARE(out[2].toObject()["name"].toString(), QString("Ok"));
    }
    void exportFixesHeaderName()
    {
        auto m = manifest();
        m["name"] = "\n\t";
        QVERIFY(SharePack::validate(SharePack::sanitizeForExport(m)));
    }
    void decodeStripsAllWhitespace()
    {
        const auto original = manifest();
        const auto code = encode(original);
        QVERIFY(!code.isEmpty());
        QString wrapped;
        for (int i = 0; i < code.size(); i += 20)
            wrapped += code.mid(i, 20) + (i % 40 ? "\r\n" : " \t");
        wrapped = "  \n" + wrapped + QString(QChar(0x00A0)) + QString(QChar(0x200B)) + QString(QChar(0xFEFF)) + "\n";
        QJsonObject decoded;
        QString error;
        QVERIFY2(SharePack::decode(wrapped, &decoded, &error), qPrintable(error));
        QCOMPARE(decoded, original);
        // Whitespace inside the prefix too.
        QVERIFY(SharePack::decode(code.left(3) + "\n" + code.mid(3), &decoded));
        // Stripping must not let other characters through.
        QVERIFY(!SharePack::decode(code + " !", &decoded));
        QVERIFY(!SharePack::decode(code.left(20) + "+/" + code.mid(20), &decoded));
    }
    void decodeRejectsLyingHeaders()
    {
        const QByteArray json = QJsonDocument(manifest()).toJson(QJsonDocument::Compact);
        QJsonObject decoded;
        QVERIFY(SharePack::decode(encodeRaw(json, json.size()), &decoded));
        QVERIFY(!SharePack::decode(encodeRaw(json, json.size() + 10), &decoded));
        QVERIFY(!SharePack::decode(encodeRaw(json, json.size() - 10), &decoded));
        QVERIFY(!SharePack::decode(encodeRaw(json, 0), &decoded));
        QVERIFY(!SharePack::decode(encodeRaw(json, 4 * 1024 * 1024 + 1), &decoded));
    }
    void decodeRejectsEmptyAndOversized()
    {
        QJsonObject decoded;
        QVERIFY(!SharePack::decode("POHON1:", &decoded));
        QVERIFY(!SharePack::decode("  POHON1: \n ", &decoded));
        QVERIFY(!SharePack::decode("", &decoded));
        QVERIFY(!SharePack::decode("POHON1:" + QString(6 * 1024 * 1024 + 1, 'A'), &decoded));
        // Whitespace padding must not defeat the cap, nor be counted towards it.
        QVERIFY(!SharePack::decode("POHON1:" + QString(6 * 1024 * 1024, 'A') + QString(10, ' '), &decoded));
        QVERIFY(!SharePack::decode("POHON1:" + QString(20 * 1024 * 1024, ' ') + "AAAA", &decoded));
        // Valid empty-object payload decodes to a manifest that validate rejects.
        QVERIFY(!SharePack::decode(encodeRaw("{}", 2), &decoded));
        QVERIFY(!SharePack::decode(encodeRaw("", 0), &decoded));
    }
    void validateLimits()
    {
        QJsonArray many;
        for (int i = 0; i < 5001; ++i)
            many.append(downloadable(QString("mods/m%1.jar").arg(i)));
        QVERIFY(!SharePack::validate(withFiles(many)));
        many.removeLast();
        QString error;
        QVERIFY2(SharePack::validate(withFiles(many), &error), qPrintable(error));

        QVERIFY(!SharePack::validate(withFiles({ downloadable("mods/a.jar"), downloadable("mods/A.JAR") })));
        QVERIFY(!SharePack::validate(withFiles({ downloadable("mods/a.jar"), downloadable("mods/a.jar") })));

        for (const QString& url : { "http://cdn.modrinth.com/a.jar", "https://example.com/a.jar", "https://cdn.modrinth.com:8443/a.jar",
                                    "https://cdn.modrinth.com/a.jar#x" }) {
            auto f = downloadable("mods/a.jar");
            f["downloads"] = QJsonArray{ url };
            QVERIFY2(!SharePack::validate(withFiles({ f })), qPrintable(url));
        }
        auto two = downloadable("mods/a.jar");
        two["downloads"] = QJsonArray{ "https://cdn.modrinth.com/a.jar", "https://cdn.modrinth.com/b.jar" };
        QVERIFY(!SharePack::validate(withFiles({ two })));
    }
    void acceptsPathsOutsideTheBasicPlane()
    {
        // The service accepts these names, so the launcher has to open and export them as well.
        const auto path = "mods/" + QString::fromUcs4(U"\U0001F333") + "tree.jar";
        const auto pack = withFiles({ downloadable(path) });
        QString error;
        QVERIFY2(SharePack::validate(pack, &error), qPrintable(error));
        QStringList skipped;
        const auto exported = SharePack::sanitizeForExport(pack, &skipped);
        QCOMPARE(skipped, QStringList());
        QCOMPARE(exported["files"].toArray()[0].toObject()["path"].toString(), path);
    }
    void requiredOnlyDeduplicates()
    {
        auto optional = downloadable("mods/o.jar");
        optional["pohonServerRequirement"] = "optional";
        auto disabled = downloadable("mods/a.jar.disabled");
        disabled["name"] = "disabled-one";
        auto enabled = downloadable("mods/a.jar");
        enabled["name"] = "enabled-one";

        for (const auto& order : { QJsonArray{ disabled, enabled, optional }, QJsonArray{ enabled, disabled, optional } }) {
            const auto src = withFiles(order);
            const auto out = SharePack::requiredOnly(src);
            QString error;
            QVERIFY2(SharePack::validate(out, &error), qPrintable(error));
            const auto files = out["files"].toArray();
            QCOMPARE(files.size(), 1);
            QCOMPARE(files[0].toObject()["path"].toString(), QString("mods/a.jar"));
            QCOMPARE(files[0].toObject()["name"].toString(), QString("enabled-one"));
        }
        // A lone disabled mod is still renamed.
        const auto lone = SharePack::requiredOnly(withFiles({ disabled }));
        QCOMPARE(lone["files"].toArray()[0].toObject()["path"].toString(), QString("mods/a.jar"));
        QVERIFY(SharePack::validate(lone));
    }
    void roundTrip()
    {
        auto original = manifest();
        QString error;
        auto code = encode(original);
        QVERIFY2(!code.isEmpty(), qPrintable(error));
        QJsonObject decoded;
        QVERIFY2(SharePack::decode(code, &decoded, &error), qPrintable(error));
        QCOMPARE(decoded, original);
        QVERIFY(!SharePack::decode("POHON2:" + code.mid(7), &decoded));
        QVERIFY(!SharePack::decode(code + "!", &decoded));
        auto compressed = qCompress(QByteArray("{}"));
        compressed.append('x');
        QVERIFY(!SharePack::decode(
            "POHON1:" + QString::fromLatin1(compressed.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)),
            &decoded));
    }
    void includesManualDownloads()
    {
        auto original = manifest();
        auto files = original.value("files").toArray();
        const auto downloadable = files.first().toObject();
        QJsonObject manual{ { "path", "mods/private.jar" }, { "pohonManualDownload", true }, { "pohonServerRequirement", "required" } };
        files.append(manual);
        original.insert("files", files);
        QString error;
        const auto code = encode(original);
        QVERIFY2(!code.isEmpty(), qPrintable(error));
        QJsonObject decoded;
        QVERIFY2(SharePack::decode(code, &decoded, &error), qPrintable(error));
        QCOMPARE(decoded, original);

        manual.insert("downloads", downloadable.value("downloads"));
        files.replace(1, manual);
        original.insert("files", files);
        QVERIFY(!SharePack::validate(original));
    }
    void rejectsUntrustedInputs()
    {
        auto m = manifest();
        m["formatVersion"] = 3;
        QVERIFY(!SharePack::validate(m));
        m = manifest();
        m["dependencies"] = QJsonObject{ { "minecraft", "../unsafe" } };
        QVERIFY(!SharePack::validate(m));
        for (const QString& path : { "mods/../evil.jar", "mods/CON.jar", "mods/a\\b.jar", "mods/a.jar/evil.jar", "mods/a!b.jar" }) {
            m = manifest();
            auto files = m["files"].toArray();
            auto file = files[0].toObject();
            file["path"] = path;
            files[0] = file;
            m["files"] = files;
            QVERIFY2(!SharePack::validate(m), qPrintable(path));
        }
        for (const QString& url :
             { "file:///tmp/a.jar", "https://cdn.modrinth.com.evil.test/a.jar", "https://user@cdn.modrinth.com/a.jar" }) {
            m = manifest();
            auto files = m["files"].toArray();
            auto file = files[0].toObject();
            file["downloads"] = QJsonArray{ url };
            files[0] = file;
            m["files"] = files;
            QVERIFY2(!SharePack::validate(m), qPrintable(url));
        }
        m = manifest();
        auto files = m["files"].toArray();
        auto file = files[0].toObject();
        file["hashes"] = QJsonObject{ { "sha512", "bad" } };
        files[0] = file;
        m["files"] = files;
        QVERIFY(!SharePack::validate(m));
        file["hashes"] = QJsonObject{ { "sha512", QString(128, 'A') } };
        files[0] = file;
        m["files"] = files;
        QVERIFY(!SharePack::validate(m));
    }
    void fixturesMatchExpectations()
    {
        const QDir dir(fixtures());
        QVERIFY2(dir.exists(), "server/share-codes/fixtures not found");
        const auto expectations = readJson(dir.filePath("expectations.json"));
        QVERIFY(!expectations.isEmpty());
        const auto names = dir.entryList({ "*.json" }, QDir::Files);
        // Every manifest fixture has an expectation and the other way round.
        QCOMPARE(names.size() - 1, expectations.size());
        for (auto it = expectations.begin(); it != expectations.end(); ++it) {
            const auto manifest = readJson(dir.filePath(it.key() + ".json"));
            QVERIFY2(!manifest.isEmpty(), qPrintable(it.key()));
            QString error;
            const bool valid = SharePack::validate(manifest, &error);
            QVERIFY2(valid == it.value().toObject().value("valid").toBool(), qPrintable(it.key() + ": " + error));
        }
    }
    void launcherInstallsPerSpec()
    {
        const QDir dir(fixtures());
        const auto manifest = readJson(dir.filePath("v2-full.json"));
        const auto expected = readJson(dir.filePath("expectations.json")).value("v2-full").toObject().value("launcher").toObject();
        QVERIFY(!expected.isEmpty());
        const auto files = manifest.value("files").toArray();
        QCOMPARE(files.size(), expected.size());
        for (const auto& value : files) {
            const auto file = value.toObject();
            const auto name = QFileInfo(file.value("path").toString()).fileName();
            QCOMPARE(actionName(SharePack::launcherAction(file)), expected.value(name).toString());
        }
        QVERIFY(SharePack::isCurseForgeDownload(files[5].toObject()));
        QVERIFY(!SharePack::isCurseForgeDownload(files[0].toObject()));
        QVERIFY(!SharePack::isCurseForgeDownload(files[6].toObject()));

        // The index handed to the instance creation task holds only the installed files, as format version 1 without
        // `env`, so client-optional files are not turned into optional ones.
        const auto index = SharePack::installIndex(manifest);
        QCOMPARE(index.value("formatVersion").toInt(), 1);
        QVERIFY(!index.contains("pohonServer"));
        QStringList installed;
        for (const auto& value : index.value("files").toArray()) {
            QVERIFY(!value.toObject().contains("env"));
            installed << QFileInfo(value.toObject().value("path").toString()).fileName();
        }
        QStringList wanted;
        for (auto it = expected.begin(); it != expected.end(); ++it)
            if (it.value() == "install")
                wanted << it.key();
        installed.sort();
        wanted.sort();
        QCOMPARE(installed, wanted);
        QString error;
        QVERIFY2(SharePack::validate(index, &error), qPrintable(error));
    }
    void shortCodeNormalisation()
    {
        QCOMPARE(SharePack::normalizeShortCode("PM-ABCD-EFGH-JKMN"), QString("PM-ABCD-EFGH-JKMN"));
        QCOMPARE(SharePack::normalizeShortCode("  pm-abcd-efgh-jkmn\n"), QString("PM-ABCD-EFGH-JKMN"));
        QCOMPARE(SharePack::normalizeShortCode("PMABCDEFGHJKMN"), QString("PM-ABCD-EFGH-JKMN"));
        QCOMPARE(SharePack::normalizeShortCode("PM - ABCD\r\nEFGH -- JKMN"), QString("PM-ABCD-EFGH-JKMN"));
        QCOMPARE(SharePack::normalizeShortCode(QString("PM–ABCD—EFGH​JKMN")), QString("PM-ABCD-EFGH-JKMN"));
        // Crockford reading of look-alikes.
        QCOMPARE(SharePack::normalizeShortCode("PM-O0IL-1234-5678"), QString("PM-0011-1234-5678"));
        QCOMPARE(SharePack::normalizeShortCode("PM-0000-0000-000"), QString());
        QCOMPARE(SharePack::normalizeShortCode("PM-0000-0000-00000"), QString());
        QCOMPARE(SharePack::normalizeShortCode("PM-UUUU-0000-0000"), QString());
        QCOMPARE(SharePack::normalizeShortCode("XM-0000-0000-0000"), QString());
        QCOMPARE(SharePack::normalizeShortCode("PM-0000-0000-000!"), QString());
        QCOMPARE(SharePack::normalizeShortCode(""), QString());
        QCOMPARE(SharePack::normalizeShortCode("POHON1:abc"), QString());

        QVERIFY(SharePack::isLegacyCode(" POH\nON1:abc"));
        QVERIFY(!SharePack::isLegacyCode("PM-0000-0000-0000"));
        QVERIFY(!SharePack::isLegacyCode(""));

        QCOMPARE(SharePack::shareCodesUrl("https://example.id/", "PM-0000-0000-0000").toString(),
                 QString("https://example.id/api/v1/share-codes/PM-0000-0000-0000"));
        QCOMPARE(SharePack::shareCodesUrl("https://example.id").toString(), QString("https://example.id/api/v1/share-codes"));
    }
    void legacyCodesStillOpen()
    {
        auto original = manifest();
        const auto code = encode(original);
        QVERIFY(code.startsWith("POHON1:"));
        QVERIFY(SharePack::isLegacyCode(code));
        QJsonObject decoded;
        QString error;
        QVERIFY2(SharePack::decode(code, &decoded, &error), qPrintable(error));
        QCOMPARE(decoded, original);
        // A v1 legacy code keeps the v1 `env` rules.
        const auto v1 = readJson(QDir(fixtures()).filePath("v1-basic.json"));
        QVERIFY(SharePack::decode(encode(v1), &decoded));
        QCOMPARE(decoded, v1);
    }
    void serviceResponses()
    {
        QString code;
        QDateTime expiresAt;
        QVERIFY(SharePack::parseCreated(R"({"code":"PM-ABCD-EFGH-JKMN","expiresAt":"2026-12-16T10:00:00.000Z"})", &code, &expiresAt));
        QCOMPARE(code, QString("PM-ABCD-EFGH-JKMN"));
        QCOMPARE(expiresAt, QDateTime(QDate(2026, 12, 16), QTime(10, 0), QTimeZone::UTC));
        QVERIFY(!SharePack::parseCreated(R"({"code":"pm-abcd-efgh-jkmn","expiresAt":"2026-12-16T10:00:00.000Z"})", &code, &expiresAt));
        QVERIFY(!SharePack::parseCreated(R"({"code":"PM-ABCD-EFGH-JKMN"})", &code, &expiresAt));
        QVERIFY(!SharePack::parseCreated("not json", &code, &expiresAt));

        QJsonObject fetched;
        const auto body = QJsonDocument(readJson(QDir(fixtures()).filePath("v2-full.json"))).toJson();
        QVERIFY(SharePack::parseManifest(body, &fetched));
        QVERIFY(fetched.contains("pohonServer"));
        QVERIFY(!SharePack::parseManifest(QJsonDocument(readJson(QDir(fixtures()).filePath("invalid-host.json"))).toJson(), &fetched));
        QVERIFY(!SharePack::parseManifest("[]", &fetched));
        QVERIFY(!SharePack::parseManifest(QByteArray(4 * 1024 * 1024 + 1, ' '), &fetched));

        QVERIFY(SharePack::fetchErrorMessage(404, {}).contains("expired"));
        QCOMPARE(SharePack::createErrorMessage(413, {}), SharePack::createErrorMessage(413, "x"));
        QSet<QString> messages;
        for (int status : { 413, 422, 429, 503, 500, 0 })
            messages.insert(SharePack::createErrorMessage(status, "offline"));
        QCOMPARE(messages.size(), 6);
        QVERIFY(SharePack::createErrorMessage(0, "offline").contains("offline"));

        QString error;
        QVERIFY(SharePack::createBody(withFiles({ downloadable("mods/../a.jar") }), &error).isEmpty());
        QVERIFY(!error.isEmpty());
        QVERIFY(!SharePack::createBody(manifest()).isEmpty());
    }
    void exportWritesVersion2Env()
    {
        using ModPlatform::Side;
        QCOMPARE(SharePack::knownEnv(false, Side::ClientSide, "unsupported"), QJsonObject());
        QCOMPARE(SharePack::knownEnv(true, Side::UniversalSide, "optional"),
                 (QJsonObject{ { "client", "required" }, { "server", "optional" } }));
        QCOMPARE(SharePack::knownEnv(true, Side::UniversalSide, ""), (QJsonObject{ { "client", "required" } }));
        QCOMPARE(SharePack::knownEnv(true, Side::ClientSide, ""), (QJsonObject{ { "client", "required" }, { "server", "unsupported" } }));
        QCOMPARE(SharePack::knownEnv(true, Side::ServerSide, "required"),
                 (QJsonObject{ { "client", "unsupported" }, { "server", "required" } }));
        // Never unsupported on both sides.
        QCOMPARE(SharePack::knownEnv(true, Side::ServerSide, "unsupported"), (QJsonObject{ { "client", "unsupported" } }));
        QCOMPARE(SharePack::knownEnv(true, Side::NoSide, ""), QJsonObject());

        auto both = downloadable("mods/both.jar");
        both["env"] = QJsonObject{ { "client", "unsupported" }, { "server", "unsupported" } };
        auto odd = downloadable("mods/odd.jar");
        odd["env"] = QJsonObject{ { "client", "sometimes" }, { "server", "optional" } };
        auto upper = downloadable("mods/upper.jar");
        upper["hashes"] = QJsonObject{ { "sha512", QString(128, 'A') } };
        auto m = withFiles({ both, odd, upper });
        m["formatVersion"] = 2;
        const auto sanitised = SharePack::sanitizeForExport(m);
        QString error;
        QVERIFY2(SharePack::validate(sanitised, &error), qPrintable(error));
        const auto files = sanitised.value("files").toArray();
        QCOMPARE(files[0].toObject().value("env").toObject(), (QJsonObject{ { "client", "unsupported" } }));
        QCOMPARE(files[1].toObject().value("env").toObject(), (QJsonObject{ { "server", "optional" } }));
        QCOMPARE(files[2].toObject().value("hashes").toObject().value("sha512").toString(), QString(128, 'a'));
    }
    void validatesVersion2Fields()
    {
        auto m = manifest();
        m["formatVersion"] = 2;
        QVERIFY(SharePack::validate(m));
        for (const QString& address : { "play.example.id", "play.example.id:25565", "a-b.example.id:1" }) {
            m["pohonServer"] = QJsonObject{ { "name", "Server" }, { "address", address } };
            QVERIFY2(SharePack::validate(m), qPrintable(address));
        }
        for (const QString& address : { "10.0.0.1", "10.0.0.1:25565", "localhost", "Play.example.id", "play.example.id:0",
                                        "play.example.id:65536", "play.example.id\n", "-a.example.id", "play.example.id:" }) {
            m["pohonServer"] = QJsonObject{ { "name", "Server" }, { "address", address } };
            QVERIFY2(!SharePack::validate(m), qPrintable(address));
        }
        m["pohonServer"] = QJsonObject{ { "name", QString(65, 'x') }, { "address", "play.example.id" } };
        QVERIFY(!SharePack::validate(m));
        // SPEC section 3 counts characters, not UTF-16 units.
        const auto tree = QString::fromUcs4(U"\U0001F333");
        QCOMPARE(tree.size(), 2);
        QString error;
        m["pohonServer"] = QJsonObject{ { "name", tree.repeated(64) }, { "address", "play.example.id" } };
        QVERIFY2(SharePack::validate(m, &error), qPrintable(error));
        m["pohonServer"] = QJsonObject{ { "name", tree.repeated(65) }, { "address", "play.example.id" } };
        QVERIFY(!SharePack::validate(m, &error));
        QVERIFY2(!error.contains("address"), qPrintable(error));
        m.remove("pohonServer");

        auto file = downloadable("mods/a.jar");
        file["fileSize"] = -1;
        QVERIFY(!SharePack::validate(withFiles({ file })));
        file["fileSize"] = 1.5;
        QVERIFY(!SharePack::validate(withFiles({ file })));
        file["fileSize"] = 1024;
        QVERIFY(SharePack::validate(withFiles({ file })));
        file["env"] = QJsonObject{ { "client", "optional" } };
        QVERIFY(!SharePack::validate(withFiles({ file })));  // v1
        m = withFiles({ file });
        m["formatVersion"] = 2;
        QVERIFY(SharePack::validate(m));
        file["env"] = "required";
        m = withFiles({ file });
        m["formatVersion"] = 2;
        QVERIFY(!SharePack::validate(m));
    }
    void addsSharedServerToServerList()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = QDir(dir.path()).filePath("minecraft/servers.dat");
        QVERIFY(ServersDat::addServer(path, "Example Server", "play.example.id"));
        QVERIFY(ServersDat::addServer(path, "Again", "play.example.id"));
        QVERIFY(ServersDat::addServer(path, "Other", "other.example.id:25566"));
        const auto list = ServersDat::read(path);
        QVERIFY(list);
        const auto& servers = list->at("servers").as<nbt::tag_list>();
        QCOMPARE(servers.size(), size_t(2));
        QCOMPARE(QString::fromStdString(servers[0].as<nbt::tag_compound>().at("name").as<nbt::tag_string>().get()),
                 QString("Example Server"));
        QCOMPARE(QString::fromStdString(servers[1].as<nbt::tag_compound>().at("ip").as<nbt::tag_string>().get()),
                 QString("other.example.id:25566"));
    }
    void damagedServerListIsNotEditable()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = QDir(dir.path()).filePath("servers.dat");
        const auto missing = ServersDat::readForEditing(path);
        QVERIFY(missing);
        QVERIFY(!missing->has_key("servers"));

        QFile empty(path);
        QVERIFY(empty.open(QIODevice::WriteOnly));
        empty.close();
        QVERIFY(ServersDat::readForEditing(path));
        QVERIFY(empty.remove());

        QVERIFY(ServersDat::addServer(path, "Example Server", "play.example.id"));
        const auto valid = ServersDat::readForEditing(path);
        QVERIFY(valid);
        QVERIFY(valid->has_key("servers"));

        QVERIFY(QFile::resize(path, QFileInfo(path).size() / 2));
        QVERIFY(!ServersDat::readForEditing(path));
    }
    void incompleteServerListIsReadable()
    {
        nbt::tag_compound root;
        auto servers = ServersDat::entries(root);
        QVERIFY(servers);
        QVERIFY(servers->isEmpty());

        nbt::tag_compound onlyAddress;
        onlyAddress.insert("ip", "play.example.id");
        nbt::tag_compound onlyName;
        onlyName.insert("name", "Example Server");
        onlyName.insert("ip", nbt::tag_int(1));
        nbt::tag_compound full;
        full.insert("name", "Full");
        full.insert("ip", "full.example.id");
        full.insert("icon", "aWNvbg==");
        full.insert("acceptTextures", nbt::tag_byte(0));
        nbt::tag_list list;
        list.push_back(std::move(onlyAddress));
        list.push_back(std::move(onlyName));
        list.push_back(std::move(full));
        root.insert("servers", nbt::value(std::move(list)));
        servers = ServersDat::entries(root);
        QVERIFY(servers);
        QCOMPARE(servers->size(), 3);
        QCOMPARE(servers->at(0).name, QString());
        QCOMPARE(servers->at(0).address, QString("play.example.id"));
        QVERIFY(!servers->at(0).acceptTextures);
        QCOMPARE(servers->at(1).name, QString("Example Server"));
        QCOMPARE(servers->at(1).address, QString());
        QCOMPARE(servers->at(2).name, QString("Full"));
        QCOMPARE(servers->at(2).address, QString("full.example.id"));
        QCOMPARE(servers->at(2).icon, QByteArray("icon"));
        QCOMPARE(servers->at(2).acceptTextures, std::optional<bool>(false));

        // A `servers` value of another kind must not be taken for an empty list, or an edit would replace it.
        nbt::tag_compound notAList;
        notAList.insert("servers", "text");
        QVERIFY(!ServersDat::entries(notAList));
        nbt::tag_list texts;
        texts.push_back("text");
        nbt::tag_compound notServers;
        notServers.insert("servers", nbt::value(std::move(texts)));
        QVERIFY(!ServersDat::entries(notServers));
    }
};
QTEST_GUILESS_MAIN(SharePackTest)
#include "SharePack_test.moc"
