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

#include "SharePack.h"

#include <zlib.h>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <QtEndian>
#include <cmath>

#include "FileSystem.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/ServersDat.h"
#include "minecraft/mod/ModFolderModel.h"
#include "modplatform/modrinth/ModrinthInstanceCreationTask.h"
#include "modplatform/modrinth/ModrinthPackExportTask.h"
#include "net/Download.h"
#include "net/Upload.h"

namespace {
constexpr int MaxJson = 4 * 1024 * 1024;
constexpr int MaxCode = 6 * 1024 * 1024;
const QString Prefix = QStringLiteral("POHON1:");
const QString ShortCodeAlphabet = QStringLiteral("0123456789ABCDEFGHJKMNPQRSTVWXYZ");
const QSet<QString> CurseForgeHosts{ "edge.forgecdn.net", "mediafilez.forgecdn.net", "media.forgecdn.net" };
const QStringList EnvValues{ "required", "optional", "unsupported" };

bool fail(QString* error, const QString& message)
{
    if (error)
        *error = message;
    return false;
}
bool safeText(const QJsonValue& v, int max = 256)
{
    return v.isString() && !v.toString().trimmed().isEmpty() && v.toString().toUcs4().size() <= max &&
           !v.toString().contains(QRegularExpression(QStringLiteral("[\\x00-\\x1f\\x7f]")));
}

// Everything validate() requires of a single mod path, except uniqueness.
bool validModPath(const QJsonValue& value)
{
    static const QRegularExpression filenamePattern(
        QStringLiteral("^[^<>:\"/\\\\|?*\\x00-\\x1f]+\\.(jar|zip|litemod|nilmod)(\\.disabled)?$"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression reserved(QStringLiteral("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(\\.|$)"),
                                             QRegularExpression::CaseInsensitiveOption);
    const auto path = value.toString();
    const auto filename = path.mid(5);
    return safeText(value, 255) && path.startsWith("mods/") && filenamePattern.match(filename).hasMatch() && !filename.startsWith('.') &&
           !filename.contains("..") && !reserved.match(filename).hasMatch() && FS::RemoveInvalidPathChars(path) == path;
}

QString downloadHost(const QJsonObject& file)
{
    const auto downloads = file.value("downloads").toArray();
    if (downloads.size() != 1 || !downloads.first().isString())
        return {};
    return QUrl(downloads.first().toString(), QUrl::StrictMode).host().toLower();
}

bool hasSupportedDownloadUrl(const QJsonObject& file)
{
    static const QSet<QString> hosts{ "cdn.modrinth.com", "edge.forgecdn.net", "mediafilez.forgecdn.net", "media.forgecdn.net" };
    const auto downloads = file.value("downloads").toArray();
    if (downloads.size() != 1 || !downloads.first().isString())
        return false;

    const QUrl url(downloads.first().toString(), QUrl::StrictMode);
    return url.isValid() && url.scheme() == "https" && hosts.contains(url.host().toLower()) && url.userInfo().isEmpty() &&
           url.port() == -1 && !url.hasFragment() && !url.path().isEmpty();
}

// SPEC section 3, `env`. Format version 1 only knows client-required files; version 2 allows any combination of
// required, optional and unsupported except unsupported on both sides. A missing key means unknown.
bool validEnv(const QJsonValue& value, int formatVersion)
{
    if (!value.isObject())
        return false;
    const auto env = value.toObject();
    if (formatVersion == 1)
        return env.isEmpty() ||
               (env.value("client") == "required" && (env.value("server") == "required" || env.value("server") == "unsupported"));
    for (const auto* side : { "client", "server" })
        if (env.contains(side) && !EnvValues.contains(env.value(side).toString()))
            return false;
    return !(env.value("client") == "unsupported" && env.value("server") == "unsupported");
}

// A public host name with an optional port; never an IP address.
bool validAddress(const QJsonValue& value)
{
    static const QRegularExpression pattern(QRegularExpression::anchoredPattern(
        QStringLiteral("[a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?(\\.[a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?)+(:[0-9]{1,5})?")));
    static const QRegularExpression numeric(QRegularExpression::anchoredPattern(QStringLiteral("[0-9]+")));
    if (!value.isString())
        return false;
    const auto address = value.toString();
    if (address.size() > 253 || !pattern.match(address).hasMatch())
        return false;
    const auto colon = address.indexOf(':');
    if (colon >= 0) {
        const auto port = address.mid(colon + 1).toInt();
        if (port < 1 || port > 65535)
            return false;
    }
    // A host name never ends in an all-numeric label, so this refuses IPv4 addresses.
    const auto host = colon >= 0 ? address.left(colon) : address;
    return !numeric.match(host.mid(host.lastIndexOf('.') + 1)).hasMatch();
}

bool validFileSize(const QJsonValue& value)
{
    if (!value.isDouble())
        return false;
    const auto size = value.toDouble();
    return size >= 0 && size <= 9007199254740991.0 && std::floor(size) == size;
}
}  // namespace

bool SharePack::requiresManualDownload(const QJsonObject& file)
{
    return file.value("pohonManualDownload") == true;
}

bool SharePack::isCurseForgeDownload(const QJsonObject& file)
{
    return !requiresManualDownload(file) && CurseForgeHosts.contains(downloadHost(file));
}

SharePack::LauncherAction SharePack::launcherAction(const QJsonObject& file)
{
    if (requiresManualDownload(file))
        return LauncherAction::UploadYourself;
    if (file.value("env").toObject().value("client") == "unsupported")
        return LauncherAction::SkipServerOnly;
    return LauncherAction::Install;
}

bool SharePack::validate(const QJsonObject& obj, QString* error)
{
    const auto formatVersion = obj.value("formatVersion");
    if ((formatVersion != 1 && formatVersion != 2) || obj.value("game") != "minecraft" || !safeText(obj.value("name")))
        return fail(error, QObject::tr("Invalid share pack header."));
    const int version = formatVersion.toInt();
    if (!obj.value("dependencies").isObject())
        return fail(error, QObject::tr("Missing game dependencies."));
    auto deps = obj.value("dependencies").toObject();
    const QSet<QString> allowedDeps{ "minecraft", "fabric-loader", "quilt-loader", "forge", "neoforge" };
    const QRegularExpression versionPattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._+-]{0,127}$"));
    if (!safeText(deps.value("minecraft")) || deps.size() > 2)
        return fail(error, QObject::tr("Invalid Minecraft or loader version."));
    for (auto it = deps.begin(); it != deps.end(); ++it)
        if (!allowedDeps.contains(it.key()) || !safeText(it.value()) || !versionPattern.match(it.value().toString()).hasMatch() ||
            it.value().toString().contains(".."))
            return fail(error, QObject::tr("Invalid game dependency."));
    if (obj.contains("pohonServer")) {
        const auto server = obj.value("pohonServer").toObject();
        if (!safeText(server.value("name"), 64))
            return fail(error, QObject::tr("Invalid server name in share code."));
        if (!validAddress(server.value("address")))
            return fail(error, QObject::tr("Invalid server address in share code."));
    }
    if (!obj.value("files").isArray())
        return fail(error, QObject::tr("Missing mod list."));
    auto files = obj.value("files").toArray();
    if (files.size() > 5000)
        return fail(error, QObject::tr("Too many mods in share code."));
    QSet<QString> paths;
    // SPEC section 3: hashes are lower case hex.
    const QRegularExpression sha512(QStringLiteral("^[a-f0-9]{128}$"));
    for (const auto& v : files) {
        if (!v.isObject())
            return fail(error, QObject::tr("Invalid mod entry."));
        const auto f = v.toObject();
        const auto path = f.value("path").toString();
        const auto filename = path.mid(5);
        const bool manual = requiresManualDownload(f);
        if (f.contains("pohonManualDownload") && !manual)
            return fail(error, QObject::tr("Invalid manual download marker for %1.").arg(path));
        if (!validModPath(f.value("path")) || paths.contains(path.toCaseFolded()))
            return fail(error, QObject::tr("Invalid or duplicate mod path: %1").arg(path));
        paths.insert(path.toCaseFolded());

        if (manual) {
            if (f.contains("downloads") || f.contains("hashes"))
                return fail(error, QObject::tr("Unexpected download information for manual mod %1.").arg(path));
        } else {
            if (!ModrinthPackExportTask::isSupportedArchive(filename, Qt::CaseInsensitive))
                return fail(error, QObject::tr("Unsupported mod archive for automatic download: %1").arg(path));
            if (!sha512.match(f.value("hashes").toObject().value("sha512").toString()).hasMatch())
                return fail(error, QObject::tr("Missing or invalid SHA-512 for %1.").arg(path));
            if (!hasSupportedDownloadUrl(f))
                return fail(error, QObject::tr("Untrusted download URL for %1.").arg(path));
        }
        if (f.contains("env") && !validEnv(f.value("env"), version))
            return fail(error, QObject::tr("Invalid mod environment for %1.").arg(path));
        auto server = f.value("pohonServerRequirement");
        if (!server.isUndefined() && server != "required" && server != "optional" && server != "unknown")
            return fail(error, QObject::tr("Invalid server requirement for %1.").arg(path));
        for (auto key : { "name", "version" })
            if (f.contains(key) && !safeText(f.value(key)))
                return fail(error, QObject::tr("Invalid mod information for %1.").arg(path));
        if (f.contains("fileSize") && !validFileSize(f.value("fileSize")))
            return fail(error, QObject::tr("Invalid file size for %1.").arg(path));
    }
    return true;
}

QJsonObject SharePack::installIndex(const QJsonObject& manifest)
{
    QJsonArray files;
    for (const auto& value : manifest.value("files").toArray()) {
        auto file = value.toObject();
        if (launcherAction(file) != LauncherAction::Install)
            continue;
        file.remove("env");
        files.append(file);
    }
    return { { "formatVersion", 1 },
             { "game", manifest.value("game") },
             { "name", manifest.value("name") },
             { "dependencies", manifest.value("dependencies") },
             { "files", files } };
}

QJsonObject SharePack::knownEnv(bool fromModrinth, ModPlatform::Side side, const QString& serverDeclaration)
{
    QJsonObject env;
    if (!fromModrinth)
        return env;
    if (side == ModPlatform::Side::ServerSide)
        env["client"] = "unsupported";
    else if (side == ModPlatform::Side::ClientSide || side == ModPlatform::Side::UniversalSide)
        env["client"] = "required";
    if (EnvValues.contains(serverDeclaration))
        env["server"] = serverDeclaration;
    else if (side == ModPlatform::Side::ClientSide)
        env["server"] = "unsupported";
    if (env.value("client") == "unsupported" && env.value("server") == "unsupported")
        env.remove("server");
    return env;
}

QString SharePack::sanitizeText(const QString& text, int max)
{
    static const QRegularExpression controls(QStringLiteral("[\\x00-\\x1f\\x7f-\\x9f]"));
    // Turns unpaired surrogates, which the service refuses, into U+FFFD.
    QString out = QString::fromStdU32String(text.toStdU32String());
    out.remove(controls);
    out = out.trimmed();
    if (out.size() > max) {
        out.truncate(max);
        if (out.back().isHighSurrogate())
            out.chop(1);
        out = out.trimmed();
    }
    return out;
}

QJsonObject SharePack::sanitizeForExport(const QJsonObject& manifest, QStringList* skippedPaths)
{
    static const QRegularExpression sha512(QStringLiteral("^[a-fA-F0-9]{128}$"));
    auto result = manifest;
    const int formatVersion = manifest.value("formatVersion").toInt();
    auto name = sanitizeText(manifest.value("name").toString());
    result["name"] = name.isEmpty() ? QStringLiteral("Modpack") : name;

    QJsonArray files;
    QSet<QString> seen;
    for (const auto& value : manifest.value("files").toArray()) {
        auto file = value.toObject();
        const auto path = file.value("path").toString();
        // A path is the only identity a mod has in the manifest, so an unusable one cannot be shared, not even manually.
        if (!validModPath(file.value("path")) || seen.contains(path.toCaseFolded())) {
            if (skippedPaths)
                skippedPaths->append(sanitizeText(path));
            continue;
        }
        seen.insert(path.toCaseFolded());

        bool manual = requiresManualDownload(file);
        if (!manual &&
            !(ModrinthPackExportTask::isSupportedArchive(path.mid(5), Qt::CaseInsensitive) &&
              sha512.match(file.value("hashes").toObject().value("sha512").toString()).hasMatch() && hasSupportedDownloadUrl(file)))
            manual = true;
        if (manual) {
            file.remove("downloads");
            file.remove("hashes");
            file["pohonManualDownload"] = true;
        } else {
            file.remove("pohonManualDownload");
            // The share code service only takes lower-case hashes.
            auto hashes = file.value("hashes").toObject();
            hashes["sha512"] = hashes.value("sha512").toString().toLower();
            file["hashes"] = hashes;
        }
        if (file.contains("env")) {
            auto env = file.value("env").toObject();
            if (formatVersion != 1) {
                for (const auto* side : { "client", "server" })
                    if (env.contains(side) && !EnvValues.contains(env.value(side).toString()))
                        env.remove(side);
                if (env.value("client") == "unsupported" && env.value("server") == "unsupported")
                    env.remove("server");
            }
            if (env.isEmpty() || !validEnv(env, formatVersion))
                file.remove("env");
            else
                file["env"] = env;
        }
        const auto server = file.value("pohonServerRequirement");
        if (!server.isUndefined() && server != "required" && server != "optional" && server != "unknown")
            file.remove("pohonServerRequirement");
        for (auto key : { "name", "version" }) {
            if (!file.contains(key))
                continue;
            const auto text = sanitizeText(file.value(key).toString());
            if (text.isEmpty())
                file.remove(key);
            else
                file[key] = text;
        }
        if (file.contains("fileSize") && !validFileSize(file.value("fileSize")))
            file.remove("fileSize");
        files.append(file);
    }
    result["files"] = files;
    return result;
}

QJsonObject SharePack::requiredOnly(const QJsonObject& manifest)
{
    QJsonArray files;
    QHash<QString, int> indexByPath;  // case-folded normalised path -> index in `files`
    QList<bool> wasEnabled;
    for (const auto& value : manifest.value("files").toArray()) {
        auto file = value.toObject();
        if (file.value("pohonServerRequirement").toString() != "required")
            continue;
        auto path = file.value("path").toString();
        const bool disabled = path.endsWith(".disabled", Qt::CaseInsensitive);
        if (disabled) {
            path.chop(9);
            file.insert("path", path);
        }
        const auto key = path.toCaseFolded();
        const auto existing = indexByPath.constFind(key);
        if (existing == indexByPath.cend()) {
            indexByPath.insert(key, files.size());
            wasEnabled.append(!disabled);
            files.append(file);
        } else if (!disabled && !wasEnabled[*existing]) {
            files.replace(*existing, file);
            wasEnabled[*existing] = true;
        }
    }
    auto result = manifest;
    result.insert("files", files);
    return result;
}

bool SharePack::isLegacyCode(const QString& code)
{
    // Whitespace may sit inside the prefix too (see decode()).
    QString start;
    for (const QChar c : code) {
        if (c.isSpace() || c.category() == QChar::Other_Format)
            continue;
        start.append(c);
        if (start.size() == Prefix.size())
            break;
    }
    return start == Prefix;
}

bool SharePack::decode(const QString& code, QJsonObject* manifest, QString* error)
{
    // Chat apps and mail clients wrap or pad codes. No whitespace or invisible format character
    // (zero-width space, BOM, ...) belongs to the alphabet, so dropping them is unambiguous.
    // The raw cap only bounds the work done here; the real cap applies after stripping.
    QString trimmed;
    if (code.size() <= MaxCode * 2) {
        trimmed.reserve(code.size());
        for (const QChar c : code)
            if (!c.isSpace() && c.category() != QChar::Other_Format)
                trimmed.append(c);
    }
    if (!manifest || !trimmed.startsWith(Prefix) || trimmed.size() > MaxCode)
        return fail(error, QObject::tr("Invalid or unsupported share code."));
    auto encoded = trimmed.mid(Prefix.size()).toLatin1();
    static const QRegularExpression chars(QStringLiteral("^[A-Za-z0-9_-]+$"));
    if (!chars.match(QString::fromLatin1(encoded)).hasMatch())
        return fail(error, QObject::tr("Invalid share code encoding."));
    auto compressed = QByteArray::fromBase64(encoded, QByteArray::Base64UrlEncoding);
    if (compressed.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals) != encoded)
        return fail(error, QObject::tr("Invalid share code encoding."));
    if (compressed.size() < 4 || qFromBigEndian<quint32>(reinterpret_cast<const uchar*>(compressed.constData())) > MaxJson)
        return fail(error, QObject::tr("Invalid or oversized share code."));
    auto expected = qFromBigEndian<quint32>(reinterpret_cast<const uchar*>(compressed.constData()));
    QByteArray json(static_cast<int>(expected), Qt::Uninitialized);
    z_stream stream{};
    stream.next_in = reinterpret_cast<Bytef*>(compressed.data() + 4);
    stream.avail_in = compressed.size() - 4;
    stream.next_out = reinterpret_cast<Bytef*>(json.data());
    stream.avail_out = expected;
    if (inflateInit(&stream) != Z_OK)
        return fail(error, QObject::tr("Could not decompress share code."));
    int result = inflate(&stream, Z_FINISH);
    bool validStream = result == Z_STREAM_END && stream.total_out == expected && stream.avail_in == 0;
    inflateEnd(&stream);
    if (!validStream)
        return fail(error, QObject::tr("Invalid compressed share code."));
    QJsonParseError parseError;
    auto doc = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject() || !validate(doc.object(), error))
        return fail(error, error && !error->isEmpty() ? *error : QObject::tr("Invalid share code contents."));
    *manifest = doc.object();
    return true;
}

QString SharePack::normalizeShortCode(const QString& text)
{
    if (text.size() > 256)
        return {};
    QString compact;
    for (const QChar c : text) {
        if (c.isSpace() || c.category() == QChar::Other_Format || c.category() == QChar::Punctuation_Dash)
            continue;
        compact.append(c.toUpper());
    }
    if (!compact.startsWith("PM"))
        return {};
    auto body = compact.mid(2);
    if (body.size() != 12)
        return {};
    for (auto& c : body) {
        if (c == 'O')
            c = '0';
        else if (c == 'I' || c == 'L')
            c = '1';
        if (!ShortCodeAlphabet.contains(c))
            return {};
    }
    return QStringLiteral("PM-%1-%2-%3").arg(body.left(4), body.mid(4, 4), body.mid(8));
}

QUrl SharePack::shareCodesUrl(const QString& baseUrl, const QString& code)
{
    auto base = baseUrl.trimmed();
    while (base.endsWith('/'))
        base.chop(1);
    return QUrl(base + QStringLiteral("/api/v1/share-codes") + (code.isEmpty() ? QString() : '/' + code));
}

QString SharePack::createErrorMessage(int status, const QString& networkError)
{
    switch (status) {
        case 413:
            return QObject::tr("This modpack is too large to share (the limit is 4 MiB). Remove some mods and try again.");
        case 422:
            return QObject::tr("The share code service rejected this modpack as invalid. Update PohonMC and try again.");
        case 429:
            return QObject::tr(
                "Too many share codes were made from your connection. Wait a minute and try again. If that does not help, "
                "try again tomorrow.");
        case 503:
            return QObject::tr("The share code service is busy. Try again in a moment.");
        default:
            break;
    }
    if (status <= 0)
        return QObject::tr("Could not reach the share code service: %1").arg(networkError);
    return QObject::tr("The share code service could not make a code (HTTP %1). Try again later.").arg(status);
}

QString SharePack::fetchErrorMessage(int status, const QString& networkError)
{
    switch (status) {
        case 404:
            return QObject::tr("Unknown or expired share code. Codes from the launcher expire after 7 days; ask for a new one.");
        case 429:
            return QObject::tr("Too many share codes were opened from your connection. Wait a minute and try again.");
        case 503:
            return QObject::tr("The share code service is busy. Try again in a moment.");
        default:
            break;
    }
    if (status <= 0)
        return QObject::tr("Could not reach the share code service: %1").arg(networkError);
    return QObject::tr("The share code service could not open this code (HTTP %1). Try again later.").arg(status);
}

bool SharePack::parseCreated(const QByteArray& body, QString* code, QDateTime* expiresAt, QString* error)
{
    const auto doc = QJsonDocument::fromJson(body);
    const auto object = doc.object();
    const auto created = normalizeShortCode(object.value("code").toString());
    const auto expiry = QDateTime::fromString(object.value("expiresAt").toString(), Qt::ISODateWithMs);
    if (!doc.isObject() || created.isEmpty() || created != object.value("code").toString() || !expiry.isValid())
        return fail(error, QObject::tr("The share code service sent an unexpected answer. Try again later."));
    if (code)
        *code = created;
    if (expiresAt)
        *expiresAt = expiry;
    return true;
}

bool SharePack::parseManifest(const QByteArray& body, QJsonObject* manifest, QString* error)
{
    if (body.size() > MaxJson)
        return fail(error, QObject::tr("Invalid or oversized share code."));
    QJsonParseError parseError;
    const auto doc = QJsonDocument::fromJson(body, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject())
        return fail(error, QObject::tr("Invalid share code contents."));
    if (!validate(doc.object(), error))
        return false;
    if (manifest)
        *manifest = doc.object();
    return true;
}

QByteArray SharePack::createBody(const QJsonObject& manifest, QString* error)
{
    if (!validate(manifest, error))
        return {};
    auto json = QJsonDocument(manifest).toJson(QJsonDocument::Compact);
    if (json.size() > MaxJson) {
        fail(error, QObject::tr("This modpack is too large to share (the limit is 4 MiB). Remove some mods and try again."));
        return {};
    }
    return json;
}

SharePackExportTask::SharePackExportTask(MinecraftInstance* instance) : m_instance(instance) {}
bool SharePackExportTask::abort()
{
    return m_task && m_task->abort();
}
void SharePackExportTask::executeTask()
{
    if (!m_instance) {
        emitFailed(tr("No instance to share."));
        return;
    }
    const QDir mods(m_instance->modsRoot());
    QStringList paths;
    QFileInfoList candidates;
    for (const auto& info : mods.entryInfoList(QDir::Files | QDir::System)) {
        const auto name = info.fileName();
        const bool nilMod = name.endsWith(".nilmod", Qt::CaseInsensitive) || name.endsWith(".nilmod.disabled", Qt::CaseInsensitive);
        if (!nilMod && !ModrinthPackExportTask::isSupportedArchive(name, Qt::CaseInsensitive))
            continue;
        paths << ("mods/" + name);
        if (!nilMod && info.isFile() && !info.isSymLink())
            candidates << info;
    }
    QMap<QString, QPair<QString, QString>> pinnedDownloads;
    QFile previous(QDir(m_instance->instanceRoot()).filePath("mrpack/modrinth.index.json"));
    if (previous.open(QIODevice::ReadOnly) && previous.size() <= MaxJson) {
        const auto manifest = QJsonDocument::fromJson(previous.readAll()).object();
        if (SharePack::validate(manifest)) {
            for (const auto& value : manifest.value("files").toArray()) {
                const auto file = value.toObject();
                if (SharePack::requiresManualDownload(file))
                    continue;
                pinnedDownloads.insert(file.value("path").toString(), { file.value("hashes").toObject().value("sha512").toString(),
                                                                        file.value("downloads").toArray().first().toString() });
            }
            // Toggling a mod only changes its suffix; the hash is still checked before reuse.
            const auto original = pinnedDownloads;
            for (auto it = original.cbegin(); it != original.cend(); ++it) {
                const auto alternate = it.key().endsWith(".disabled") ? it.key().chopped(9) : it.key() + ".disabled";
                if (!pinnedDownloads.contains(alternate))
                    pinnedDownloads.insert(alternate, it.value());
            }
        }
    }
    auto task = makeShared<ModrinthPackExportTask>(m_instance->name(), "1", "", false, m_instance, QString(), MMCZip::FilterFileFunction{},
                                                   QStringList{ "edge.forgecdn.net", "mediafilez.forgecdn.net", "media.forgecdn.net" },
                                                   pinnedDownloads, candidates);
    m_task = task;
    propagateFromOther(task.get());
    connect(task.get(), &Task::warningLogged, this, &SharePackExportTask::logWarning);
    connect(task.get(), &Task::abortStatusChanged, this, &Task::setAbortable);
    connect(task.get(), &Task::failed, this, &SharePackExportTask::emitFailed);
    connect(task.get(), &Task::aborted, this, &SharePackExportTask::emitAborted);
    connect(task.get(), &Task::succeeded, this, [this, exporter = task.get(), paths = std::move(paths)] {
        m_manifest = QJsonDocument::fromJson(exporter->manifestIndex()).object();
        m_manifest["formatVersion"] = 2;
        QJsonArray files;
        QSet<QString> downloadablePaths;
        const auto resolvedFiles = m_manifest.value("files").toArray();
        for (const auto& value : resolvedFiles) {
            auto file = value.toObject();
            if (hasSupportedDownloadUrl(file)) {
                // The exporter's `env` is a guess; only what the mod's metadata says goes into the share code.
                file.remove("env");
                files.append(file);
                downloadablePaths.insert(file.value("path").toString());
            }
        }
        for (const auto& path : paths) {
            if (!downloadablePaths.contains(path))
                files.append(QJsonObject{ { "path", path }, { "pohonManualDownload", true } });
        }
        const QDir mods(m_instance->modsRoot());
        const auto allMods = m_instance->loaderModList()->allMods();
        for (int i = 0; i < files.size(); ++i) {
            auto file = files[i].toObject();
            const auto filename = QFileInfo(file.value("path").toString()).fileName();
            file["pohonServerRequirement"] = ModFolderModel::serverRequirement(mods, filename);
            for (const auto* mod : allMods) {
                if (mod->fileinfo().fileName() == filename) {
                    // Raw metadata may hold control characters or be overlong; sanitizeForExport() cleans both.
                    file["name"] = mod->name();
                    file["version"] = mod->version();
                    if (const auto metadata = mod->metadata(); metadata && !SharePack::requiresManualDownload(file)) {
                        const auto env = SharePack::knownEnv(metadata->provider == ModPlatform::ResourceProvider::MODRINTH, metadata->side,
                                                             metadata->serverRequirementDeclaration);
                        if (!env.isEmpty())
                            file["env"] = env;
                    }
                    break;
                }
            }
            files[i] = file;
        }
        m_manifest["files"] = files;
        QStringList skipped;
        m_manifest = SharePack::sanitizeForExport(m_manifest, &skipped);
        for (const auto& path : skipped)
            logWarning(tr("%1 cannot be shared because its file name is not supported, so it was left out of the share code.").arg(path));
        QString error;
        if (!SharePack::validate(m_manifest, &error)) {
            emitFailed(error);
            return;
        }
        emitSucceeded();
    });
    task->start();
}

ShareCodeCreateTask::ShareCodeCreateTask(QJsonObject manifest, QNetworkAccessManager* network, QString baseUrl)
    : m_manifest(std::move(manifest)), m_network(network), m_baseUrl(std::move(baseUrl))
{}
bool ShareCodeCreateTask::abort()
{
    return !m_request || m_request->abort();
}
void ShareCodeCreateTask::executeTask()
{
    QString error;
    auto body = SharePack::createBody(m_manifest, &error);
    if (body.isEmpty()) {
        emitFailed(error);
        return;
    }
    setStatus(tr("Making a share code..."));
    auto [request, response] = Net::Upload::makeByteArray(SharePack::shareCodesUrl(m_baseUrl), std::move(body));
    request->setNetwork(m_network);
    m_request = request;
    connect(request.get(), &Task::progress, this, &Task::setProgress);
    connect(request.get(), &Task::aborted, this, &ShareCodeCreateTask::emitAborted);
    connect(request.get(), &Task::failed, this, [this, request = request.get()] {
        emitFailed(SharePack::createErrorMessage(request->replyStatusCode(), request->errorString()));
    });
    connect(request.get(), &Task::succeeded, this, [this, request = request.get(), response] {
        if (request->replyStatusCode() != 201) {
            emitFailed(SharePack::createErrorMessage(request->replyStatusCode(), request->errorString()));
            return;
        }
        QString error;
        if (!SharePack::parseCreated(*response, &m_code, &m_expiresAt, &error)) {
            emitFailed(error);
            return;
        }
        emitSucceeded();
    });
    request->start();
}

ShareCodeFetchTask::ShareCodeFetchTask(QString code, QNetworkAccessManager* network, QString baseUrl)
    : m_code(std::move(code)), m_network(network), m_baseUrl(std::move(baseUrl))
{}
bool ShareCodeFetchTask::abort()
{
    return !m_request || m_request->abort();
}
void ShareCodeFetchTask::executeTask()
{
    const auto code = SharePack::normalizeShortCode(m_code);
    if (code.isEmpty()) {
        emitFailed(tr("Invalid or unsupported share code."));
        return;
    }
    setStatus(tr("Opening share code %1...").arg(code));
    auto [request, response] = Net::Download::makeByteArray(SharePack::shareCodesUrl(m_baseUrl, code));
    request->setNetwork(m_network);
    m_request = request;
    connect(request.get(), &Task::progress, this, &Task::setProgress);
    connect(request.get(), &Task::aborted, this, &ShareCodeFetchTask::emitAborted);
    connect(request.get(), &Task::failed, this, [this, request = request.get()] {
        emitFailed(SharePack::fetchErrorMessage(request->replyStatusCode(), request->errorString()));
    });
    connect(request.get(), &Task::succeeded, this, [this, request = request.get(), response] {
        if (request->replyStatusCode() != 200) {
            emitFailed(SharePack::fetchErrorMessage(request->replyStatusCode(), request->errorString()));
            return;
        }
        QString error;
        if (!SharePack::parseManifest(*response, &m_manifest, &error)) {
            emitFailed(error);
            return;
        }
        emitSucceeded();
    });
    request->start();
}

SharePackImportTask::SharePackImportTask(QJsonObject manifest, QWidget* parent) : m_manifest(std::move(manifest)), m_parent(parent) {}
bool SharePackImportTask::abort()
{
    return m_task && m_task->abort();
}
void SharePackImportTask::executeTask()
{
    QString error;
    if (!SharePack::validate(m_manifest, &error)) {
        emitFailed(error);
        return;
    }
    QMap<QString, QString> requirements;
    for (const auto& value : m_manifest.value("files").toArray()) {
        const auto file = value.toObject();
        const auto fileName = QFileInfo(file.value("path").toString()).fileName();
        switch (SharePack::launcherAction(file)) {
            case SharePack::LauncherAction::UploadYourself:
                logWarning(tr("%1 is missing. Ask your friend to share the file manually, then add it to this instance’s Mods folder.")
                               .arg(fileName));
                continue;
            case SharePack::LauncherAction::SkipServerOnly:
                logWarning(tr("%1 is a server-only mod, so it was not installed.").arg(fileName));
                continue;
            case SharePack::LauncherAction::Install:
                break;
        }
        const auto requirement = file.value("pohonServerRequirement").toString("unknown");
        if (requirement != "unknown")
            requirements.insert(fileName, requirement);
    }
    QFile index(QDir(m_stagingPath).filePath("modrinth.index.json"));
    const auto indexData = QJsonDocument(SharePack::installIndex(m_manifest)).toJson(QJsonDocument::Compact);
    if (!index.open(QIODevice::WriteOnly | QIODevice::Truncate) || index.write(indexData) != indexData.size()) {
        emitFailed(tr("Could not write share pack index."));
        return;
    }
    index.close();

    const QDir mods(QDir(m_stagingPath).filePath("minecraft/mods"));
    if (!requirements.isEmpty() && !ModFolderModel::setServerRequirements(mods, requirements)) {
        emitFailed(tr("Could not save server requirements."));
        return;
    }
    if (const auto server = m_manifest.value("pohonServer").toObject(); !server.isEmpty()) {
        const auto address = server.value("address").toString();
        if (!ServersDat::addServer(QDir(m_stagingPath).filePath("minecraft/servers.dat"), server.value("name").toString(), address))
            logWarning(tr("Could not add %1 to the server list. Add it in Multiplayer yourself.").arg(address));
    }
    auto task = makeShared<ModrinthCreationTask>(m_stagingPath, m_globalSettings, m_parent, QString());
    task->setCreateOnly();
    task->setName(*this);
    task->setIcon(m_instIcon);
    task->setGroup(m_instGroup);
    m_task = task;
    propagateFromOther(task.get());
    connect(task.get(), &Task::abortStatusChanged, this, &Task::setAbortable);
    connect(task.get(), &Task::succeeded, this, &SharePackImportTask::emitSucceeded);
    connect(task.get(), &Task::failed, this, &SharePackImportTask::emitFailed);
    connect(task.get(), &Task::aborted, this, &SharePackImportTask::emitAborted);
    task->start();
}
