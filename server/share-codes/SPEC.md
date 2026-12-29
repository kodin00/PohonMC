# Share code spec (format version 2)

The one contract between the PohonMC launcher, the share code service and Pohon Craft (miho). Change it here first; both apps and the service follow. Test fixtures live in `fixtures/` and both apps' test suites read them (miho keeps a copy in `internal/sharecode/testdata/`; keep them identical).

## 1. Words

- **Share code**: `PM-XXXX-XXXX-XXXX`, Crockford-style alphabet `0123456789ABCDEFGHJKMNPQRSTVWXYZ`, case insensitive on input, upper case on output. Names one stored share manifest.
- **Share manifest**: the JSON document a code points to (section 3).
- **Snapshot code**: immutable, expires 7 days after creation. What the launcher makes.
- **Server code**: updatable, never expires, can be deleted. Only Pohon Craft makes them (service token required). One per Pohon Craft server, kept for the server's life.
- **Legacy code**: `POHON1:<base64url(qCompress(json))>`, format version 1, made by older launchers. The launcher still opens them; nothing makes them any more; Pohon Craft does not accept them.

## 2. HTTP API

Base: `https://pohonmc.labcoding.dev/api/v1/share-codes`. All bodies JSON (`application/json`), max 4 MiB. Errors: `{ "error": "<text>" }`.

| Request | Auth | Response |
| --- | --- | --- |
| `POST /api/v1/share-codes` with a manifest | none | `201 { code, expiresAt }`, `Location`. Snapshot code. |
| `POST /api/v1/share-codes?kind=server` with a manifest | `Authorization: Bearer <service token>` | `201 { code, expiresAt: null, writeSecret }`. Server code. `writeSecret` is shown once; the service keeps only its SHA-256. |
| `GET /api/v1/share-codes/{code}` | none | `200` manifest exactly as stored, or `404` (unknown, expired, deleted). |
| `PUT /api/v1/share-codes/{code}` with a manifest | service token **and** `X-Share-Write-Secret: <writeSecret>` | `200 { code, expiresAt: null }`. Replaces the manifest. `404` for unknown codes and for snapshot codes; `403` for a wrong secret. |
| `DELETE /api/v1/share-codes/{code}` | service token **and** write secret | `204`. Idempotent: `204` also for an unknown or already deleted code. `404` for a snapshot code (it cannot be deleted). |

- Service token: the service's `SHARE_SERVICE_TOKEN` environment variable, compared in constant time. A missing or wrong token on a route that needs it is `401`. Requests with a valid token skip the per-IP rate limit; all others keep it (30 per 60 s per IP and method). New snapshots without a token are also limited to 64 MiB per IP and day. Both answer `429` with `Retry-After`.
- A missing `X-Share-Write-Secret` counts as a wrong secret (`403`), after the unknown and snapshot checks above. An unknown `?kind=` value is `400`.
- `POST` and `PUT` also answer `400` (the body is not UTF-8 JSON), `413` (over 4 MiB), `415` (not `application/json`). Every request can answer `503` (the service is busy, full or unavailable).
- Errors which Node.js answers itself, before the request reaches the service (malformed HTTP, headers too large or too slow), have an empty body.
- `writeSecret`: 32 random bytes, base64url without padding. Compared by SHA-256 in constant time.
- The service validates every manifest it stores (POST and PUT) with the rules in section 3 and answers `422` if it fails. It accepts format versions 1 and 2.
- Manifests are public to anyone with the code. They must never hold personal data.

## 3. Manifest

Same shape as Modrinth's `modrinth.index.json`, with PohonMC extensions.

```json
{
  "formatVersion": 2,
  "game": "minecraft",
  "name": "My Server",
  "dependencies": { "minecraft": "1.21.1", "fabric-loader": "0.16.10" },
  "pohonServer": { "name": "My Server", "address": "myserver.example.id" },
  "files": [
    {
      "path": "mods/lithium.jar",
      "hashes": { "sha512": "<128 lowercase hex>" },
      "downloads": ["https://cdn.modrinth.com/data/<project>/versions/<version>/lithium.jar"],
      "env": { "client": "optional", "server": "required" },
      "pohonServerRequirement": "required",
      "name": "Lithium",
      "version": "0.14.0",
      "fileSize": 123456
    },
    { "path": "mods/private-mod.jar", "pohonManualDownload": true, "name": "Private Mod" }
  ]
}
```

Top level:

- `formatVersion`: `1` or `2`. Writers make `2`.
- `game`: `"minecraft"`.
- `name`: text, 1 to 256 characters, no control characters.
- Hashes are lower case hex.
- `dependencies`: `minecraft` plus at most one loader: `fabric-loader`, `quilt-loader`, `forge`, `neoforge`. Version `^[A-Za-z0-9][A-Za-z0-9._+-]{0,127}$`, no `..`.
- `pohonServer` (v2, optional): `{ name, address }`. `name` text 1 to 64 characters. `address` is a host name with an optional port: `^[a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?(\.[a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?)+(:[0-9]{1,5})?$`, lower case, at most 253 characters, port 1 to 65535. The last label must not be all digits, so IPv4 addresses are refused. Never an IP address of a player. Validated whenever present, also in a version 1 manifest. Launchers add it to the new instance's server list.
- `files`: at most 5000.

Each file:

- `path`: `mods/<filename>`, extension `.jar`, `.zip`, `.litemod` or `.nilmod`, optional `.disabled`; no `..`, no leading dot, no Windows reserved names, no `<>:"/\|?*!` or control characters; unique case-insensitively.
- Downloadable file: `hashes.sha512` (128 hex) and `downloads` with exactly one https URL on `cdn.modrinth.com`, `edge.forgecdn.net`, `mediafilez.forgecdn.net` or `media.forgecdn.net` (no port, userinfo or fragment). `.nilmod` cannot be downloadable.
- Manual file: `pohonManualDownload: true` and no `downloads` or `hashes`. The receiver must get the jar elsewhere.
- `env` (optional):
  - v1: if present and not empty, `client` must be `required` and `server` `required` or `unsupported`.
  - v2: `client` and `server` each one of `required`, `optional`, `unsupported`; not both `unsupported`. Either key may be missing (unknown).
- `pohonServerRequirement` (optional): `required`, `optional` or `unknown`. Set by the person who shared it.
- `name`, `version` (optional): display text, 1 to 256 characters.
- `fileSize` (optional): non-negative integer, display only.

## 4. What each receiver installs

**Launcher (new instance):** every downloadable file except those with `env.client == "unsupported"`. Manual files are listed as missing. "Install server-required mods only" keeps its current meaning.

**Pohon Craft (new server):** decides per file whether it is a server mod, in this order:

1. Manual file, or a download host other than `cdn.modrinth.com` (CurseForge): not installed, listed as "upload this jar yourself" (`upload_yourself`).
2. `pohonServerRequirement` is `required` or `optional`: install.
3. `env.server` is `required` or `optional`: install. `env.server` is `unsupported`: skip as client only (`client_only`).
4. Otherwise look the sha512 up on Modrinth (`POST /v2/version_files`, `algorithm: sha512`) and use the version's project `server_side`: `unsupported` → `client_only`, anything else → install. A hash Modrinth does not know → `upload_yourself`.

Installed files are the exact files in the manifest (same sha512), never a newer version. A `quilt-loader` manifest is refused by Pohon Craft (`unsupported_loader`).

**Pohon Craft (making a server code):** only Fabric, Forge and NeoForge servers. Loader keys: `fabric` → `fabric-loader`, `forge` → `forge`, `neoforge` → `neoforge`. Files: the server's Modrinth mods (with `env` from Modrinth), plus, for a server running a Modrinth modpack, every file of the pack's index (client-only files included, with their `env`). Uploaded jars become manual files. `pohonServer` carries the server's public address. Pack overrides (configs) are never included.

## 5. Fixtures

`fixtures/*.json` are manifests; `fixtures/expectations.json` says for each one whether it is valid and, where it matters, what each receiver does with each file (launcher: `install`, `skip_server_only`, `upload_yourself`; Pohon Craft: `install`, `client_only`, `upload_yourself`, `lookup`; `miho_refuse` names a refusal of the whole manifest). `lookup` means rule 4 decides (needs Modrinth; tests stub it).
