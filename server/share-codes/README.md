# PohonMC share-code API

The `pohonmc-share-codes` Cloudflare Worker serves `https://pohonmc.labcoding.dev`. The contract (routes, manifest format, what each receiver installs) is [SPEC.md](SPEC.md); this file covers running and deploying the Worker.

| Request | Auth | Response |
| --- | --- | --- |
| `POST /api/v1/share-codes` with a manifest as `application/json` | none | `201 { code, expiresAt }` and `Location`. A snapshot code, valid for seven days. |
| `POST /api/v1/share-codes?kind=server` with a manifest | `Authorization: Bearer <service token>` | `201 { code, expiresAt: null, writeSecret }`. A server code: no expiry. `writeSecret` is shown once; only its SHA-256 is stored. |
| `GET /api/v1/share-codes/{code}` | none | `200` with the manifest exactly as stored, or `404` (unknown, expired, deleted). Codes are case insensitive. |
| `PUT /api/v1/share-codes/{code}` with a manifest | service token and `X-Share-Write-Secret` | `200 { code, expiresAt: null }`. `404` for unknown and snapshot codes, `403` for a wrong secret. |
| `DELETE /api/v1/share-codes/{code}` | service token and `X-Share-Write-Secret` | `204`, also when the code is already gone. `403` for a wrong secret, `404` for a snapshot code (snapshots expire by themselves). |

Other methods on a path answer `405` with `Allow` (`POST` on the collection, `GET, PUT, DELETE` on a code). A missing or wrong service token on a route that needs one is `401`. A manifest that fails validation is `422` with a short reason; other errors are `400` (not JSON), `413` (over 4 MiB), `415` (not `application/json`), `429` (rate limited, with `Retry-After`) and `503`. All errors are `{ "error": "<text>" }`.

Requests with a valid service token skip the per-IP rate limit (30 per 60 s per IP and method); all others keep it.

## Files

| File | Contents |
| --- | --- |
| `worker.mjs` | Worker entry and the `ShareCode` Durable Object class. The only file that imports `cloudflare:workers`. |
| `service.mjs` | Routing, authentication, rate limit, request and response handling. |
| `store.mjs` | Storage of one share code on a Durable Object (chunks, expiry, secret hash, alarm). |
| `validate.mjs` | Manifest validation, SPEC section 3. |
| `secrets.mjs` | SHA-256, constant-time comparison, write secret, bearer token. |
| `metadata.json` | Worker settings and bindings. |
| `fixtures/` | Manifests and `expectations.json`, shared with Pohon Craft (miho keeps an identical copy). |
| `test/` | `node --test` suites. |

## Service token

The Worker secret `SHARE_SERVICE_TOKEN` is the bearer token Pohon Craft sends. Without it set, every request that needs a token is `401`. Never commit it. Set it with Wrangler:

```sh
wrangler secret put SHARE_SERVICE_TOKEN --name pohonmc-share-codes
```

or, when deploying through the API, as a `secret_text` binding named `SHARE_SERVICE_TOKEN` (or through the [Secrets API](https://developers.cloudflare.com/api/resources/workers/subresources/scripts/subresources/secrets/)). Rotate it by setting a new value and updating Pohon Craft's copy. Server codes and their write secrets are not affected.

## Tests

Node 22 or newer, no dependencies:

```sh
cd server/share-codes
node --test
```

`validate.test.mjs` checks every file in `fixtures/` against `expectations.json` (`valid`) plus focused cases. `service.test.mjs` drives the whole request handler with a fake environment (in-memory storage, a counting rate limiter). `store.test.mjs` covers chunking and cleanup.

## Deploy

Upload through the [Workers Script Upload API](https://developers.cloudflare.com/api/resources/workers/subresources/scripts/methods/update/) as a multipart module upload: `metadata.json` plus every module of the Worker (`worker.mjs`, `service.mjs`, `store.mjs`, `validate.mjs`, `secrets.mjs`) as parts named after their file, `Content-Type: application/javascript+module`. Uploading `worker.mjs` alone fails because it imports the others.

The Durable Object class did not change shape, so no new migration is needed. `metadata.json` still carries the first-upload `migrations` field; omit it on later uploads unless introducing a new migration. Secrets set with Wrangler or the Secrets API survive an upload that keeps the `SHARE_SERVICE_TOKEN` binding; with the API, repeat it as `{ "type": "inherit", "name": "SHARE_SERVICE_TOKEN" }` in the bindings (unverified for this deployment). The production hostname is attached as a Worker Custom Domain.

Snapshot codes stored before server codes existed keep working: a record with only `expiresAt` is read as a snapshot.
