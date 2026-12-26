// SPDX-License-Identifier: GPL-3.0-only

// The programs of the image as child processes: server.mjs, backup.mjs and healthcheck.mjs.

import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { closeSync, copyFileSync, openSync, readFileSync, readdirSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { createInterface } from 'node:readline';
import { test } from 'node:test';
import { databasePath } from '../store.mjs';
import { SERVICE_TOKEN, fixture, storedRows, temporaryDirectory } from './helpers.mjs';

const root = new URL('..', import.meta.url);
const PATH = '/api/v1/share-codes';

function run(t, script, env, stdio = ['ignore', 'pipe', 'pipe']) {
    const child = spawn(process.execPath, [script], { cwd: root, env: { PATH: process.env.PATH, ...env }, stdio });
    t.after(() => child.kill('SIGKILL'));
    return child;
}

async function start(t, dataDir, env = {}) {
    const child = run(t, 'server.mjs', { DATA_DIR: dataDir, PORT: '0', SHARE_SERVICE_TOKEN: SERVICE_TOKEN, ...env });
    const lines = [];
    const port = await new Promise((resolve, reject) => {
        createInterface({ input: child.stdout }).on('line', line => {
            lines.push(line);
            const entry = JSON.parse(line);
            if (entry.message === 'Listening')
                resolve(entry.port);
        });
        child.once('exit', status => reject(new Error(`exited with ${status}: ${lines}`)));
    });
    return { child, lines, port, base: `http://127.0.0.1:${port}` };
}

async function create(base, query = '', headers = {}) {
    const response = await fetch(`${base}${PATH}${query}`, {
        method: 'POST', body: fixture('v2-full'), headers: { 'Content-Type': 'application/json', 'X-Real-IP': '192.0.2.77', ...headers },
    });
    assert.equal(response.status, 201);
    return response.json();
}

async function read(base, code) {
    const response = await fetch(`${base}${PATH}/${code}`);
    return response.status === 200 ? response.text() : response.status;
}

async function stop(child, signal) {
    child.kill(signal);
    return once(child, 'close');
}

async function backup(t, dataDir, file) {
    const output = openSync(file, 'w');
    const [status] = await once(run(t, 'backup.mjs', { DATA_DIR: dataDir }, ['ignore', output, 'pipe']), 'close');
    closeSync(output);
    return status;
}

test('codes survive SIGTERM, SIGINT and SIGKILL, and nothing private is logged', async t => {
    const dataDir = temporaryDirectory(t);
    const secrets = [SERVICE_TOKEN, '192.0.2.77', 'sha512', 'My Server'];
    const codes = [];
    for (const [signal, expected] of [['SIGTERM', [0, null]], ['SIGINT', [0, null]], ['SIGKILL', [null, 'SIGKILL']], ['SIGTERM', [0, null]]]) {
        const { child, lines, base } = await start(t, dataDir);
        for (const code of codes)
            assert.equal(await read(base, code), fixture('v2-full'));

        const snapshot = await create(base);
        const server = await create(base, '?kind=server', { Authorization: `Bearer ${SERVICE_TOKEN}` });
        codes.push(snapshot.code, server.code);
        secrets.push(snapshot.code, server.code, server.writeSecret);
        assert.deepEqual(await stop(child, signal), expected);
        for (const secret of secrets)
            assert.ok(!lines.join('\n').includes(secret));
    }
    assert.equal(storedRows(dataDir).length, codes.length);
});

test('a request in progress is finished before the process stops', async t => {
    const dataDir = temporaryDirectory(t);
    const { child, base } = await start(t, dataDir);
    let finish;
    const body = new ReadableStream({
        start(controller) {
            controller.enqueue(new TextEncoder().encode(fixture('v1-basic').slice(0, 50)));
            finish = () => {
                controller.enqueue(new TextEncoder().encode(fixture('v1-basic').slice(50)));
                controller.close();
            };
        },
    });
    const pending = fetch(`${base}${PATH}`, { method: 'POST', body, duplex: 'half', headers: { 'Content-Type': 'application/json' } });
    await new Promise(resolve => setTimeout(resolve, 200));
    const closed = stop(child, 'SIGTERM');
    await new Promise(resolve => setTimeout(resolve, 200));
    finish();
    const response = await pending;
    assert.equal(response.status, 201);
    assert.equal(response.headers.get('Connection'), 'close');
    assert.deepEqual(await closed, [0, null]);
    assert.equal(storedRows(dataDir).length, 1);
});

test('backup while the service writes, then restore', async t => {
    const dataDir = temporaryDirectory(t);
    const { child, base } = await start(t, dataDir);
    const before = await create(base, '?kind=server', { Authorization: `Bearer ${SERVICE_TOKEN}` });

    const file = join(temporaryDirectory(t), 'backup.db');
    let running = true;
    const writes = (async () => {
        const headers = { 'Content-Type': 'application/json', Authorization: `Bearer ${SERVICE_TOKEN}` };
        while (running)
            assert.equal((await fetch(`${base}${PATH}`, { method: 'POST', body: fixture('v1-basic'), headers })).status, 201);
    })();
    assert.equal(await backup(t, dataDir, file), 0);
    running = false;
    await writes;
    const later = await create(base);
    assert.deepEqual(readdirSync(dataDir).filter(name => name.startsWith('backup-')), []);
    await stop(child, 'SIGTERM');

    const restored = temporaryDirectory(t);
    copyFileSync(file, databasePath(restored));
    const second = await start(t, restored);
    assert.equal(await read(second.base, before.code), fixture('v2-full'));
    assert.equal(await read(second.base, later.code), 404);
    const deleted = await fetch(`${second.base}${PATH}/${before.code}`, {
        method: 'DELETE', headers: { Authorization: `Bearer ${SERVICE_TOKEN}`, 'X-Share-Write-Secret': before.writeSecret },
    });
    assert.equal(deleted.status, 204);
    await stop(second.child, 'SIGTERM');
});

test('a backup without a database fails and creates nothing', async t => {
    const dataDir = temporaryDirectory(t);
    const file = join(temporaryDirectory(t), 'backup.db');
    assert.equal(await backup(t, dataDir, file), 1);
    assert.equal(readFileSync(file).length, 0);
    assert.deepEqual(readdirSync(dataDir), []);
});

test('startup deletes the leftovers of an interrupted backup', async t => {
    const dataDir = temporaryDirectory(t);
    writeFileSync(join(dataDir, 'backup-old.db'), 'x');
    const { child } = await start(t, dataDir);
    assert.ok(!readdirSync(dataDir).includes('backup-old.db'));
    await stop(child, 'SIGTERM');
});

test('bad settings and an unusable database stop the start', async t => {
    const dataDir = temporaryDirectory(t);
    writeFileSync(databasePath(dataDir), 'this is not a database'.repeat(100));
    for (const env of [{ PORT: 'x' }, { PORT: '70000' }, { SHARE_MAX_STORAGE_MB: '0' }, { SHARE_MAX_STORAGE_MB: '1.5' }, {}])
        await assert.rejects(start(t, dataDir, env), /exited with 1/);
});

test('the health check follows the service', async t => {
    const { child, port } = await start(t, temporaryDirectory(t));
    const check = async () => (await once(run(t, 'healthcheck.mjs', { PORT: String(port) }), 'close'))[0];
    assert.equal(await check(), 0);
    await stop(child, 'SIGTERM');
    assert.equal(await check(), 1);
});
