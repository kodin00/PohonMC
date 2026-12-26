// SPDX-License-Identifier: GPL-3.0-only

import assert from 'node:assert/strict';
import { once } from 'node:events';
import { request } from 'node:http';
import { connect } from 'node:net';
import { test } from 'node:test';
import { setTimeout as delay } from 'node:timers/promises';
import { createShareServer } from '../http.mjs';
import { MemoryBudget, RateLimiter } from '../limiter.mjs';
import { SERVICE_TOKEN, fixture, silenceLog, storedRows, testContext } from './helpers.mjs';

const PATH = '/api/v1/share-codes';
const UNKNOWN = `${PATH}/PM-0000-0000-0000`;
const MIB = 1024 * 1024;
const bearer = { Authorization: `Bearer ${SERVICE_TOKEN}` };

async function listen(t, context) {
    const server = createShareServer(context);
    server.listen(0, '127.0.0.1');
    await once(server, 'listening');
    t.after(() => {
        server.closeAllConnections();
        server.close();
    });
    return { server, port: server.address().port };
}

function send(port, method, path, { headers = {}, body } = {}) {
    return fetch(`http://127.0.0.1:${port}${path}`, {
        method,
        body,
        headers: { ...(body === undefined ? {} : { 'Content-Type': 'application/json' }), ...headers },
    });
}

// Sends raw bytes and returns everything the server says until it closes the connection.
async function raw(port, text) {
    const socket = connect(port, '127.0.0.1');
    let answer = '';
    socket.setEncoding('latin1').on('data', data => { answer += data; }).on('error', () => {});
    socket.write(text);
    await once(socket, 'close');
    return answer;
}

test('every route over a real socket', async t => {
    const { port } = await listen(t, testContext(t));

    const root = await send(port, 'GET', '/');
    assert.equal(root.status, 200);
    assert.deepEqual(await root.json(), { service: 'PohonMC Share Codes' });
    assert.equal((await send(port, 'GET', '/healthz')).status, 200);

    const created = await send(port, 'POST', PATH, { body: fixture('v2-full') });
    assert.equal(created.status, 201);
    const snapshot = await created.json();
    assert.equal(created.headers.get('Location'), `${PATH}/${snapshot.code}`);
    const got = await send(port, 'GET', `${PATH}/${snapshot.code.toLowerCase()}?x=1`);
    assert.equal(got.status, 200);
    assert.equal(got.headers.get('Content-Type'), 'application/json');
    assert.equal(got.headers.get('Cache-Control'), 'no-store');
    assert.equal(got.headers.get('X-Content-Type-Options'), 'nosniff');
    assert.equal(got.headers.get('Content-Length'), String(Buffer.byteLength(fixture('v2-full'))));
    assert.equal(await got.text(), fixture('v2-full'));

    const refused = await send(port, 'POST', `${PATH}?kind=server`, { body: fixture('v2-full') });
    assert.equal(refused.status, 401);
    assert.equal(refused.headers.get('WWW-Authenticate'), 'Bearer');
    const server = await (await send(port, 'POST', `${PATH}?kind=server`, { headers: bearer, body: fixture('v2-full') })).json();
    const headers = { ...bearer, 'X-Share-Write-Secret': server.writeSecret };
    const replaced = await send(port, 'PUT', `${PATH}/${server.code}`, { headers, body: fixture('v1-basic') });
    assert.equal(replaced.status, 200);
    assert.deepEqual(await replaced.json(), { code: server.code, expiresAt: null });
    assert.equal(await (await send(port, 'GET', `${PATH}/${server.code}`)).text(), fixture('v1-basic'));

    const deleted = await send(port, 'DELETE', `${PATH}/${server.code}`, { headers });
    assert.equal(deleted.status, 204);
    assert.equal(await deleted.text(), '');
    assert.equal((await send(port, 'GET', `${PATH}/${server.code}`)).status, 404);
});

test('HEAD, 404 and 405', async t => {
    const { port } = await listen(t, testContext(t));
    for (const [method, path, status, allow] of [
        ['HEAD', '/', 404, null],
        ['HEAD', PATH, 405, 'POST'],
        ['HEAD', UNKNOWN, 405, 'GET, PUT, DELETE'],
        ['OPTIONS', UNKNOWN, 405, 'GET, PUT, DELETE'],
        ['POST', UNKNOWN, 405, 'GET, PUT, DELETE'],
        ['GET', PATH, 405, 'POST'],
        ['GET', `/${PATH}`, 404, null],
        ['GET', '/favicon.ico', 404, null],
        ['POST', '/healthz', 404, null],
    ]) {
        const response = await send(port, method, path);
        assert.equal(response.status, status, `${method} ${path}`);
        assert.equal(response.headers.get('Allow'), allow, `${method} ${path}`);
        assert.equal((await response.text()).length > 0, method !== 'HEAD');
    }
    // fetch refuses to send TRACE.
    assert.match(await raw(port, `TRACE ${UNKNOWN} HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n`), /^HTTP\/1\.1 405 /);
});

test('body checks: 400, 413, 415, 422', async t => {
    const context = testContext(t);
    const { port } = await listen(t, context);
    const status = async options => (await send(port, 'POST', PATH, options)).status;
    assert.equal(await status({ headers: { 'Content-Type': 'application/json' } }), 400);
    assert.equal(await status({ body: '{nope' }), 400);
    assert.equal(await status({ body: fixture('v1-basic'), headers: { 'Content-Type': 'text/plain' } }), 415);
    assert.equal(await status({ body: fixture('invalid-host') }), 422);
    assert.equal(await status({ body: ' '.repeat(4 * MIB + 1) }), 413);
    assert.deepEqual(storedRows(context.dataDir), []);

    const largest = fixture('v1-basic').padEnd(4 * MIB);
    const created = await send(port, 'POST', PATH, { body: largest });
    assert.equal(created.status, 201);
    assert.equal(await (await send(port, 'GET', `${PATH}/${(await created.json()).code}`)).text(), largest);
});

test('an endless chunked body gets 413 right after 4 MiB, then the connection goes', async t => {
    const context = testContext(t);
    const { port } = await listen(t, context);
    const outgoing = request({ port, host: '127.0.0.1', method: 'POST', path: PATH, headers: { 'Content-Type': 'application/json' } });
    let done = false;
    t.after(() => { done = true; });
    // Not once(): the connection may also end with an error, because the client is still writing.
    const closed = new Promise(resolve => outgoing.on('close', resolve));
    outgoing.on('close', () => { done = true; }).on('error', () => {});
    const chunk = Buffer.alloc(64 * 1024, ' ');
    let sent = 0;
    const pump = (async () => {
        while (!done) {
            outgoing.write(chunk);
            sent += chunk.length;
            await delay(sent > 5 * MIB ? 20 : 0);
        }
    })();

    const [response] = await once(outgoing, 'response');
    assert.equal(response.statusCode, 413);
    assert.ok(sent > 4 * MIB && sent < 16 * MIB, `sent ${sent}`);
    response.resume();
    await closed;
    await pump;
    assert.equal((await send(port, 'GET', '/healthz')).status, 200);
    assert.deepEqual(storedRows(context.dataDir), []);
});

test('a client that goes away in the middle of a body changes nothing', async t => {
    const context = testContext(t);
    const logged = silenceLog(t);
    const { server, port } = await listen(t, context);
    for (const rest of [
        'Content-Type: application/json\r\nContent-Length: 1000\r\n\r\n{"formatVersion"',
        'Content-Type: application/json\r\nTransfer-Encoding: chunked\r\n\r\n10\r\n{"formatVersion"\r\n',
        // Answered with 415 while the body is still coming.
        'Content-Type: text/plain\r\nContent-Length: 1000\r\n\r\nx',
    ]) {
        const socket = connect(port, '127.0.0.1');
        const [[incoming]] = await Promise.all([
            once(server, 'request'),
            new Promise(resolve => socket.write(`POST ${PATH} HTTP/1.1\r\nHost: x\r\n${rest}`, resolve)),
        ]);
        // Not once(): it would handle the error event, which must be harmless without a listener.
        const closed = new Promise(resolve => incoming.on('close', resolve));
        socket.resetAndDestroy();
        await closed;
    }
    assert.equal((await send(port, 'GET', '/healthz')).status, 200);
    assert.deepEqual(storedRows(context.dataDir), []);
    assert.equal(logged.callCount(), 0);
});

test('malformed requests get 400 and the server goes on', async t => {
    const { port } = await listen(t, testContext(t));
    for (const text of [
        'GARBAGE\r\n\r\n',
        'GET / HTTP/1.1\r\n\r\n',
        'GET http://[bad/ HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n',
        'OPTIONS * HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n',
        `POST ${PATH} HTTP/1.1\r\nHost: x\r\nContent-Length: 5\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n`,
        `POST ${PATH} HTTP/1.1\r\nHost: x\r\nContent-Type: application/json\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n`,
    ])
        assert.match(await raw(port, text), /^HTTP\/1\.1 400 /, text);
    assert.match(await raw(port, `GET / HTTP/1.1\r\nHost: x\r\nX: ${'a'.repeat(20000)}\r\n\r\n`), /^HTTP\/1\.1 431 /);
    assert.equal((await send(port, 'GET', '/healthz')).status, 200);
});

test('only X-Real-IP decides whose rate limit counts', async t => {
    const context = testContext(t);
    context.limiter = new RateLimiter({ limit: 2 });
    const { port } = await listen(t, context);
    const status = async headers => (await send(port, 'GET', UNKNOWN, { headers })).status;

    assert.equal(await status({ 'X-Real-IP': '192.0.2.1' }), 404);
    assert.equal(await status({ 'X-Real-IP': '192.0.2.1' }), 404);
    const limited = await send(port, 'GET', UNKNOWN, {
        headers: { 'X-Real-IP': '192.0.2.1', 'CF-Connecting-IP': '192.0.2.50', 'X-Forwarded-For': '192.0.2.51' },
    });
    assert.equal(limited.status, 429);
    assert.equal(limited.headers.get('Retry-After'), '60');
    assert.equal(await status({ 'X-Real-IP': '192.0.2.2' }), 404);
    assert.equal(await status({ 'X-Real-IP': '192.0.2.1', ...bearer }), 404);

    assert.equal(await status({ 'X-Real-IP': '2001:db8::1' }), 404);
    assert.equal(await status({ 'X-Real-IP': '2001:db8::2' }), 404);
    assert.equal(await status({ 'X-Real-IP': '2001:db8::3' }), 429);
    assert.equal(await status({ 'X-Real-IP': '2001:db8:0:1::3' }), 404);

    // Without the header everyone shares one bucket.
    assert.equal(await status({ 'CF-Connecting-IP': '192.0.2.60' }), 404);
    assert.equal(await status({ 'X-Forwarded-For': '192.0.2.61' }), 404);
    assert.equal(await status({}), 429);

    for (let request = 0; request < 5; ++request)
        assert.equal((await send(port, 'GET', '/healthz')).status, 200);
});

test('full storage is 503 for snapshots only', async t => {
    const context = testContext(t, { maxBytes: 1 });
    const { port } = await listen(t, context);
    assert.equal((await send(port, 'POST', PATH, { body: fixture('v1-basic') })).status, 503);
    assert.equal((await send(port, 'POST', `${PATH}?kind=server`, { headers: bearer, body: fixture('v1-basic') })).status, 201);
});

test('healthz is 503 when the database is gone', async t => {
    const context = testContext(t);
    silenceLog(t);
    const { port } = await listen(t, context);
    context.store = { check: () => { throw new Error('gone'); } };
    assert.equal((await send(port, 'GET', '/healthz')).status, 503);
});

test('parallel uploads get distinct codes', async t => {
    const context = testContext(t);
    const { port } = await listen(t, context);
    const codes = await Promise.all(Array.from({ length: 40 }, async () =>
        (await (await send(port, 'POST', PATH, { body: fixture('v1-basic') })).json()).code));
    assert.equal(new Set(codes).size, 40);
    assert.equal(storedRows(context.dataDir).length, 40);
});

test('slow clients are cut off', async t => {
    const { server } = await listen(t, testContext(t));
    assert.equal(server.headersTimeout, 10000);
    assert.equal(server.requestTimeout, 60000);
    assert.equal(server.timeout, 60000);
    assert.ok(server.maxConnections > 0);
});

// Resolves once `check` holds.
async function until(check) {
    for (let attempt = 0; !check(); ++attempt) {
        assert.ok(attempt < 500, 'timed out');
        await delay(10);
    }
}

test('unfinished uploads of one client cannot use up the memory', async t => {
    const context = testContext(t);
    const { port } = await listen(t, context);
    const sockets = [];
    t.after(() => sockets.forEach(socket => socket.destroy()));
    const part = Buffer.alloc(3 * MIB, ' ');
    for (let index = 0; index < 8; ++index) {
        const socket = connect(port, '127.0.0.1').on('error', () => {});
        sockets.push(socket);
        socket.write(`POST ${PATH} HTTP/1.1\r\nHost: x\r\nX-Real-IP: 192.0.2.1\r\nContent-Type: application/json\r\nContent-Length: ${4 * MIB}\r\n\r\n`);
        socket.write(part);
    }
    await until(() => context.uploads.used > 5 * MIB);
    assert.ok(context.uploads.used <= 8 * MIB);

    const body = fixture('v2-full');
    const other = await send(port, 'POST', PATH, { headers: { 'X-Real-IP': '192.0.2.2' }, body });
    assert.equal(other.status, 201);
    assert.ok(context.uploads.used <= 8 * MIB);

    sockets.forEach(socket => socket.destroy());
    await until(() => context.uploads.used === 0);
    assert.equal((await send(port, 'POST', PATH, { headers: { 'X-Real-IP': '192.0.2.1' }, body })).status, 201);
});

test('answers nobody reads cannot use up the memory', async t => {
    const context = testContext(t);
    const { port } = await listen(t, context);
    const code = 'PM-0000-0000-0001';
    context.store.create(code, Buffer.alloc(4 * MIB, ' '));
    const sockets = [];
    t.after(() => sockets.forEach(socket => socket.destroy()));
    for (let index = 0; index < 2; ++index) {
        const socket = connect(port, '127.0.0.1').on('error', () => {});
        socket.pause();
        socket.write(`GET ${PATH}/${code} HTTP/1.1\r\nHost: x\r\nX-Real-IP: 192.0.2.1\r\n\r\n`);
        sockets.push(socket);
    }
    await until(() => context.downloads.used >= 8 * MIB);

    const refused = await send(port, 'GET', `${PATH}/${code}`, { headers: { 'X-Real-IP': '192.0.2.1' } });
    assert.equal(refused.status, 503);
    assert.equal(refused.headers.get('Retry-After'), '60');
    const other = await send(port, 'GET', `${PATH}/${code}`, { headers: { 'X-Real-IP': '192.0.2.2' } });
    assert.equal(other.status, 200);
    assert.equal((await other.arrayBuffer()).byteLength, 4 * MIB);

    sockets.forEach(socket => socket.destroy());
    await until(() => context.downloads.used === 0);
});

test('with both budgets used up, small requests and token requests still work', async t => {
    const context = testContext(t);
    const { port } = await listen(t, context);
    context.uploads = new MemoryBudget({ total: 0 });
    context.downloads = new MemoryBudget({ total: 0 });
    const large = fixture('v2-full').replace('{', `{${' '.repeat(MIB)}`);

    const small = await send(port, 'POST', PATH, { body: fixture('v2-full') });
    assert.equal(small.status, 201);
    assert.equal((await send(port, 'GET', `${PATH}/${(await small.json()).code}`)).status, 200);
    assert.equal((await send(port, 'GET', '/healthz')).status, 200);

    assert.equal((await send(port, 'POST', PATH, { body: large })).status, 503);
    assert.equal(storedRows(context.dataDir).length, 1);
    const server = await send(port, 'POST', `${PATH}?kind=server`, { headers: bearer, body: large });
    assert.equal(server.status, 201);
    assert.ok((await server.json()).writeSecret);
});
