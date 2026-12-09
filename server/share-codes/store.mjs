// SPDX-License-Identifier: GPL-3.0-only

import { equalDigests } from './secrets.mjs';

export const LIFETIME_MS = 7 * 24 * 60 * 60 * 1000;
export const MAX_MANIFEST_BYTES = 4 * 1024 * 1024;
const CHUNK_BYTES = 1024 * 1024;
const CHUNK_KEYS = Array.from({ length: MAX_MANIFEST_BYTES / CHUNK_BYTES }, (_, index) => `manifest:${index}`);

export function joinBytes(chunks, size) {
    const bytes = new Uint8Array(size);
    let offset = 0;
    for (const chunk of chunks) {
        bytes.set(chunk, offset);
        offset += chunk.byteLength;
    }
    return bytes;
}

function chunkEntries(body) {
    const entries = {};
    // Each SQLite value stays below the per-row limit, including on older runtimes.
    for (let offset = 0; offset < body.byteLength; offset += CHUNK_BYTES)
        entries[CHUNK_KEYS[offset / CHUNK_BYTES]] = body.slice(offset, offset + CHUNK_BYTES);
    return entries;
}

// The storage of one share code, on a Durable Object's `ctx.storage`.
//
// Keys: `kind` ('snapshot' or 'server'; snapshots stored before server codes existed have only `expiresAt`),
// `expiresAt` (snapshots only), `secretHash` (server codes only: the digest of the write secret), `manifest:N` chunks.
export class ShareStore {
    constructor(storage) {
        this.storage = storage;
    }

    async #kind() {
        const kind = await this.storage.get('kind');
        if (kind !== undefined)
            return kind;
        return await this.storage.get('expiresAt') === undefined ? undefined : 'snapshot';
    }

    // Returns the expiry (ms, null for a server code) or `undefined` when the code is taken.
    async create(body, kind, secretHash) {
        if (await this.#kind() !== undefined)
            return undefined;

        if (kind === 'server') {
            await this.storage.put({ kind, secretHash, ...chunkEntries(body) });
            return null;
        }

        const expiresAt = Date.now() + LIFETIME_MS;
        // Schedule cleanup and save the manifest in one atomic batch.
        await Promise.all([
            this.storage.setAlarm(expiresAt),
            this.storage.put({ kind: 'snapshot', expiresAt, ...chunkEntries(body) }),
        ]);
        return expiresAt;
    }

    async read() {
        const entries = await this.storage.get(['kind', 'expiresAt', 'secretHash', ...CHUNK_KEYS]);
        const kind = entries.get('kind') ?? (entries.has('expiresAt') ? 'snapshot' : undefined);
        if (kind === undefined || (kind === 'snapshot' && Date.now() >= entries.get('expiresAt')))
            return null;

        const chunks = CHUNK_KEYS.map(key => entries.get(key)).filter(chunk => chunk !== undefined);
        if (chunks.length === 1)
            return chunks[0];
        return joinBytes(chunks, chunks.reduce((size, chunk) => size + chunk.byteLength, 0));
    }

    // 'ok', 'not_found' (unknown or snapshot) or 'forbidden' (wrong secret).
    async replace(body, secretHash) {
        if (await this.#kind() !== 'server')
            return 'not_found';
        if (!equalDigests(await this.storage.get('secretHash'), secretHash))
            return 'forbidden';

        // One atomic write: the new chunks replace the old ones, stale chunk keys go.
        const entries = chunkEntries(body);
        const stale = CHUNK_KEYS.filter(key => !Object.hasOwn(entries, key));
        await Promise.all([this.storage.put(entries), stale.length > 0 ? this.storage.delete(stale) : undefined]);
        return 'ok';
    }

    // 'ok' (deleted, or already gone), 'snapshot' (cannot be deleted) or 'forbidden' (wrong secret).
    async remove(secretHash) {
        const kind = await this.#kind();
        if (kind === undefined)
            return 'ok';
        if (kind !== 'server')
            return 'snapshot';
        if (!equalDigests(await this.storage.get('secretHash'), secretHash))
            return 'forbidden';

        await this.storage.deleteAll();
        return 'ok';
    }

    async alarm() {
        const expiresAt = await this.storage.get('expiresAt');
        if (expiresAt === undefined || await this.storage.get('kind') === 'server')
            return;
        if (Date.now() < expiresAt) {
            await this.storage.setAlarm(expiresAt);
            return;
        }
        await this.storage.deleteAll();
    }
}
