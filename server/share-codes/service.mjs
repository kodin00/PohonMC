// SPDX-License-Identifier: GPL-3.0-only

import { clientGroup } from './limiter.mjs';
import { describeError, log } from './log.mjs';
import { digest, hasServiceToken, newWriteSecret } from './secrets.mjs';
import { validateManifest } from './validate.mjs';

export const MAX_MANIFEST_BYTES = 4 * 1024 * 1024;
// What a chunk costs in memory besides its bytes, so a body of tiny chunks is not free.
const CHUNK_OVERHEAD = 256;
const SHARE_PATH = '/api/v1/share-codes';
const CODE_ALPHABET = '0123456789ABCDEFGHJKMNPQRSTVWXYZ';
const CODE_PATTERN = /^PM(?:-[0-9A-HJKMNP-TV-Z]{4}){3}$/;
const JSON_HEADERS = {
    'Content-Type': 'application/json',
    'Cache-Control': 'no-store',
    'X-Content-Type-Options': 'nosniff',
};

function json(body, status = 200, headers = {}) {
    return Response.json(body, { status, headers: { ...JSON_HEADERS, ...headers } });
}

function busy() {
    return json({ error: 'The share service is busy. Try again.' }, 503, { 'Retry-After': '60' });
}

// The whole body as `{ body }`, or `{ error }` (a Response) as soon as it exceeds a limit.
async function readBody(body, client, uploads) {
    const chunks = [];
    let size = 0;
    let held = 0;
    try {
        for await (const chunk of body) {
            size += chunk.byteLength;
            if (size > MAX_MANIFEST_BYTES)
                return { error: json({ error: 'The manifest exceeds 4 MiB.' }, 413) };
            const cost = chunk.byteLength + CHUNK_OVERHEAD;
            if (!uploads.take(client, cost))
                return { error: busy() };
            held += cost;
            chunks.push(chunk);
        }
        return { body: Buffer.concat(chunks, size) };
    } finally {
        uploads.release(client, held);
    }
}

function randomCode() {
    const random = crypto.getRandomValues(new Uint8Array(12));
    const characters = Array.from(random, byte => CODE_ALPHABET[byte & 31]).join('');
    return `PM-${characters.slice(0, 4)}-${characters.slice(4, 8)}-${characters.slice(8)}`;
}

// Reads and validates a manifest body. Returns `{ body }` or `{ error }` (a Response).
async function readManifest(request, client, uploads) {
    if (request.headers.get('content-type')?.split(';', 1)[0].trim().toLowerCase() !== 'application/json')
        return { error: json({ error: 'Content-Type must be application/json.' }, 415) };
    if (Number(request.headers.get('content-length')) > MAX_MANIFEST_BYTES)
        return { error: json({ error: 'The manifest exceeds 4 MiB.' }, 413) };
    if (!request.body)
        return { error: json({ error: 'The request body must be valid JSON.' }, 400) };

    let body;
    let manifest;
    try {
        const result = await readBody(request.body, client, uploads);
        if (result.error)
            return result;
        body = result.body;
        manifest = JSON.parse(new TextDecoder('utf-8', { fatal: true }).decode(body));
    } catch {
        return { error: json({ error: 'The request body must be valid UTF-8 JSON.' }, 400) };
    }

    const reason = validateManifest(manifest);
    if (reason !== null)
        return { error: json({ error: `Invalid PohonMC share manifest: ${reason}.` }, 422) };
    return { body };
}

function unauthorized() {
    return json({ error: 'A valid service token is required.' }, 401, { 'WWW-Authenticate': 'Bearer' });
}

async function createShare(request, { store, quota, uploads }, client, authorized) {
    const kind = new URL(request.url).searchParams.get('kind');
    if (kind !== null && kind !== 'server')
        return json({ error: 'Unknown kind.' }, 400);
    if (kind === 'server' && !authorized)
        return unauthorized();

    const { body, error } = await readManifest(request, client, uploads);
    if (error)
        return error;
    if (!authorized && !quota.allow(client, body.byteLength))
        return json({ error: 'Too much shared today. Try again tomorrow.' }, 429, { 'Retry-After': '86400' });

    const writeSecret = kind === 'server' ? newWriteSecret() : null;
    const secretHash = writeSecret === null ? null : await digest(writeSecret);
    for (let attempt = 0; attempt < 5; ++attempt) {
        const code = randomCode();
        const { result: outcome, expiresAt } = store.create(code, body, secretHash);
        if (outcome === 'taken')
            continue;
        if (outcome === 'full')
            return json({ error: 'The share service is full. Try again later.' }, 503);

        const result = { code, expiresAt: expiresAt === null ? null : new Date(expiresAt).toISOString() };
        if (writeSecret !== null)
            result.writeSecret = writeSecret;
        return json(result, 201, { Location: `${SHARE_PATH}/${code}` });
    }
    return json({ error: 'Could not allocate a share code. Try again.' }, 503);
}

async function writeSecretHash(request) {
    return digest(request.headers.get('X-Share-Write-Secret')?.slice(0, 512) ?? '');
}

async function replaceShare(request, { store, uploads }, client, code) {
    const { body, error } = await readManifest(request, client, uploads);
    if (error)
        return error;

    const result = store.replace(code, body, await writeSecretHash(request));
    if (result === 'not_found')
        return json({ error: 'Share code is unknown or not updatable.' }, 404);
    if (result === 'forbidden')
        return json({ error: 'The write secret is wrong.' }, 403);
    return json({ code, expiresAt: null });
}

async function deleteShare(request, store, code) {
    const result = store.remove(code, await writeSecretHash(request));
    if (result === 'snapshot')
        return json({ error: 'Snapshot codes cannot be deleted.' }, 404);
    if (result === 'forbidden')
        return json({ error: 'The write secret is wrong.' }, 403);
    return new Response(null, { status: 204, headers: JSON_HEADERS });
}

function health(store) {
    try {
        store.check();
        return json({ status: 'ok' });
    } catch (error) {
        log('Health check failed', describeError(error));
        return json({ error: 'The database is unavailable.' }, 503);
    }
}

// `request` needs `method`, `url` (absolute), `headers.get()` and `body` (null or an async iterable of bytes), so a web
// Request works too. X-Real-IP is trusted: the reverse proxy must overwrite it.
export async function handleRequest(request, context) {
    const { store, limiter, serviceToken } = context;
    const { pathname } = new URL(request.url);
    if (pathname === '/' && request.method === 'GET')
        return json({ service: 'PohonMC Share Codes' });
    if (pathname === '/healthz' && request.method === 'GET')
        return health(store);

    const creating = pathname === SHARE_PATH;
    const code = pathname.startsWith(`${SHARE_PATH}/`) ? pathname.slice(SHARE_PATH.length + 1).toUpperCase() : '';
    if (!creating && !CODE_PATTERN.test(code))
        return json({ error: 'Not found.' }, 404);

    const allowed = creating ? ['POST'] : ['GET', 'PUT', 'DELETE'];
    if (!allowed.includes(request.method))
        return json({ error: 'Method not allowed.' }, 405, { Allow: allowed.join(', ') });

    try {
        const authorized = await hasServiceToken(request, serviceToken);
        const client = clientGroup(request.headers.get('X-Real-IP'));
        if (!authorized && !limiter.allow(`${request.method}:${client}`))
            return json({ error: 'Too many share requests. Try again later.' }, 429, { 'Retry-After': '60' });

        if (creating)
            return await createShare(request, context, client, authorized);
        if (request.method === 'PUT' || request.method === 'DELETE') {
            if (!authorized)
                return unauthorized();
            return request.method === 'PUT' ? await replaceShare(request, context, client, code) : await deleteShare(request, store, code);
        }

        const body = store.read(code);
        if (body === null)
            return json({ error: 'Share code is unknown or expired.' }, 404);
        return new Response(body, { headers: JSON_HEADERS });
    } catch (error) {
        log('Share code request failed', { method: request.method, ...describeError(error) });
        return json({ error: 'Share service unavailable. Try again.' }, 503);
    }
}
