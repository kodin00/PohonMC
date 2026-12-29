// SPDX-License-Identifier: GPL-3.0-only

// The programs of the image as child processes: server.mjs, backup.mjs and healthcheck.mjs.

import assert from 'node:assert/strict';
import { spawn, spawnSync } from 'node:child_process';
import { once } from 'node:events';
import { closeSync, copyFileSync, openSync, readFileSync, readdirSync, statSync, writeFileSync } from 'node:fs';
import { connect } from 'node:net';
import { dirname, join } from 'node:path';
import { createInterface } from 'node:readline';
import { Database } from 'node:sqlite';
import { test } from 'node:test';
import { ShareStore, databasePath } from '../store.mjs';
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

// Waits the 8 seconds the service gives requests in progress. Without the cut, Node would wait for the request timeout.
test('a client which never finishes its request does not keep the process running', { timeout: 30000 }, async t => {
    const dataDir = temporaryDirectory(t);
    const { child, lines, port } = await start(t, dataDir);
    const socket = connect(port, '127.0.0.1');
    t.after(() => socket.destroy());
    // The cut may arrive as a reset.
    socket.on('error', () => {});
    const cut = once(socket, 'close');
    socket.write(`POST ${PATH} HTTP/1.1\r\nHost: localhost\r\nContent-Type: application/json\r\nContent-Length: 1000\r\n\r\n{`);
    await new Promise(resolve => setTimeout(resolve, 200));

    assert.deepEqual(await stop(child, 'SIGTERM'), [0, null]);
    await cut;
    assert.match(lines.at(-1), /"message":"Stopped"/);
    assert.deepEqual(storedRows(dataDir), []);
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

// Takes the restore command out of README.md and runs it on a directory instead of the volume.
test('the documented restore refuses a backup which the service cannot use and keeps the database', { skip: process.platform === 'win32' }, async t => {
    const dataDir = temporaryDirectory(t);
    const { child, base } = await start(t, dataDir);
    const kept = await create(base, '?kind=server', { Authorization: `Bearer ${SERVICE_TOKEN}` });
    const file = join(temporaryDirectory(t), 'backup.db');
    assert.equal(await backup(t, dataDir, file), 0);
    await stop(child, 'SIGTERM');

    const [, command] = /sh -c \\\n  '(umask 077 && cat > \/data\/backup-restore\.db[^']*)'/.exec(readFileSync(new URL('README.md', root), 'utf8'));
    assert.ok(readFileSync(new URL('test/smoke-image.sh', root), 'utf8').includes(command), 'smoke-image.sh runs another restore');
    const restore = input => spawnSync('sh', ['-c', command.replaceAll('/data/', `${dataDir}/`)], {
        input, env: { PATH: `${dirname(process.execPath)}:${process.env.PATH}` },
    }).status;

    const whole = readFileSync(file);
    const database = readFileSync(databasePath(dataDir));
    // Nothing, only the start, a page short and a few bytes short.
    for (const length of [0, 50, whole.length / 2, whole.length - 4096, whole.length - 100, whole.length - 1]) {
        assert.notEqual(restore(whole.subarray(0, length)), 0, `restored ${length} of ${whole.length} bytes`);
        assert.deepEqual(readFileSync(databasePath(dataDir)), database);
    }
    // A backup of a newer version of the service, and an intact database of something else.
    for (const change of ['PRAGMA user_version = 2', 'DROP TABLE shares']) {
        const other = join(temporaryDirectory(t), 'other.db');
        copyFileSync(file, other);
        const changed = new Database(other);
        changed.exec(change);
        changed.close();
        assert.notEqual(restore(readFileSync(other)), 0, `restored after ${change}`);
        assert.deepEqual(readFileSync(databasePath(dataDir)), database);
    }
    // A backup is as large as the database, so a refused one must not stay in the volume.
    const refused = await start(t, dataDir);
    assert.deepEqual(readdirSync(dataDir).filter(name => !name.startsWith('share-codes.db')), []);
    await stop(refused.child, 'SIGTERM');

    assert.equal(restore(whole), 0);
    assert.equal(statSync(databasePath(dataDir)).mode & 0o777, 0o600);
    const second = await start(t, dataDir);
    assert.equal(await read(second.base, kept.code), fixture('v2-full'));
    await stop(second.child, 'SIGTERM');
});

test('a backup without a database fails and creates nothing', async t => {
    const dataDir = temporaryDirectory(t);
    const file = join(temporaryDirectory(t), 'backup.db');
    assert.equal(await backup(t, dataDir, file), 1);
    assert.equal(readFileSync(file).length, 0);
    assert.deepEqual(readdirSync(dataDir), []);
});

// A file size limit stands in for a full disk: the write which crosses it comes back short.
function limitedBackup(t, dataDir, output, limit) {
    const child = spawn('prlimit', [`--fsize=${limit}`, process.execPath, 'backup.mjs'], {
        cwd: root, env: { PATH: process.env.PATH, DATA_DIR: dataDir }, stdio: ['ignore', output, 'ignore'],
    });
    t.after(() => child.kill('SIGKILL'));
    return once(child, 'close');
}

// A database with one manifest of 256 KiB.
function filledDirectory(t) {
    const dataDir = temporaryDirectory(t);
    const store = new ShareStore(databasePath(dataDir));
    store.create('PM-0000-0000-0000', Buffer.alloc(256 * 1024, ' '));
    store.close();
    return dataDir;
}

test('a backup which does not fit into its output file fails', { skip: process.platform !== 'linux' }, async t => {
    const dataDir = filledDirectory(t);
    const directory = temporaryDirectory(t);
    const whole = join(directory, 'whole.db');
    assert.equal(await backup(t, dataDir, whole), 0);
    const size = statSync(whole).size;

    // Appending after 1 MiB keeps the limit well above what the copy in the data directory needs.
    const before = 1024 * 1024;
    for (const [missing, expected] of [[0, 0], [100, 1]]) {
        const file = join(directory, `appended-${missing}.db`);
        writeFileSync(file, Buffer.alloc(before));
        const output = openSync(file, 'a');
        const [status] = await limitedBackup(t, dataDir, output, before + size - missing);
        closeSync(output);
        assert.equal(status, expected, `${missing} bytes too small`);
        assert.equal(statSync(file).size, before + size - missing);
    }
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

test('the start log says why the database cannot be opened', async t => {
    const newer = temporaryDirectory(t);
    const database = new Database(databasePath(newer));
    database.exec('PRAGMA user_version = 2');
    database.close();
    await assert.rejects(start(t, newer), /exited with 1: .*Could not open the database.*"reason":"Unsupported database version 2"/);

    const damaged = temporaryDirectory(t);
    writeFileSync(databasePath(damaged), 'this is not a database'.repeat(100));
    await assert.rejects(start(t, damaged), /"reason":"file is not a database"/);

    await assert.rejects(start(t, join(damaged, 'missing')), /"code":"ENOENT".*"reason":"ENOENT: [^"]*missing/);
});

test('whitespace around the service token is ignored', async t => {
    const dataDir = temporaryDirectory(t);
    // What an env file with Windows line endings can leave.
    const { child, base } = await start(t, dataDir, { SHARE_SERVICE_TOKEN: ` ${SERVICE_TOKEN}\r` });
    await create(base, '?kind=server', { Authorization: `Bearer ${SERVICE_TOKEN}` });
    await stop(child, 'SIGTERM');

    const blank = await start(t, dataDir, { SHARE_SERVICE_TOKEN: ' \r\n' });
    assert.match(blank.lines.join('\n'), /"serviceToken":"not set"/);
    await stop(blank.child, 'SIGTERM');
});

test('the health check follows the service', async t => {
    const { child, port } = await start(t, temporaryDirectory(t));
    const check = async () => (await once(run(t, 'healthcheck.mjs', { PORT: String(port) }), 'close'))[0];
    assert.equal(await check(), 0);
    await stop(child, 'SIGTERM');
    assert.equal(await check(), 1);
});
