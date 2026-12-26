// SPDX-License-Identifier: GPL-3.0-only

// server.mjs as a child process.

import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { writeFileSync } from 'node:fs';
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

test('bad settings and an unusable database stop the start', async t => {
    const dataDir = temporaryDirectory(t);
    writeFileSync(databasePath(dataDir), 'this is not a database'.repeat(100));
    for (const env of [{ PORT: 'x' }, { PORT: '70000' }, { SHARE_MAX_STORAGE_MB: '0' }, { SHARE_MAX_STORAGE_MB: '1.5' }, {}])
        await assert.rejects(start(t, dataDir, env), /exited with 1/);
});
