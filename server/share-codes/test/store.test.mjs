// SPDX-License-Identifier: GPL-3.0-only

import assert from 'node:assert/strict';
import { Database } from 'node:sqlite';
import { test } from 'node:test';
import { LIFETIME_MS, ShareStore, databasePath } from '../store.mjs';
import { storedRows, temporaryDirectory, testContext } from './helpers.mjs';

const MIB = 1024 * 1024;
const A = 'PM-AAAA-AAAA-AAAA';
const B = 'PM-BBBB-BBBB-BBBB';

function bytes(size, fill) {
    return new Uint8Array(size).fill(fill);
}

function code(number) {
    return `PM-0000-0000-${String(number).padStart(4, '0')}`;
}

function advance(t, ms) {
    t.mock.timers.enable({ apis: ['Date'], now: Date.now() + ms });
}

function sweepAll(store) {
    let total = 0;
    for (let deleted; (deleted = store.sweep()) > 0;)
        total += deleted;
    return total;
}

test('the largest manifest comes back byte for byte', t => {
    const { store } = testContext(t);
    const body = Uint8Array.from({ length: 4 * MIB }, (_, i) => i % 251);
    assert.deepEqual(store.create(A, body, 'hash'), { result: 'ok', expiresAt: null });
    assert.deepEqual(store.read(A), body);
});

test('codes survive closing and reopening the database', t => {
    const path = databasePath(temporaryDirectory(t));
    let store = new ShareStore(path);
    const { expiresAt } = store.create(A, bytes(10, 1));
    store.create(B, bytes(MIB, 2), 'hash');
    store.close();

    store = new ShareStore(path);
    t.after(() => store.close());
    assert.deepEqual(store.read(A), bytes(10, 1));
    assert.deepEqual(store.read(B), bytes(MIB, 2));
    assert.equal(store.replace(B, bytes(5, 3), 'other'), 'forbidden');
    assert.equal(store.replace(B, bytes(5, 3), 'hash'), 'ok');
    assert.ok(expiresAt > Date.now());
});

test('a database of another version is refused and left alone', t => {
    const path = databasePath(temporaryDirectory(t));
    new ShareStore(path).close();
    const database = new Database(path);
    database.exec('PRAGMA user_version = 2');
    database.close();
    assert.throws(() => new ShareStore(path), /version 2/);
});

test('create never overwrites a taken code', t => {
    const { store, dataDir } = testContext(t);
    store.create(A, bytes(10, 1));
    store.create(B, bytes(10, 2), 'hash');
    const before = storedRows(dataDir);
    for (const taken of [A, B]) {
        assert.deepEqual(store.create(taken, bytes(10, 3)), { result: 'taken' });
        assert.deepEqual(store.create(taken, bytes(10, 3), 'hash2'), { result: 'taken' });
    }
    assert.deepEqual(storedRows(dataDir), before);
});

test('two connections cannot both create the same code', t => {
    const { store, dataDir } = testContext(t);
    const other = new ShareStore(databasePath(dataDir));
    t.after(() => other.close());
    assert.equal(other.create(A, bytes(10, 1)).result, 'ok');
    assert.equal(store.create(A, bytes(10, 2)).result, 'taken');
    assert.deepEqual(store.read(A), bytes(10, 1));
});

test('a snapshot lives for exactly seven days, swept or not', t => {
    const { store, dataDir } = testContext(t);
    t.mock.timers.enable({ apis: ['Date'], now: 1_000_000 });
    assert.deepEqual(store.create(A, bytes(10, 1)), { result: 'ok', expiresAt: 1_000_000 + LIFETIME_MS });

    t.mock.timers.setTime(1_000_000 + LIFETIME_MS - 1);
    assert.deepEqual(store.read(A), bytes(10, 1));
    assert.equal(store.sweep(), 0);

    t.mock.timers.setTime(1_000_000 + LIFETIME_MS);
    assert.equal(store.read(A), null);
    assert.equal(store.replace(A, bytes(10, 2), 'hash'), 'not_found');
    assert.equal(store.remove(A, 'hash'), 'ok');
    assert.equal(storedRows(dataDir).length, 1);

    assert.equal(store.sweep(), 1);
    assert.deepEqual(storedRows(dataDir), []);
    assert.equal(store.create(A, bytes(10, 3)).result, 'ok');
});

test('the sweep deletes every expired snapshot and nothing else', t => {
    const { store, dataDir } = testContext(t);
    for (let number = 0; number < 60; ++number)
        store.create(code(number), bytes(10, 1));
    store.create(A, bytes(10, 2), 'hash');
    advance(t, LIFETIME_MS + 1);
    store.create(B, bytes(10, 3));

    assert.equal(sweepAll(store), 60);
    assert.deepEqual(storedRows(dataDir).map(row => row.code), [A, B]);
});

test('replace and remove need the secret of that server code', t => {
    const { store } = testContext(t);
    store.create(A, bytes(3 * MIB, 1), 'hash');
    for (const wrong of ['other', '', undefined, null]) {
        assert.equal(store.replace(A, bytes(10, 2), wrong), 'forbidden');
        assert.equal(store.remove(A, wrong), 'forbidden');
    }
    assert.deepEqual(store.read(A), bytes(3 * MIB, 1));

    assert.equal(store.replace(A, bytes(10, 2), 'hash'), 'ok');
    assert.deepEqual(store.read(A), bytes(10, 2));
    assert.equal(store.remove(A, 'hash'), 'ok');
    assert.equal(store.read(A), null);
    assert.equal(store.remove(A, 'hash'), 'ok');
    assert.equal(store.replace(A, bytes(10, 2), 'hash'), 'not_found');
    assert.equal(store.create(A, bytes(10, 3), 'hash2').result, 'ok');
});

test('replace and remove never touch a snapshot', t => {
    const { store } = testContext(t);
    store.create(A, bytes(10, 1));
    for (const hash of ['hash', '', undefined, null]) {
        assert.equal(store.replace(A, bytes(10, 2), hash), 'not_found');
        assert.equal(store.remove(A, hash), 'snapshot');
    }
    assert.deepEqual(store.read(A), bytes(10, 1));
});

test('the storage limit stops snapshots, not server codes, and never goes over', t => {
    const { store } = testContext(t, { maxBytes: 5 * MIB });
    let created = 0;
    while (store.create(code(created), bytes(MIB, 1)).result === 'ok')
        ++created;
    assert.equal(created, 4);
    assert.ok(store.usedBytes() <= 5 * MIB);
    assert.deepEqual(store.create(A, bytes(MIB, 1)), { result: 'full' });

    assert.equal(store.create(A, bytes(2 * MIB, 2), 'hash').result, 'ok');
    assert.equal(store.replace(A, bytes(3 * MIB, 3), 'hash'), 'ok');
    assert.ok(store.usedBytes() > 5 * MIB);
    assert.deepEqual(store.create(B, bytes(10, 1)), { result: 'full' });
    assert.deepEqual(store.read(code(0)), bytes(MIB, 1));

    assert.equal(store.remove(A, 'hash'), 'ok');
    assert.equal(store.create(B, bytes(10, 1)).result, 'ok');
});

test('a full store makes room by dropping expired snapshots, and the file does not grow', t => {
    const { store, dataDir } = testContext(t, { maxBytes: 5 * MIB });
    const fill = first => {
        let number = first;
        while (store.create(code(number), bytes(MIB, 1)).result === 'ok')
            ++number;
        return number - first;
    };
    const pages = () => {
        const database = new Database(databasePath(dataDir), { readOnly: true });
        const { page_count: count } = database.prepare('PRAGMA page_count').get();
        database.close();
        return count;
    };

    const created = fill(0);
    const before = pages();
    advance(t, LIFETIME_MS + 1);
    assert.equal(fill(100), created);
    assert.ok(pages() <= before + 2, `${before} pages became ${pages()}`);
});

test('check throws once the database is closed', t => {
    const store = new ShareStore(databasePath(temporaryDirectory(t)));
    store.check();
    store.close();
    assert.throws(() => store.check());
});
