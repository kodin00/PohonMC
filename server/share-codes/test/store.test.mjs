// SPDX-License-Identifier: GPL-3.0-only

import assert from 'node:assert/strict';
import { test } from 'node:test';
import { LIFETIME_MS, ShareStore } from '../store.mjs';
import { FakeStorage } from './fake-env.mjs';

const MIB = 1024 * 1024;

function bytes(size, fill) {
    return new Uint8Array(size).fill(fill);
}

function chunkKeys(storage) {
    return [...storage.data.keys()].filter(key => key.startsWith('manifest:')).sort();
}

test('chunked storage round trip', async () => {
    const store = new ShareStore(new FakeStorage());
    const body = Uint8Array.from({ length: 3 * MIB + 17 }, (_, i) => i % 251);
    assert.equal(await store.create(body, 'server', 'hash'), null);
    assert.deepEqual(await store.read(), body);
});

test('a PUT with a smaller body deletes the stale chunks', async () => {
    const storage = new FakeStorage();
    const store = new ShareStore(storage);
    await store.create(bytes(4 * MIB, 1), 'server', 'hash');
    assert.deepEqual(chunkKeys(storage), ['manifest:0', 'manifest:1', 'manifest:2', 'manifest:3']);

    assert.equal(await store.replace(bytes(MIB + 5, 2), 'hash'), 'ok');
    assert.deepEqual(chunkKeys(storage), ['manifest:0', 'manifest:1']);
    assert.deepEqual(await store.read(), bytes(MIB + 5, 2));

    assert.equal(await store.replace(bytes(10, 3), 'hash'), 'ok');
    assert.deepEqual(chunkKeys(storage), ['manifest:0']);
    assert.deepEqual(await store.read(), bytes(10, 3));
});

test('a wrong secret changes nothing', async () => {
    const storage = new FakeStorage();
    const store = new ShareStore(storage);
    await store.create(bytes(10, 1), 'server', 'hash');
    assert.equal(await store.replace(bytes(10, 2), 'other'), 'forbidden');
    assert.equal(await store.remove('other'), 'forbidden');
    assert.deepEqual(await store.read(), bytes(10, 1));
});

test('create refuses a taken code, snapshots expire and are cleaned up by the alarm', async () => {
    const storage = new FakeStorage();
    const store = new ShareStore(storage);
    const before = Date.now();
    const expiresAt = await store.create(bytes(10, 1), 'snapshot', null);
    assert.ok(expiresAt >= before + LIFETIME_MS);
    assert.equal(storage.alarm, expiresAt);
    assert.equal(await store.create(bytes(10, 2), 'server', 'hash'), undefined);
    assert.deepEqual(await store.read(), bytes(10, 1));

    await store.alarm();
    assert.deepEqual(await store.read(), bytes(10, 1));
    storage.data.set('expiresAt', Date.now() - 1);
    assert.equal(await store.read(), null);
    await store.alarm();
    assert.equal(storage.data.size, 0);
});

test('an early alarm reschedules itself', async () => {
    const storage = new FakeStorage();
    const store = new ShareStore(storage);
    const expiresAt = await store.create(bytes(10, 1), 'snapshot', null);
    storage.alarm = null;
    await store.alarm();
    assert.equal(storage.alarm, expiresAt);
});

test('the alarm never touches a server code', async () => {
    const storage = new FakeStorage();
    const store = new ShareStore(storage);
    await store.create(bytes(10, 1), 'server', 'hash');
    await store.alarm();
    assert.deepEqual(await store.read(), bytes(10, 1));
});

test('a server code can be recreated after deletion', async () => {
    const store = new ShareStore(new FakeStorage());
    await store.create(bytes(10, 1), 'server', 'hash');
    assert.equal(await store.remove('hash'), 'ok');
    assert.equal(await store.read(), null);
    assert.equal(await store.create(bytes(10, 2), 'server', 'hash2'), null);
});
