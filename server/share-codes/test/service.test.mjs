// SPDX-License-Identifier: GPL-3.0-only

import assert from 'node:assert/strict';
import { test } from 'node:test';
import { digest } from '../secrets.mjs';
import { handleRequest } from '../service.mjs';
import { SERVICE_TOKEN, fakeEnv, fixture } from './fake-env.mjs';

const BASE = 'https://share.example.test/api/v1/share-codes';
const CODE_PATTERN = /^PM(-[0-9A-HJKMNP-TV-Z]{4}){3}$/;
const bearer = { Authorization: `Bearer ${SERVICE_TOKEN}` };

function send(env, method, path = '', { headers = {}, body, json = true } = {}) {
    const init = { method, headers: { ...(json && body !== undefined ? { 'Content-Type': 'application/json' } : {}), ...headers } };
    if (body !== undefined)
        init.body = body;
    return handleRequest(new Request(`${BASE}${path}`, init), env);
}

async function createServer(env, body = fixture('v2-full')) {
    const response = await send(env, 'POST', '?kind=server', { headers: bearer, body });
    assert.equal(response.status, 201);
    return response.json();
}

function put(env, code, secret, body = fixture('v1-basic'), headers = bearer) {
    return send(env, 'PUT', `/${code}`, { headers: { ...headers, ...(secret === undefined ? {} : { 'X-Share-Write-Secret': secret }) }, body });
}

function del(env, code, secret, headers = bearer) {
    return send(env, 'DELETE', `/${code}`, { headers: { ...headers, ...(secret === undefined ? {} : { 'X-Share-Write-Secret': secret }) } });
}

test('snapshot POST: 7 days, alarm, no secret, GET returns the exact body', async () => {
    const env = fakeEnv();
    const body = fixture('v2-full');
    const response = await send(env, 'POST', '', { body });
    assert.equal(response.status, 201);
    const result = await response.json();
    assert.match(result.code, CODE_PATTERN);
    assert.equal(Object.hasOwn(result, 'writeSecret'), false);
    assert.equal(response.headers.get('Location'), `/api/v1/share-codes/${result.code}`);
    const lifetime = Date.parse(result.expiresAt) - Date.now();
    assert.ok(Math.abs(lifetime - 7 * 24 * 3600 * 1000) < 5000);
    assert.equal(env.storages.get(result.code).alarm, Date.parse(result.expiresAt));

    const got = await send(env, 'GET', `/${result.code.toLowerCase()}`);
    assert.equal(got.status, 200);
    assert.equal(await got.text(), body);
});

test('a snapshot POST with a service token is still a snapshot and skips the rate limit', async () => {
    const env = fakeEnv();
    const result = await (await send(env, 'POST', '', { headers: bearer, body: fixture('v1-basic') })).json();
    assert.notEqual(result.expiresAt, null);
    assert.equal(env.limitCalls.length, 0);
});

test('server POST needs the service token', async () => {
    const env = fakeEnv();
    for (const headers of [{}, { Authorization: 'Bearer wrong' }, { Authorization: SERVICE_TOKEN }, { Authorization: 'Basic abc' }]) {
        const response = await send(env, 'POST', '?kind=server', { headers, body: fixture('v2-full') });
        assert.equal(response.status, 401);
        assert.equal(response.headers.get('WWW-Authenticate'), 'Bearer');
    }
    assert.equal(env.storages.size, 0);
});

test('server POST without a configured token is always 401', async () => {
    for (const token of [undefined, '']) {
        const env = fakeEnv({ token });
        const response = await send(env, 'POST', '?kind=server', { headers: { Authorization: 'Bearer ' }, body: fixture('v2-full') });
        assert.equal(response.status, 401);
        assert.equal((await send(env, 'POST', '?kind=server', { headers: { Authorization: 'Bearer x' }, body: fixture('v2-full') })).status, 401);
    }
});

test('server POST: no expiry, no alarm, secret shown once and only its SHA-256 stored', async () => {
    const env = fakeEnv();
    const result = await createServer(env);
    assert.match(result.code, CODE_PATTERN);
    assert.equal(result.expiresAt, null);
    assert.match(result.writeSecret, /^[A-Za-z0-9_-]{43}$/);

    const storage = env.storages.get(result.code);
    assert.equal(storage.alarm, null);
    assert.equal(storage.data.get('kind'), 'server');
    assert.equal(storage.data.has('expiresAt'), false);
    assert.equal(storage.data.get('secretHash'), await digest(result.writeSecret));
    assert.ok(![...storage.data.values()].includes(result.writeSecret));

    const second = await createServer(env);
    assert.notEqual(second.writeSecret, result.writeSecret);
});

test('unknown kind is 400', async () => {
    assert.equal((await send(fakeEnv(), 'POST', '?kind=forever', { headers: bearer, body: fixture('v2-full') })).status, 400);
});

test('a server code never expires', async () => {
    const env = fakeEnv();
    const { code } = await createServer(env);
    const real = Date.now;
    Date.now = () => real() + 365 * 24 * 3600 * 1000;
    try {
        assert.equal((await send(env, 'GET', `/${code}`)).status, 200);
    } finally {
        Date.now = real;
    }
});

test('POST body checks: 415, 413, 400, 422', async () => {
    const env = fakeEnv();
    assert.equal((await send(env, 'POST', '', { body: fixture('v2-full'), json: false })).status, 415);
    assert.equal((await send(env, 'POST', '', { body: fixture('v2-full'), headers: { 'Content-Length': String(5 * 1024 * 1024) } })).status, 413);
    assert.equal((await send(env, 'POST', '', { body: 'x'.repeat(4 * 1024 * 1024 + 1) })).status, 413);
    assert.equal((await send(env, 'POST', '', { body: '{nope' })).status, 400);
    assert.equal((await send(env, 'POST', '', { body: new Uint8Array([0xff, 0xfe]) })).status, 400);
    assert.equal((await send(env, 'POST', '', { headers: { 'Content-Type': 'application/json' } })).status, 400);
    const invalid = await send(env, 'POST', '', { body: fixture('invalid-address-ip') });
    assert.equal(invalid.status, 422);
    assert.match((await invalid.json()).error, /pohonServer/);
    assert.equal((await send(env, 'POST', '?kind=server', { headers: bearer, body: fixture('invalid-both-unsupported') })).status, 422);
    assert.equal(env.storages.size, 0);
});

test('POST accepts v1 and v2 manifests', async () => {
    const env = fakeEnv();
    for (const name of ['v1-basic', 'v2-full', 'v2-quilt'])
        assert.equal((await send(env, 'POST', '', { body: fixture(name) })).status, 201);
});

test('PUT replaces the manifest of a server code', async () => {
    const env = fakeEnv();
    const { code, writeSecret } = await createServer(env);
    const response = await put(env, code, writeSecret);
    assert.equal(response.status, 200);
    assert.deepEqual(await response.json(), { code, expiresAt: null });
    assert.equal(await (await send(env, 'GET', `/${code}`)).text(), fixture('v1-basic'));
    assert.equal(env.storages.get(code).alarm, null);
    assert.equal(env.storages.get(code).data.get('secretHash'), await digest(writeSecret));
});

test('PUT status codes: 401, 403, 404, 422', async () => {
    const env = fakeEnv();
    const server = await createServer(env);
    const snapshot = await (await send(env, 'POST', '', { body: fixture('v1-basic') })).json();

    assert.equal((await put(env, server.code, server.writeSecret, undefined, {})).status, 401);
    assert.equal((await put(env, server.code, server.writeSecret, undefined, { Authorization: 'Bearer wrong' })).status, 401);
    assert.equal((await put(env, server.code, 'wrong')).status, 403);
    assert.equal((await put(env, server.code, undefined)).status, 403);
    assert.equal((await put(env, server.code, snapshot.code)).status, 403);
    assert.equal((await put(env, 'PM-0000-0000-0000', server.writeSecret)).status, 404);
    assert.equal((await put(env, snapshot.code, server.writeSecret)).status, 404);
    assert.equal((await put(env, server.code, server.writeSecret, fixture('invalid-host'))).status, 422);
    assert.equal((await put(env, server.code, server.writeSecret, '{nope')).status, 400);

    assert.equal(await (await send(env, 'GET', `/${server.code}`)).text(), fixture('v2-full'));
    assert.equal(await (await send(env, 'GET', `/${snapshot.code}`)).text(), fixture('v1-basic'));
});

test('PUT is 401 before anything else, even for a code that does not exist', async () => {
    assert.equal((await put(fakeEnv(), 'PM-0000-0000-0000', 'x', undefined, {})).status, 401);
});

test('DELETE: 401, 403, 204 and idempotent', async () => {
    const env = fakeEnv();
    const { code, writeSecret } = await createServer(env);

    assert.equal((await del(env, code, writeSecret, {})).status, 401);
    assert.equal((await del(env, code, 'wrong')).status, 403);
    assert.equal((await del(env, code, undefined)).status, 403);
    assert.equal((await send(env, 'GET', `/${code}`)).status, 200);

    const response = await del(env, code, writeSecret);
    assert.equal(response.status, 204);
    assert.equal(await response.text(), '');
    assert.equal((await send(env, 'GET', `/${code}`)).status, 404);
    assert.equal(env.storages.get(code).data.size, 0);

    assert.equal((await del(env, code, writeSecret)).status, 204);
    assert.equal((await del(env, 'PM-0000-0000-0000', 'x')).status, 204);
    assert.equal((await put(env, code, writeSecret)).status, 404);
});

test('DELETE does not delete a snapshot code', async () => {
    const env = fakeEnv();
    const snapshot = await (await send(env, 'POST', '', { body: fixture('v1-basic') })).json();
    assert.equal((await del(env, snapshot.code, 'x')).status, 404);
    assert.equal((await send(env, 'GET', `/${snapshot.code}`)).status, 200);
});

test('GET: unknown, expired and legacy snapshots', async () => {
    const env = fakeEnv();
    assert.equal((await send(env, 'GET', '/PM-0000-0000-0000')).status, 404);

    const { code } = await (await send(env, 'POST', '', { body: fixture('v1-basic') })).json();
    env.storages.get(code).data.set('expiresAt', Date.now() - 1);
    assert.equal((await send(env, 'GET', `/${code}`)).status, 404);

    // A snapshot written before server codes existed has no `kind`.
    const legacy = 'PM-1111-1111-1111';
    const storage = env.SHARE_CODES.getByName(legacy).storage;
    storage.data.set('expiresAt', Date.now() + 60000);
    storage.data.set('manifest:0', new TextEncoder().encode(fixture('v1-basic')));
    assert.equal((await send(env, 'GET', `/${legacy}`)).status, 200);
    assert.equal((await put(env, legacy, 'x')).status, 404);
});

test('bad code format is 404 for every method', async () => {
    const env = fakeEnv();
    for (const method of ['GET', 'PUT', 'DELETE', 'POST'])
        assert.equal((await send(env, method, '/PM-ILOU-0000-0000', { headers: bearer })).status, 404);
    assert.equal((await send(env, 'GET', '/')).status, 404);
});

test('Allow header per path, 405 otherwise', async () => {
    const env = fakeEnv();
    for (const method of ['GET', 'PUT', 'DELETE', 'PATCH']) {
        const response = await send(env, method, '', { headers: bearer });
        assert.equal(response.status, 405);
        assert.equal(response.headers.get('Allow'), 'POST');
    }
    for (const method of ['POST', 'PATCH', 'OPTIONS']) {
        const response = await send(env, method, '/PM-0000-0000-0000');
        assert.equal(response.status, 405);
        assert.equal(response.headers.get('Allow'), 'GET, PUT, DELETE');
    }
    assert.equal(env.limitCalls.length, 0);
});

test('rate limit: valid token skips it, everyone else keeps it', async () => {
    const env = fakeEnv({ limited: true });
    const anonymous = await send(env, 'GET', '/PM-0000-0000-0000', { headers: { 'CF-Connecting-IP': '192.0.2.1' } });
    assert.equal(anonymous.status, 429);
    assert.equal(anonymous.headers.get('Retry-After'), '60');
    assert.deepEqual(env.limitCalls, ['GET:192.0.2.1']);

    assert.equal((await send(env, 'POST', '', { body: fixture('v1-basic') })).status, 429);
    assert.equal((await send(env, 'POST', '?kind=server', { headers: { Authorization: 'Bearer wrong' }, body: fixture('v2-full') })).status, 429);
    assert.equal((await send(env, 'PUT', '/PM-0000-0000-0000', { body: fixture('v2-full') })).status, 429);
    assert.equal(env.limitCalls.length, 4);

    const { code, writeSecret } = await createServer(env);
    assert.equal((await put(env, code, writeSecret)).status, 200);
    assert.equal((await send(env, 'GET', `/${code}`, { headers: bearer })).status, 200);
    assert.equal((await del(env, code, writeSecret)).status, 204);
    assert.equal(env.limitCalls.length, 4);
});

test('Durable Object failures are 503 without details', async () => {
    const env = fakeEnv();
    env.SHARE_CODES = { getByName: () => ({ read: async () => { throw new Error('secret detail'); } }) };
    const errors = console.error;
    console.error = () => {};
    try {
        const response = await send(env, 'GET', '/PM-0000-0000-0000');
        assert.equal(response.status, 503);
        assert.doesNotMatch(await response.text(), /secret detail/);
    } finally {
        console.error = errors;
    }
});

test('root and responses', async () => {
    const env = fakeEnv();
    const root = await handleRequest(new Request('https://share.example.test/'), env);
    assert.deepEqual(await root.json(), { service: 'PohonMC Share Codes' });
    const { code } = await createServer(env);
    const got = await send(env, 'GET', `/${code}`);
    assert.equal(got.headers.get('Cache-Control'), 'no-store');
    assert.equal(got.headers.get('X-Content-Type-Options'), 'nosniff');
});
