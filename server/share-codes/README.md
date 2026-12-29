# PohonMC share-code API

A small Node service that stores share manifests behind short codes. It runs as a container behind a reverse proxy (Caddy) and serves `https://pohonmc.labcoding.dev`. The contract (routes, manifest format, what each receiver installs) is [SPEC.md](SPEC.md); this file covers running the service.

| Request | Auth | Response |
| --- | --- | --- |
| `POST /api/v1/share-codes` with a manifest as `application/json` | none | `201 { code, expiresAt }` and `Location`. A snapshot code, valid for seven days. |
| `POST /api/v1/share-codes?kind=server` with a manifest | `Authorization: Bearer <service token>` | `201 { code, expiresAt: null, writeSecret }`. A server code: no expiry. `writeSecret` is shown once; only its SHA-256 is stored. |
| `GET /api/v1/share-codes/{code}` | none | `200` with the manifest exactly as stored, or `404` (unknown, expired, deleted). Codes are case insensitive. |
| `PUT /api/v1/share-codes/{code}` with a manifest | service token and `X-Share-Write-Secret` | `200 { code, expiresAt: null }`. `404` for unknown and snapshot codes, `403` for a wrong secret. |
| `DELETE /api/v1/share-codes/{code}` | service token and `X-Share-Write-Secret` | `204`, also when the code is already gone. `403` for a wrong secret, `404` for a snapshot code (snapshots expire by themselves). |

Other methods on a path answer `405` with `Allow` (`POST` on the collection, `GET, PUT, DELETE` on a code). A missing or wrong service token on a route that needs one is `401`. A manifest that fails validation is `422` with a short reason; other errors are `400` (not JSON, which includes a body starting with a byte order mark), `413` (over 4 MiB), `415` (not `application/json`), `429` (rate limited, with `Retry-After`) and `503`. All errors are `{ "error": "<text>" }`.

Requests with a valid service token skip the rate limit (30 per 60 s per client and method) and the daily quota (64 MiB of new snapshots per client); all others keep them.

`GET /healthz` is for monitoring and is not part of the contract: `200` when the database can be read, else `503`.

## Files

| File | Contents |
| --- | --- |
| `server.mjs` | Entry point: settings, periodic cleanup, shutdown. |
| `http.mjs` | The `node:http` server: timeouts, limits, and the conversion to and from the request handler. |
| `service.mjs` | Routing, authentication, rate limit, request and response handling. |
| `store.mjs` | All share codes, in one SQLite database (`node:sqlite`). |
| `limiter.mjs` | The rate limiter, the daily quota and the memory budgets, all in memory. |
| `validate.mjs` | Manifest validation, SPEC section 3. |
| `secrets.mjs` | SHA-256, constant-time comparison, write secret, bearer token. |
| `log.mjs` | Log lines, as JSON on standard output. |
| `backup.mjs`, `healthcheck.mjs` | Programs to run inside the container. |
| `Dockerfile` | The image. |
| `fixtures/` | Manifests and `expectations.json`, shared with Pohon Craft (miho keeps an identical copy). |
| `test/` | `node --test` suites, and `smoke-image.sh` for the image. |

## Settings

| Variable | Default | Meaning |
| --- | --- | --- |
| `SHARE_SERVICE_TOKEN` | not set | The bearer token Pohon Craft sends. Whitespace around it is ignored. When unset or empty, every request that needs a token is `401`. |
| `SHARE_MAX_STORAGE_MB` | `1024` | Size in MiB from which new snapshots are refused with `503`. |
| `PORT` | `8080` | Port to listen on, on all interfaces. |
| `DATA_DIR` | `/data` | Directory of the database, `share-codes.db`. The only place the service writes to. |

Make a service token with `openssl rand -base64 32` and never commit it. To rotate it, change it here and in Pohon Craft and recreate the container. Server codes and their write secrets are not affected.

## Run locally

Node 26 or newer, no dependencies:

```sh
cd server/share-codes
mkdir -p /tmp/share-codes
DATA_DIR=/tmp/share-codes SHARE_SERVICE_TOKEN=local-only node server.mjs
```

```sh
curl --header 'Content-Type: application/json' --data-binary @fixtures/v2-full.json http://127.0.0.1:8080/api/v1/share-codes
```

A launcher built with `-DLauncher_SHARE_CODES_BASE_URL=http://127.0.0.1:8080` uses it.

## Tests

```sh
cd server/share-codes
node --test
```

`validate.test.mjs` checks every file in `fixtures/` against `expectations.json` (`valid`) plus focused cases. `service.test.mjs` drives the request handler, `http.test.mjs` the server over real sockets, and `process.test.mjs` the programs themselves, with restarts and a backup.

With Docker, test the image the way CI does:

```sh
docker build --tag share-codes server/share-codes
server/share-codes/test/smoke-image.sh share-codes
```

## Image

`ghcr.io/kodin00/pohonmc-share-codes`, for `linux/amd64` and `linux/arm64`. `.github/workflows/share-codes.yml` publishes it for each push to `develop` that changes this directory or the workflow, after the tests pass:

- `sha-<first 7 characters of the commit>`: one commit. Use this in production.
- `latest`: the newest of them.

It runs as uid and gid 1000 and needs nothing but a volume on `/data`:

```sh
docker run --read-only --tmpfs /tmp --cap-drop ALL --security-opt no-new-privileges \
  --volume share-codes:/data --env SHARE_SERVICE_TOKEN ghcr.io/kodin00/pohonmc-share-codes:latest
```

A new named volume gets the right owner by itself. A bind-mounted directory must belong to 1000:1000. Run one container per volume: the rate limit and the storage limit are kept by the process.

`docker stop` lets requests in progress finish, for at most 8 seconds.

## Storage

- A code is stored in a single SQLite statement and is on disk before the client gets its answer. After a crash it is there completely or not at all.
- Expired snapshots are never served. They are deleted at startup, every 10 minutes, and when the storage limit is reached.
- The limit counts the space in use in the database, server codes included. At the limit only new snapshots stop; reads, server codes and deletes go on. Server codes can therefore take the database over the limit.
- Deleted space is used again, but the file does not shrink. Besides the database, allow some tens of MiB for its write-ahead log, and room for a second copy during a backup.

## Backup and restore

The examples assume a Compose service named `share-codes`. A backup is a consistent copy, made while the service runs, and is checked before it is written out:

```sh
docker compose exec -T share-codes node backup.mjs > share-codes.db.new && mv share-codes.db.new share-codes.db.backup
```

`-T` matters: a terminal would damage the file. The backup is good only if the command succeeds, hence the `&&`. It holds every manifest and the hashes of the write secrets, so keep it private.

To restore, stop the service, replace the database together with its write-ahead log, and start again. The file is checked first: when it is empty, cut off, damaged or not a database that this version of the service can open, the middle command fails and the database stays as it is, so do not take the restore as done. The next start deletes the refused file.

```sh
docker compose stop share-codes
docker compose run --rm --no-deps -T share-codes sh -c \
  'umask 077 && cat > /data/backup-restore.db &&
   node -e "
     const { Database } = require(\"node:sqlite\");
     const copy = new Database(\"/data/backup-restore.db\", { readOnly: true });
     const pragma = name => Object.values(copy.prepare(\"PRAGMA \" + name).get())[0];
     if (pragma(\"quick_check(1)\") !== \"ok\" || pragma(\"user_version\") !== 1 ||
         pragma(\"page_count\") * pragma(\"page_size\") !== require(\"node:fs\").statSync(\"/data/backup-restore.db\").size)
       throw new Error(\"The backup is empty, damaged or from another version. Nothing was replaced.\");
     copy.prepare(\"SELECT expires_at, secret_hash, manifest FROM shares LIMIT 1\").get();
   " &&
   rm -f /data/share-codes.db-wal /data/share-codes.db-shm && mv /data/backup-restore.db /data/share-codes.db' \
  < share-codes.db.backup
docker compose up --detach share-codes
```

Codes made after the backup are gone, and server codes deleted after it are back.

## Upgrade

1. Make a backup.
2. Set the new `sha-` tag and run `docker compose up --detach share-codes`.
3. Check that the container becomes healthy.

To go back, set the old tag. The database carries a version number, and a service that does not know the version refuses to start instead of guessing (the log says `Unsupported database version`); then restore the backup from step 1.

Dependabot proposes new builds of the pinned Node image. Merging one publishes a new image, which still has to be rolled out.

## Security notes

- **Network exposure**: never publish the port. The service speaks plain HTTP and expects a reverse proxy in front.
- **Rate limit**: the client address comes from `X-Real-IP` alone, so the proxy must overwrite that header on every request (Caddy: `header_up X-Real-IP {client_ip}`). Otherwise clients can pick their own bucket. With another proxy or a CDN in front of Caddy, name it in Caddy's `trusted_proxies`; else `{client_ip}` is that proxy, and many clients end up in one bucket. Requests without a valid address share one bucket. IPv6 clients count per /64. The counters are lost on a restart.
- **Resource limits**: bodies are cut off at 4 MiB while they arrive. Headers must arrive within 10 seconds, a whole request within 60, and at most 256 connections are open at once. Unfinished uploads and unread answers may hold 64 MiB each, and 8 MiB each per client; beyond that the answer is `503`. The first 64 KiB of an upload, answers up to that size and uploads with a service token do not count, so ordinary use goes on. JSON with more nested values than a manifest can have is refused before it is parsed. Give the container a memory limit of 512 MiB.
- **Storage**: anonymous uploads stop at `SHARE_MAX_STORAGE_MB`, which protects whatever else is on the disk. Filling it blocks new snapshots until old ones expire, so one client may store at most 64 MiB a day. Many addresses together can still fill it.
- **Secrets**: only the SHA-256 of a write secret is stored. Tokens and secrets are compared in constant time.
- **Logs**: no codes, manifests, tokens, write secrets or client addresses. Check that the proxy's access log does the same: codes are part of the URL.
- **Container**: non-root, read-only root filesystem, no capabilities. CI runs the image with exactly these restrictions.
