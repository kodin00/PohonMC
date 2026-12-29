// SPDX-License-Identifier: GPL-3.0-only

import assert from 'node:assert/strict';
import { test } from 'node:test';
import { RateLimiter } from '../limiter.mjs';
import { digest } from '../secrets.mjs';
import { handleRequest } from '../service.mjs';
import { DAY_MS, SERVICE_TOKEN, fixture, silenceLog, storedRows, testContext } from './helpers.mjs';

const BASE = 'https://share.example.test/api/v1/share-codes';
const CODE_PATTERN = /^PM(-[0-9A-HJKMNP-TV-Z]{4}){3}$/;
const bearer = { Authorization: `Bearer ${SERVICE_TOKEN}` };

function send(context, method, path = '', { headers = {}, body, json = true } = {}) {
    const init = { method, headers: { ...(json && body !== undefined ? { 'Content-Type': 'application/json' } : {}), ...headers } };
    if (body !== undefined)
        init.body = body;
    return handleRequest(new Request(`${BASE}${path}`, init), context);
}

async function createServer(context, body = fixture('v2-full')) {
    const response = await send(context, 'POST', '?kind=server', { headers: bearer, body });
    assert.equal(response.status, 201);
    return response.json();
}

function put(context, code, secret, body = fixture('v1-basic'), headers = bearer) {
    return send(context, 'PUT', `/${code}`, { headers: { ...headers, ...(secret === undefined ? {} : { 'X-Share-Write-Secret': secret }) }, body });
}

function del(context, code, secret, headers = bearer) {
    return send(context, 'DELETE', `/${code}`, { headers: { ...headers, ...(secret === undefined ? {} : { 'X-Share-Write-Secret': secret }) } });
}

test('snapshot POST: 7 days, no secret, GET returns the exact body', async t => {
    const context = testContext(t);
    const body = fixture('v2-full');
    const response = await send(context, 'POST', '', { body });
    assert.equal(response.status, 201);
    const result = await response.json();
    assert.match(result.code, CODE_PATTERN);
    assert.equal(Object.hasOwn(result, 'writeSecret'), false);
    assert.equal(response.headers.get('Location'), `/api/v1/share-codes/${result.code}`);
    const lifetime = Date.parse(result.expiresAt) - Date.now();
    assert.ok(Math.abs(lifetime - 7 * 24 * 3600 * 1000) < 5000);
    const [row] = storedRows(context.dataDir);
    assert.equal(row.expires_at, Date.parse(result.expiresAt));
    assert.equal(row.secret_hash, null);

    const got = await send(context, 'GET', `/${result.code.toLowerCase()}`);
    assert.equal(got.status, 200);
    assert.equal(await got.text(), body);
});

test('a snapshot POST with a service token is still a snapshot and skips the rate limit', async t => {
    const context = testContext(t);
    const result = await (await send(context, 'POST', '', { headers: bearer, body: fixture('v1-basic') })).json();
    assert.notEqual(result.expiresAt, null);
    assert.equal(context.limitCalls.length, 0);
});

test('server POST needs the service token', async t => {
    const context = testContext(t);
    for (const headers of [{}, { Authorization: 'Bearer wrong' }, { Authorization: SERVICE_TOKEN }, { Authorization: 'Basic abc' }]) {
        const response = await send(context, 'POST', '?kind=server', { headers, body: fixture('v2-full') });
        assert.equal(response.status, 401);
        assert.equal(response.headers.get('WWW-Authenticate'), 'Bearer');
    }
    assert.deepEqual(storedRows(context.dataDir), []);
});

test('server POST without a configured token is always 401', async t => {
    for (const token of [undefined, '']) {
        const context = testContext(t, { token });
        const response = await send(context, 'POST', '?kind=server', { headers: { Authorization: 'Bearer ' }, body: fixture('v2-full') });
        assert.equal(response.status, 401);
        assert.equal((await send(context, 'POST', '?kind=server', { headers: { Authorization: 'Bearer x' }, body: fixture('v2-full') })).status, 401);
    }
});

test('server POST: no expiry, secret shown once and only its SHA-256 stored', async t => {
    const context = testContext(t);
    const result = await createServer(context);
    assert.match(result.code, CODE_PATTERN);
    assert.equal(result.expiresAt, null);
    assert.match(result.writeSecret, /^[A-Za-z0-9_-]{43}$/);

    const [row] = storedRows(context.dataDir);
    assert.equal(row.expires_at, null);
    assert.equal(row.secret_hash, await digest(result.writeSecret));
    assert.ok(!Object.values(row).includes(result.writeSecret));

    const second = await createServer(context);
    assert.notEqual(second.writeSecret, result.writeSecret);
});

test('unknown kind is 400', async t => {
    assert.equal((await send(testContext(t), 'POST', '?kind=forever', { headers: bearer, body: fixture('v2-full') })).status, 400);
});

test('a server code never expires', async t => {
    const context = testContext(t);
    const { code } = await createServer(context);
    t.mock.timers.enable({ apis: ['Date'], now: Date.now() + 365 * DAY_MS });
    assert.equal((await send(context, 'GET', `/${code}`)).status, 200);
});

test('POST body checks: 415, 413, 400, 422', async t => {
    const context = testContext(t);
    assert.equal((await send(context, 'POST', '', { body: fixture('v2-full'), json: false })).status, 415);
    assert.equal((await send(context, 'POST', '', { body: fixture('v2-full'), headers: { 'Content-Length': String(5 * 1024 * 1024) } })).status, 413);
    assert.equal((await send(context, 'POST', '', { body: 'x'.repeat(4 * 1024 * 1024 + 1) })).status, 413);
    assert.equal((await send(context, 'POST', '', { body: '{nope' })).status, 400);
    assert.equal((await send(context, 'POST', '', { body: new Uint8Array([0xff, 0xfe]) })).status, 400);
    assert.equal((await send(context, 'POST', '', { headers: { 'Content-Type': 'application/json' } })).status, 400);
    const invalid = await send(context, 'POST', '', { body: fixture('invalid-address-ip') });
    assert.equal(invalid.status, 422);
    assert.match((await invalid.json()).error, /pohonServer/);
    assert.equal((await send(context, 'POST', '?kind=server', { headers: bearer, body: fixture('invalid-both-unsupported') })).status, 422);
    assert.deepEqual(storedRows(context.dataDir), []);
});

// It is not JSON, and strict readers such as Go's refuse the stored manifest.
test('a manifest which starts with a byte order mark is refused', async t => {
    const context = testContext(t);
    const marked = Buffer.from(`\ufeff${fixture('v2-full')}`);
    assert.equal((await send(context, 'POST', '', { body: marked })).status, 400);
    assert.deepEqual(storedRows(context.dataDir), []);

    const { code, writeSecret } = await createServer(context);
    assert.equal((await put(context, code, writeSecret, marked)).status, 400);
    assert.equal(await (await send(context, 'GET', `/${code}`)).text(), fixture('v2-full'));
});

test('POST accepts v1 and v2 manifests', async t => {
    const context = testContext(t);
    for (const name of ['v1-basic', 'v2-full', 'v2-quilt'])
        assert.equal((await send(context, 'POST', '', { body: fixture(name) })).status, 201);
});

test('PUT replaces the manifest of a server code', async t => {
    const context = testContext(t);
    const { code, writeSecret } = await createServer(context);
    const response = await put(context, code, writeSecret);
    assert.equal(response.status, 200);
    assert.deepEqual(await response.json(), { code, expiresAt: null });
    assert.equal(await (await send(context, 'GET', `/${code}`)).text(), fixture('v1-basic'));
    const [row] = storedRows(context.dataDir);
    assert.equal(row.expires_at, null);
    assert.equal(row.secret_hash, await digest(writeSecret));
});

test('PUT status codes: 401, 403, 404, 422', async t => {
    const context = testContext(t);
    const server = await createServer(context);
    const snapshot = await (await send(context, 'POST', '', { body: fixture('v1-basic') })).json();

    assert.equal((await put(context, server.code, server.writeSecret, undefined, {})).status, 401);
    assert.equal((await put(context, server.code, server.writeSecret, undefined, { Authorization: 'Bearer wrong' })).status, 401);
    assert.equal((await put(context, server.code, 'wrong')).status, 403);
    assert.equal((await put(context, server.code, undefined)).status, 403);
    assert.equal((await put(context, server.code, snapshot.code)).status, 403);
    assert.equal((await put(context, 'PM-0000-0000-0000', server.writeSecret)).status, 404);
    assert.equal((await put(context, snapshot.code, server.writeSecret)).status, 404);
    assert.equal((await put(context, server.code, server.writeSecret, fixture('invalid-host'))).status, 422);
    assert.equal((await put(context, server.code, server.writeSecret, '{nope')).status, 400);

    assert.equal(await (await send(context, 'GET', `/${server.code}`)).text(), fixture('v2-full'));
    assert.equal(await (await send(context, 'GET', `/${snapshot.code}`)).text(), fixture('v1-basic'));
});

test('PUT is 401 before anything else, even for a code that does not exist', async t => {
    assert.equal((await put(testContext(t), 'PM-0000-0000-0000', 'x', undefined, {})).status, 401);
});

test('DELETE: 401, 403, 204 and idempotent', async t => {
    const context = testContext(t);
    const { code, writeSecret } = await createServer(context);

    assert.equal((await del(context, code, writeSecret, {})).status, 401);
    assert.equal((await del(context, code, 'wrong')).status, 403);
    assert.equal((await del(context, code, undefined)).status, 403);
    assert.equal((await send(context, 'GET', `/${code}`)).status, 200);

    const response = await del(context, code, writeSecret);
    assert.equal(response.status, 204);
    assert.equal(await response.text(), '');
    assert.equal((await send(context, 'GET', `/${code}`)).status, 404);
    assert.deepEqual(storedRows(context.dataDir), []);

    assert.equal((await del(context, code, writeSecret)).status, 204);
    assert.equal((await del(context, 'PM-0000-0000-0000', 'x')).status, 204);
    assert.equal((await put(context, code, writeSecret)).status, 404);
});

test('DELETE does not delete a snapshot code', async t => {
    const context = testContext(t);
    const snapshot = await (await send(context, 'POST', '', { body: fixture('v1-basic') })).json();
    assert.equal((await del(context, snapshot.code, 'x')).status, 404);
    assert.equal((await send(context, 'GET', `/${snapshot.code}`)).status, 200);
});

test('GET: unknown and expired snapshots', async t => {
    const context = testContext(t);
    assert.equal((await send(context, 'GET', '/PM-0000-0000-0000')).status, 404);

    const { code } = await (await send(context, 'POST', '', { body: fixture('v1-basic') })).json();
    t.mock.timers.enable({ apis: ['Date'], now: Date.now() + 7 * DAY_MS + 1000 });
    assert.equal((await send(context, 'GET', `/${code}`)).status, 404);
    assert.equal(storedRows(context.dataDir).length, 1);
});

test('bad code format is 404 for every method', async t => {
    const context = testContext(t);
    for (const method of ['GET', 'PUT', 'DELETE', 'POST'])
        assert.equal((await send(context, method, '/PM-ILOU-0000-0000', { headers: bearer })).status, 404);
    assert.equal((await send(context, 'GET', '/')).status, 404);
});

test('Allow header per path, 405 otherwise', async t => {
    const context = testContext(t);
    for (const method of ['GET', 'PUT', 'DELETE', 'PATCH']) {
        const response = await send(context, method, '', { headers: bearer });
        assert.equal(response.status, 405);
        assert.equal(response.headers.get('Allow'), 'POST');
    }
    for (const method of ['POST', 'PATCH', 'OPTIONS']) {
        const response = await send(context, method, '/PM-0000-0000-0000');
        assert.equal(response.status, 405);
        assert.equal(response.headers.get('Allow'), 'GET, PUT, DELETE');
    }
    assert.equal(context.limitCalls.length, 0);
});

test('rate limit: valid token skips it, everyone else keeps it', async t => {
    const context = testContext(t, { limited: true });
    const anonymous = await send(context, 'GET', '/PM-0000-0000-0000', { headers: { 'X-Real-IP': '192.0.2.1', 'CF-Connecting-IP': '192.0.2.2', 'X-Forwarded-For': '192.0.2.3' } });
    assert.equal(anonymous.status, 429);
    assert.equal(anonymous.headers.get('Retry-After'), '60');
    assert.deepEqual(context.limitCalls, ['GET:192.0.2.1']);

    assert.equal((await send(context, 'POST', '', { body: fixture('v1-basic') })).status, 429);
    assert.equal((await send(context, 'POST', '?kind=server', { headers: { Authorization: 'Bearer wrong' }, body: fixture('v2-full') })).status, 429);
    assert.equal((await send(context, 'PUT', '/PM-0000-0000-0000', { body: fixture('v2-full') })).status, 429);
    assert.equal(context.limitCalls.length, 4);

    const { code, writeSecret } = await createServer(context);
    assert.equal((await put(context, code, writeSecret)).status, 200);
    assert.equal((await send(context, 'GET', `/${code}`, { headers: bearer })).status, 200);
    assert.equal((await del(context, code, writeSecret)).status, 204);
    assert.equal(context.limitCalls.length, 4);
});

test('storage failures are 503 without details, also in the log', async t => {
    const context = testContext(t);
    const logged = silenceLog(t);
    context.store = { read: () => { throw new Error('secret detail'); } };
    const response = await send(context, 'GET', '/PM-0000-0000-0000');
    assert.equal(response.status, 503);
    assert.doesNotMatch(await response.text(), /secret detail/);
    assert.equal(logged.callCount(), 1);
    assert.doesNotMatch(logged.calls[0].arguments[0], /secret detail|PM-/);
});

test('full storage: no new snapshots, everything else goes on', async t => {
    const context = testContext(t);
    const snapshot = await (await send(context, 'POST', '', { body: fixture('v1-basic') })).json();
    const server = await createServer(context);
    context.store.maxBytes = context.store.usedBytes();

    for (const headers of [{}, bearer]) {
        const refused = await send(context, 'POST', '', { headers, body: fixture('v1-basic') });
        assert.equal(refused.status, 503);
        assert.equal(typeof (await refused.json()).error, 'string');
    }
    assert.equal(storedRows(context.dataDir).length, 2);

    assert.equal((await send(context, 'GET', `/${snapshot.code}`)).status, 200);
    assert.equal((await put(context, server.code, server.writeSecret)).status, 200);
    const second = await createServer(context);
    assert.equal((await del(context, second.code, second.writeSecret)).status, 204);
});

test('a taken code is never overwritten; another one is tried', async t => {
    const context = testContext(t);
    const { code } = await createServer(context);
    const values = [...code.replaceAll('-', '').slice(2)].map(character => '0123456789ABCDEFGHJKMNPQRSTVWXYZ'.indexOf(character));
    const random = crypto.getRandomValues.bind(crypto);
    let collisions = 2;
    t.mock.method(crypto, 'getRandomValues', array => (collisions-- > 0 ? (array.set(values), array) : random(array)));

    const created = await (await send(context, 'POST', '', { body: fixture('v1-basic') })).json();
    assert.notEqual(created.code, code);
    assert.equal(await (await send(context, 'GET', `/${code}`)).text(), fixture('v2-full'));

    collisions = 5;
    assert.equal((await send(context, 'POST', '', { body: fixture('v1-basic') })).status, 503);
    assert.equal(storedRows(context.dataDir).length, 2);
});

test('healthz: 200, or 503 without a usable database, and no rate limit', async t => {
    const context = testContext(t, { limited: true });
    const health = () => handleRequest(new Request('https://share.example.test/healthz'), context);
    assert.equal((await health()).status, 200);

    silenceLog(t);
    context.store = { check: () => { throw new Error('gone'); } };
    assert.equal((await health()).status, 503);
    assert.equal(context.limitCalls.length, 0);
});

test('root and responses', async t => {
    const context = testContext(t);
    const root = await handleRequest(new Request('https://share.example.test/'), context);
    assert.deepEqual(await root.json(), { service: 'PohonMC Share Codes' });
    const { code } = await createServer(context);
    const got = await send(context, 'GET', `/${code}`);
    assert.equal(got.headers.get('Cache-Control'), 'no-store');
    assert.equal(got.headers.get('X-Content-Type-Options'), 'nosniff');
});

test('daily quota: per client, for snapshots without a service token', async t => {
    const context = testContext(t);
    const body = fixture('v2-full');
    context.quota = new RateLimiter({ limit: Buffer.byteLength(body), period: DAY_MS });
    const from = address => ({ 'X-Real-IP': address });
    assert.equal((await send(context, 'POST', '', { headers: from('192.0.2.1'), body })).status, 201);
    const refused = await send(context, 'POST', '', { headers: from('192.0.2.1'), body });
    assert.equal(refused.status, 429);
    assert.equal(refused.headers.get('Retry-After'), '86400');
    assert.equal(storedRows(context.dataDir).length, 1);
    assert.equal((await send(context, 'POST', '', { headers: from('192.0.2.2'), body })).status, 201);
    assert.equal((await send(context, 'POST', '', { headers: { ...from('192.0.2.1'), ...bearer }, body })).status, 201);
    assert.equal((await send(context, 'POST', '?kind=server', { headers: { ...from('192.0.2.1'), ...bearer }, body })).status, 201);
});

test('daily quota: only stored snapshots count', async t => {
    const context = testContext(t, { maxBytes: 1 });
    const body = fixture('v2-full');
    const size = Buffer.byteLength(body);
    context.quota = new RateLimiter({ limit: size, period: DAY_MS });
    assert.equal((await send(context, 'POST', '', { body })).status, 503);
    context.store.maxBytes = Infinity;
    assert.equal((await send(context, 'POST', '', { body: `${body} ` })).status, 429);
    assert.equal((await send(context, 'POST', '', { body })).status, 201);
    assert.equal((await send(context, 'POST', '', { body })).status, 429);
});

test('JSON that would take far more memory than its text is refused unparsed', async t => {
    const context = testContext(t);
    const parse = t.mock.method(JSON, 'parse');
    for (const body of ['['.repeat(17), '['.repeat(4 * 1024 * 1024), `[${'{},'.repeat(50000)}{}]`]) {
        const response = await send(context, 'POST', '', { body });
        assert.equal(response.status, 422);
    }
    assert.equal(parse.mock.callCount(), 0);

    // Brackets in strings are only text.
    const manifest = { ...JSON.parse(fixture('v2-full')), name: '[{"\\'.repeat(20) };
    assert.equal((await send(context, 'POST', '', { body: JSON.stringify(manifest) })).status, 201);
});

test('a manifest with as many files as allowed passes', async t => {
    const manifest = JSON.parse(fixture('v2-quilt'));
    const [file] = manifest.files;
    manifest.files = Array.from({ length: 5000 }, (_, index) => ({ ...file, path: `mods/mod-${index}.jar` }));
    const response = await send(testContext(t), 'POST', '', { body: JSON.stringify(manifest) });
    assert.equal(response.status, 201);
});
