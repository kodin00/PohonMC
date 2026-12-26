// SPDX-License-Identifier: GPL-3.0-only

import { join } from 'node:path';
import { Database } from 'node:sqlite';
import { equalDigests } from './secrets.mjs';

export const LIFETIME_MS = 7 * 24 * 60 * 60 * 1000;
const SCHEMA_VERSION = 1;
// Rows per sweep step: at most 100 MiB of manifests, so one step never blocks other requests for long.
const SWEEP_ROWS = 25;

// A snapshot has `expires_at`, a server code has `secret_hash` (the digest of its write secret); never both.
// `manifest` comes last so reading the other columns does not walk through it.
const SCHEMA = `
    BEGIN;
    CREATE TABLE shares (
        code TEXT NOT NULL PRIMARY KEY,
        expires_at INTEGER,
        secret_hash TEXT,
        manifest BLOB NOT NULL,
        CHECK ((expires_at IS NULL) <> (secret_hash IS NULL))
    ) STRICT;
    CREATE INDEX shares_expiry ON shares (expires_at) WHERE expires_at IS NOT NULL;
    PRAGMA user_version = ${SCHEMA_VERSION};
    COMMIT;
`;

// Backups in progress, in the data directory. Leftovers of an interrupted one are deleted at startup.
export const TEMPORARY_BACKUP_PREFIX = 'backup-';

export function databasePath(dataDir) {
    return join(dataDir, 'share-codes.db');
}

// All share codes, in one SQLite database. Every change is a single statement, so it is stored completely or not at all,
// and it is on disk when the call returns (WAL with synchronous=FULL).
export class ShareStore {
    #database;
    #statements;

    // `maxBytes` limits snapshots only; server codes are always accepted.
    constructor(path, { maxBytes = Infinity } = {}) {
        this.maxBytes = maxBytes;
        this.#database = new Database(path, { timeout: 5000 });
        try {
            this.#open();
        } catch (error) {
            this.#database.close();
            throw error;
        }
    }

    #open() {
        this.#database.exec(`
            PRAGMA journal_mode = WAL;
            PRAGMA synchronous = FULL;
            PRAGMA journal_size_limit = 16777216;
        `);
        const version = this.#database.prepare('PRAGMA user_version').get().user_version;
        if (version === 0)
            this.#database.exec(SCHEMA);
        else if (version !== SCHEMA_VERSION)
            throw new Error(`Unsupported database version ${version}`);

        const live = 'code = ? AND (expires_at IS NULL OR expires_at > ?)';
        this.#statements = {
            // Does nothing when the code is taken.
            create: this.#database.prepare('INSERT INTO shares (code, expires_at, secret_hash, manifest) VALUES (?, ?, ?, ?) ON CONFLICT DO NOTHING'),
            read: this.#database.prepare(`SELECT manifest FROM shares WHERE ${live}`),
            secret: this.#database.prepare(`SELECT secret_hash FROM shares WHERE ${live}`),
            replace: this.#database.prepare('UPDATE shares SET manifest = ? WHERE code = ?'),
            remove: this.#database.prepare('DELETE FROM shares WHERE code = ?'),
            sweep: this.#database.prepare('DELETE FROM shares WHERE code IN (SELECT code FROM shares WHERE expires_at <= ? LIMIT ?)'),
            // Free pages are reused before the file grows, so they do not count.
            usedBytes: this.#database.prepare(`
                SELECT (page_count - freelist_count) * page_size AS bytes
                FROM pragma_page_count, pragma_freelist_count, pragma_page_size`),
            check: this.#database.prepare('SELECT count(*) FROM (SELECT 1 FROM shares LIMIT 1)'),
        };
    }

    usedBytes() {
        return this.#statements.usedBytes.get().bytes;
    }

    #hasRoom(bytes) {
        while (this.usedBytes() + bytes > this.maxBytes) {
            if (this.sweep() === 0)
                return false;
        }
        return true;
    }

    // Stores a server code when there is a `secretHash`, a snapshot otherwise.
    // `{ result: 'ok', expiresAt }` (ms, null for a server code), `{ result: 'taken' }` or `{ result: 'full' }`.
    create(code, body, secretHash = null) {
        if (secretHash === null && !this.#hasRoom(body.byteLength))
            return { result: 'full' };

        const expiresAt = secretHash === null ? Date.now() + LIFETIME_MS : null;
        const { changes } = this.#statements.create.run(code, expiresAt, secretHash, body);
        return changes === 0 ? { result: 'taken' } : { result: 'ok', expiresAt };
    }

    // The manifest bytes, or null when the code is unknown or expired.
    read(code) {
        return this.#statements.read.get(code, Date.now())?.manifest ?? null;
    }

    // 'ok', 'not_found' (unknown or snapshot) or 'forbidden' (wrong secret).
    replace(code, body, secretHash) {
        const stored = this.#statements.secret.get(code, Date.now())?.secret_hash ?? null;
        if (stored === null)
            return 'not_found';
        if (!equalDigests(stored, secretHash))
            return 'forbidden';

        this.#statements.replace.run(body, code);
        return 'ok';
    }

    // 'ok' (deleted, or already gone), 'snapshot' (cannot be deleted) or 'forbidden' (wrong secret).
    remove(code, secretHash) {
        const row = this.#statements.secret.get(code, Date.now());
        if (row === undefined)
            return 'ok';
        if (row.secret_hash === null)
            return 'snapshot';
        if (!equalDigests(row.secret_hash, secretHash))
            return 'forbidden';

        this.#statements.remove.run(code);
        return 'ok';
    }

    // Deletes some expired snapshots and returns how many. Call it until it returns 0.
    sweep() {
        return this.#statements.sweep.run(Date.now(), SWEEP_ROWS).changes;
    }

    // Throws when the database cannot be read.
    check() {
        this.#statements.check.get();
    }

    close() {
        this.#database.close();
    }
}
