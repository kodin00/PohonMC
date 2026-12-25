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

#include <QDateTime>
#include <QJsonObject>
#include <QUrl>
#include "InstanceTask.h"
#include "modplatform/ModIndex.h"
#include "net/NetRequest.h"

class MinecraftInstance;
class QNetworkAccessManager;

// Share manifests and share codes. The contract is server/share-codes/SPEC.md.
namespace SharePack {
// What the launcher does with one manifest file when it creates an instance (SPEC section 4).
enum class LauncherAction { Install, SkipServerOnly, UploadYourself };

// Legacy codes: POHON1:<base64url(qCompress(json))>. Still opened, never made.
bool isLegacyCode(const QString& code);
bool decode(const QString& code, QJsonObject* manifest, QString* error = nullptr);

// Short codes: PM-XXXX-XXXX-XXXX. Returns the canonical upper-case code, or an empty string when `text` is not one.
// Case, whitespace, line breaks and dashes are ignored; O, I and L are read as 0, 1 and 1.
QString normalizeShortCode(const QString& text);
QUrl shareCodesUrl(const QString& baseUrl, const QString& code = {});
// User-facing messages for a failed request; `status` is the HTTP status, or <= 0 when no response arrived.
QString createErrorMessage(int status, const QString& networkError);
QString fetchErrorMessage(int status, const QString& networkError);
// Reads a `201 { code, expiresAt }` response.
bool parseCreated(const QByteArray& body, QString* code, QDateTime* expiresAt, QString* error = nullptr);
// Reads and validates a fetched manifest.
bool parseManifest(const QByteArray& body, QJsonObject* manifest, QString* error = nullptr);
// The request body for a new snapshot code; empty (with `error` set) when the manifest is invalid or too large.
QByteArray createBody(const QJsonObject& manifest, QString* error = nullptr);

bool validate(const QJsonObject& manifest, QString* error = nullptr);
bool requiresManualDownload(const QJsonObject& file);
// A downloadable file served by CurseForge. Pohon Craft servers do not install these.
bool isCurseForgeDownload(const QJsonObject& file);
LauncherAction launcherAction(const QJsonObject& file);
// The modrinth.index.json the instance creation task installs from: format version 1, only the files the launcher
// installs (see launcherAction()), without `env` so no file is turned into an optional one.
QJsonObject installIndex(const QJsonObject& manifest);
// A format version 2 `env` from what the mod's Modrinth metadata says; keys that are not known are left out, and both
// sides are never `unsupported`. Empty when nothing is known.
QJsonObject knownEnv(bool fromModrinth, ModPlatform::Side side, const QString& serverDeclaration);
// Strips control characters, trims and truncates to `max`; empty when nothing usable remains.
QString sanitizeText(const QString& text, int max = 256);
// Returns a copy of an export manifest that always passes validate() (apart from the file-count cap): text is
// sanitised, unusable entries are downgraded to manual downloads, and entries with unusable or duplicate paths are
// dropped (their paths are appended to `skippedPaths`).
QJsonObject sanitizeForExport(const QJsonObject& manifest, QStringList* skippedPaths = nullptr);
// Keeps only server-required files, drops the ".disabled" suffix and keeps one entry per path, preferring the
// entry that was enabled in the source.
QJsonObject requiredOnly(const QJsonObject& manifest);
}  // namespace SharePack

// Builds the share manifest of an instance (format version 2).
class SharePackExportTask : public Task {
    Q_OBJECT
   public:
    explicit SharePackExportTask(MinecraftInstance* instance);
    QJsonObject manifest() const { return m_manifest; }
    bool abort() override;

   protected:
    void executeTask() override;

   private:
    MinecraftInstance* m_instance;
    Task::Ptr m_task;
    QJsonObject m_manifest;
};

// Stores a manifest with the share code service and gets a snapshot code for it.
class ShareCodeCreateTask : public Task {
    Q_OBJECT
   public:
    ShareCodeCreateTask(QJsonObject manifest, QNetworkAccessManager* network, QString baseUrl);
    QString code() const { return m_code; }
    QDateTime expiresAt() const { return m_expiresAt; }
    bool abort() override;

   protected:
    void executeTask() override;

   private:
    QJsonObject m_manifest;
    QNetworkAccessManager* m_network;
    QString m_baseUrl;
    Net::NetRequest::Ptr m_request;
    QString m_code;
    QDateTime m_expiresAt;
};

// Fetches the manifest a short code names.
class ShareCodeFetchTask : public Task {
    Q_OBJECT
   public:
    ShareCodeFetchTask(QString code, QNetworkAccessManager* network, QString baseUrl);
    QJsonObject manifest() const { return m_manifest; }
    bool abort() override;

   protected:
    void executeTask() override;

   private:
    QString m_code;
    QNetworkAccessManager* m_network;
    QString m_baseUrl;
    Net::NetRequest::Ptr m_request;
    QJsonObject m_manifest;
};

class SharePackImportTask : public InstanceTask {
    Q_OBJECT
   public:
    explicit SharePackImportTask(QJsonObject manifest, QWidget* parent = nullptr);
    bool abort() override;

   protected:
    void executeTask() override;

   private:
    QJsonObject m_manifest;
    QWidget* m_parent;
    Task::Ptr m_task;
};
