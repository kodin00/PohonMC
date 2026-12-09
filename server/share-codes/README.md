# PohonMC share-code API

The `pohonmc-share-codes` Cloudflare Worker serves `https://pohonmc.labcoding.dev`.

| Request | Response |
| --- | --- |
| `POST /api/v1/share-codes` with the PohonMC share manifest as `application/json` | `201` with `code` (for example `PM-K7M4-Q9TX-2H6A`) and `expiresAt` (UTC ISO 8601). `Location` points to the manifest. |
| `GET /api/v1/share-codes/{code}` | `200` with the original JSON manifest, or `404` for unknown or expired codes. Codes are case insensitive. |

Anyone with the code can fetch its snapshot for seven days. To regenerate a code, POST the manifest again from the local instance or a saved copy. Every POST creates a new snapshot with its own expiry. The body limit is 4 MiB. Errors return a JSON object with an `error` string. Rate-limited requests return `429` with `Retry-After`.

Deploy `worker.mjs` and `metadata.json` via the [Workers Script Upload API](https://developers.cloudflare.com/api/resources/workers/subresources/scripts/methods/update/). Include the `migrations` field on the first upload to provision the SQLite-backed Durable Object. Omit it on subsequent uploads unless introducing a new migration. The production hostname is attached as a Worker Custom Domain.
