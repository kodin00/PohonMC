// SPDX-License-Identifier: GPL-3.0-only

import { mkdtempSync, readFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { Database } from 'node:sqlite';
import { createLimits } from '../limiter.mjs';
import { ShareStore, databasePath } from '../store.mjs';

export const SERVICE_TOKEN = 'test-service-token';
export const DAY_MS = 24 * 60 * 60 * 1000;

export function temporaryDirectory(t) {
    const directory = mkdtempSync(join(tmpdir(), 'share-codes-test-'));
    t.after(() => rmSync(directory, { recursive: true, force: true }));
    return directory;
}

// Every stored row, read through a second connection.
export function storedRows(dataDir) {
    const database = new Database(databasePath(dataDir), { readOnly: true });
    try {
        return database.prepare('SELECT * FROM shares ORDER BY rowid').all();
    } finally {
        database.close();
    }
}

// The context of handleRequest: a real database, a rate limiter that only counts, and the other limits as they are.
export function testContext(t, { token = SERVICE_TOKEN, limited = false, maxBytes } = {}) {
    const dataDir = temporaryDirectory(t);
    const store = new ShareStore(databasePath(dataDir), { maxBytes });
    t.after(() => store.close());
    const context = {
        ...createLimits(),
        dataDir,
        store,
        serviceToken: token,
        limitCalls: [],
        limiter: {
            allow(key) {
                context.limitCalls.push(key);
                return !limited;
            },
        },
    };
    return context;
}

export function silenceLog(t) {
    return t.mock.method(console, 'log', () => {}).mock;
}

export function fixture(name) {
    return readFileSync(new URL(`../fixtures/${name}.json`, import.meta.url), 'utf8');
}
