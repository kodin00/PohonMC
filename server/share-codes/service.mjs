// SPDX-License-Identifier: GPL-3.0-only

import { digest, hasServiceToken, newWriteSecret } from './secrets.mjs';
import { MAX_MANIFEST_BYTES, joinBytes } from './store.mjs';
import { validateManifest } from './validate.mjs';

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

async function readBody(body) {
    const reader = body.getReader();
    const chunks = [];
    let size = 0;
    try {
        for (;;) {
            const { value, done } = await reader.read();
            if (done)
                break;
            size += value.byteLength;
            if (size > MAX_MANIFEST_BYTES) {
                await reader.cancel();
                return null;
            }
            chunks.push(value);
        }
    } finally {
        reader.releaseLock();
    }

    return joinBytes(chunks, size);
}

function randomCode() {
    const random = crypto.getRandomValues(new Uint8Array(12));
    const characters = Array.from(random, byte => CODE_ALPHABET[byte & 31]).join('');
    return `PM-${characters.slice(0, 4)}-${characters.slice(4, 8)}-${characters.slice(8)}`;
}

// Reads and validates a manifest body. Returns `{ body }` or `{ error }` (a Response).
async function readManifest(request) {
    if (request.headers.get('content-type')?.split(';', 1)[0].trim().toLowerCase() !== 'application/json')
        return { error: json({ error: 'Content-Type must be application/json.' }, 415) };
    if (Number(request.headers.get('content-length')) > MAX_MANIFEST_BYTES)
        return { error: json({ error: 'The manifest exceeds 4 MiB.' }, 413) };
    if (!request.body)
        return { error: json({ error: 'The request body must be valid JSON.' }, 400) };

    let body;
    let manifest;
    try {
        body = await readBody(request.body);
        if (body === null)
            return { error: json({ error: 'The manifest exceeds 4 MiB.' }, 413) };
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

async function createShare(request, env, authorized) {
    const kind = new URL(request.url).searchParams.get('kind');
    if (kind !== null && kind !== 'server')
        return json({ error: 'Unknown kind.' }, 400);
    if (kind === 'server' && !authorized)
        return unauthorized();

    const { body, error } = await readManifest(request);
    if (error)
        return error;

    const writeSecret = kind === 'server' ? newWriteSecret() : null;
    const secretHash = writeSecret === null ? null : await digest(writeSecret);
    for (let attempt = 0; attempt < 5; ++attempt) {
        const code = randomCode();
        const expiresAt = await env.SHARE_CODES.getByName(code).create(body, kind === 'server' ? 'server' : 'snapshot', secretHash);
        if (expiresAt === undefined)
            continue;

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

async function replaceShare(request, env, code) {
    const { body, error } = await readManifest(request);
    if (error)
        return error;

    const result = await env.SHARE_CODES.getByName(code).replace(body, await writeSecretHash(request));
    if (result === 'not_found')
        return json({ error: 'Share code is unknown or not updatable.' }, 404);
    if (result === 'forbidden')
        return json({ error: 'The write secret is wrong.' }, 403);
    return json({ code, expiresAt: null });
}

async function deleteShare(request, env, code) {
    const result = await env.SHARE_CODES.getByName(code).remove(await writeSecretHash(request));
    if (result === 'snapshot')
        return json({ error: 'Snapshot codes cannot be deleted.' }, 404);
    if (result === 'forbidden')
        return json({ error: 'The write secret is wrong.' }, 403);
    return new Response(null, { status: 204, headers: JSON_HEADERS });
}

export async function handleRequest(request, env) {
    const { pathname } = new URL(request.url);
    if (pathname === '/' && request.method === 'GET')
        return json({ service: 'PohonMC Share Codes' });

    const creating = pathname === SHARE_PATH;
    const code = pathname.startsWith(`${SHARE_PATH}/`) ? pathname.slice(SHARE_PATH.length + 1).toUpperCase() : '';
    if (!creating && !CODE_PATTERN.test(code))
        return json({ error: 'Not found.' }, 404);

    const allowed = creating ? ['POST'] : ['GET', 'PUT', 'DELETE'];
    if (!allowed.includes(request.method))
        return json({ error: 'Method not allowed.' }, 405, { Allow: allowed.join(', ') });

    try {
        const authorized = await hasServiceToken(request, env);
        if (!authorized) {
            const ip = request.headers.get('CF-Connecting-IP') || 'unknown';
            const { success } = await env.SHARE_RATE_LIMIT.limit({ key: `${request.method}:${ip}` });
            if (!success)
                return json({ error: 'Too many share requests. Try again later.' }, 429, { 'Retry-After': '60' });
        }

        if (creating)
            return await createShare(request, env, authorized);
        if (request.method === 'PUT' || request.method === 'DELETE') {
            if (!authorized)
                return unauthorized();
            return request.method === 'PUT' ? await replaceShare(request, env, code) : await deleteShare(request, env, code);
        }

        const body = await env.SHARE_CODES.getByName(code).read();
        if (body === null)
            return json({ error: 'Share code is unknown or expired.' }, 404);
        return new Response(body, { headers: JSON_HEADERS });
    } catch (error) {
        console.error({ message: 'Share code request failed', method: request.method, error: error.name });
        return json({ error: 'Share service unavailable. Try again.' }, 503);
    }
}
