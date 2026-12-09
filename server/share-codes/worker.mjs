// SPDX-License-Identifier: GPL-3.0-only

import { DurableObject } from 'cloudflare:workers';

const SHARE_PATH = '/api/v1/share-codes';
const LIFETIME_MS = 7 * 24 * 60 * 60 * 1000;
const MAX_MANIFEST_BYTES = 4 * 1024 * 1024;
const CHUNK_BYTES = 1024 * 1024;
const CHUNK_KEYS = Array.from({ length: MAX_MANIFEST_BYTES / CHUNK_BYTES }, (_, index) => `manifest:${index}`);
const CODE_ALPHABET = '0123456789ABCDEFGHJKMNPQRSTVWXYZ';
const CODE_PATTERN = /^PM(?:-[0-9A-HJKMNP-TV-Z]{4}){3}$/;
const DEPENDENCIES = new Set(['minecraft', 'fabric-loader', 'quilt-loader', 'forge', 'neoforge']);
const DOWNLOAD_HOSTS = new Set(['cdn.modrinth.com', 'edge.forgecdn.net', 'mediafilez.forgecdn.net', 'media.forgecdn.net']);
const JSON_HEADERS = {
    'Content-Type': 'application/json',
    'Cache-Control': 'no-store',
    'X-Content-Type-Options': 'nosniff',
};

function json(body, status = 200, headers = {}) {
    return Response.json(body, { status, headers: { ...JSON_HEADERS, ...headers } });
}

function isObject(value) {
    return value !== null && typeof value === 'object' && !Array.isArray(value);
}

function safeText(value, maxLength = 256) {
    return typeof value === 'string' && value.length <= maxLength && value.trim().length > 0
        && !/[\x00-\x1f\x7f]/.test(value);
}

function validDownload(downloads) {
    if (!Array.isArray(downloads) || downloads.length !== 1 || typeof downloads[0] !== 'string')
        return false;

    const url = downloads[0];
    const host = /^https:\/\/([a-z0-9.-]+)\//i.exec(url)?.[1].toLowerCase();
    return DOWNLOAD_HOSTS.has(host) && !/[\s\x00-\x1f\x7f\\#]|%(?![a-f0-9]{2})/i.test(url);
}

function validFile(file, paths) {
    if (!isObject(file) || !safeText(file.path, 255) || !file.path.startsWith('mods/'))
        return false;

    const filename = file.path.slice(5);
    if (!/^[^<>:"/\\|?*!\p{C}]+\.(jar|zip|litemod|nilmod)(\.disabled)?$/iu.test(filename)
        || filename.startsWith('.') || filename.includes('..')
        || /^(con|prn|aux|nul|com[1-9]|lpt[1-9])(\.|$)/i.test(filename))
        return false;

    const path = file.path.toLowerCase();
    if (paths.has(path))
        return false;
    paths.add(path);

    if (Object.hasOwn(file, 'pohonManualDownload')) {
        if (file.pohonManualDownload !== true || Object.hasOwn(file, 'downloads') || Object.hasOwn(file, 'hashes'))
            return false;
    } else {
        const hash = file.hashes?.sha512;
        if (!/\.(jar|zip|litemod)(\.disabled)?$/i.test(filename) || typeof hash !== 'string'
            || hash.length !== 128 || !/^[a-f0-9]+$/i.test(hash) || !validDownload(file.downloads))
            return false;
    }

    if (Object.hasOwn(file, 'env') && (!isObject(file.env) || (Object.keys(file.env).length > 0
        && (file.env.client !== 'required' || !['required', 'unsupported'].includes(file.env.server)))))
        return false;

    if (Object.hasOwn(file, 'pohonServerRequirement') && !['required', 'optional', 'unknown'].includes(file.pohonServerRequirement))
        return false;

    return ['name', 'version'].every(key => !Object.hasOwn(file, key) || safeText(file[key]));
}

// The launcher still validates the manifest before preview and installation.
function validManifest(manifest) {
    if (!isObject(manifest) || manifest.formatVersion !== 1 || manifest.game !== 'minecraft' || !safeText(manifest.name)
        || !isObject(manifest.dependencies) || !Object.hasOwn(manifest.dependencies, 'minecraft')
        || !Array.isArray(manifest.files) || manifest.files.length > 5000)
        return false;

    const dependencies = Object.entries(manifest.dependencies);
    if (dependencies.length > 2 || !dependencies.every(([name, version]) => DEPENDENCIES.has(name)
        && safeText(version, 128) && /^[a-z0-9][a-z0-9._+-]*$/i.test(version) && !version.includes('..')))
        return false;

    const paths = new Set();
    return manifest.files.every(file => validFile(file, paths));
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

function joinBytes(chunks, size) {
    const bytes = new Uint8Array(size);
    let offset = 0;
    for (const chunk of chunks) {
        bytes.set(chunk, offset);
        offset += chunk.byteLength;
    }
    return bytes;
}

function randomCode() {
    const random = crypto.getRandomValues(new Uint8Array(12));
    const characters = Array.from(random, byte => CODE_ALPHABET[byte & 31]).join('');
    return `PM-${characters.slice(0, 4)}-${characters.slice(4, 8)}-${characters.slice(8)}`;
}

async function createShare(request, env) {
    if (request.headers.get('content-type')?.split(';', 1)[0].trim().toLowerCase() !== 'application/json')
        return json({ error: 'Content-Type must be application/json.' }, 415);
    if (Number(request.headers.get('content-length')) > MAX_MANIFEST_BYTES)
        return json({ error: 'The manifest exceeds 4 MiB.' }, 413);
    if (!request.body)
        return json({ error: 'The request body must be valid JSON.' }, 400);

    let body;
    let manifest;
    try {
        body = await readBody(request.body);
        if (body === null)
            return json({ error: 'The manifest exceeds 4 MiB.' }, 413);
        manifest = JSON.parse(new TextDecoder('utf-8', { fatal: true }).decode(body));
    } catch {
        return json({ error: 'The request body must be valid UTF-8 JSON.' }, 400);
    }
    if (!validManifest(manifest))
        return json({ error: 'Invalid PohonMC share manifest.' }, 422);

    for (let attempt = 0; attempt < 5; ++attempt) {
        const code = randomCode();
        const expiresAt = await env.SHARE_CODES.getByName(code).create(body);
        if (expiresAt !== null)
            return json({ code, expiresAt: new Date(expiresAt).toISOString() }, 201, { Location: `${SHARE_PATH}/${code}` });
    }
    return json({ error: 'Could not allocate a share code. Try again.' }, 503);
}

export class ShareCode extends DurableObject {
    async create(body) {
        const storage = this.ctx.storage;
        if (await storage.get('expiresAt') !== undefined)
            return null;

        const expiresAt = Date.now() + LIFETIME_MS;
        const entries = { expiresAt };
        // Each SQLite value stays below the per-row limit, including on older runtimes.
        for (let offset = 0; offset < body.byteLength; offset += CHUNK_BYTES)
            entries[CHUNK_KEYS[offset / CHUNK_BYTES]] = body.slice(offset, offset + CHUNK_BYTES);

        // Schedule cleanup and save the manifest in one atomic batch.
        await Promise.all([storage.setAlarm(expiresAt), storage.put(entries)]);
        return expiresAt;
    }

    async read() {
        const entries = await this.ctx.storage.get(['expiresAt', ...CHUNK_KEYS]);
        const expiresAt = entries.get('expiresAt');
        if (expiresAt === undefined || Date.now() >= expiresAt)
            return null;

        const chunks = CHUNK_KEYS.map(key => entries.get(key)).filter(chunk => chunk !== undefined);
        if (chunks.length === 1)
            return chunks[0];
        return joinBytes(chunks, chunks.reduce((size, chunk) => size + chunk.byteLength, 0));
    }

    async alarm() {
        const storage = this.ctx.storage;
        const expiresAt = await storage.get('expiresAt');
        if (expiresAt === undefined)
            return;
        if (Date.now() < expiresAt) {
            await storage.setAlarm(expiresAt);
            return;
        }
        await storage.deleteAll();
    }
}

export default {
    async fetch(request, env) {
        const { pathname } = new URL(request.url);
        if (pathname === '/' && request.method === 'GET')
            return json({ service: 'PohonMC Share Codes' });

        const creating = pathname === SHARE_PATH;
        const code = pathname.startsWith(`${SHARE_PATH}/`) ? pathname.slice(SHARE_PATH.length + 1).toUpperCase() : '';
        if (!creating && !CODE_PATTERN.test(code))
            return json({ error: 'Not found.' }, 404);

        const method = creating ? 'POST' : 'GET';
        if (request.method !== method)
            return json({ error: 'Method not allowed.' }, 405, { Allow: method });

        try {
            const ip = request.headers.get('CF-Connecting-IP') || 'unknown';
            const { success } = await env.SHARE_RATE_LIMIT.limit({ key: `${method}:${ip}` });
            if (!success)
                return json({ error: 'Too many share requests. Try again later.' }, 429, { 'Retry-After': '60' });
            if (creating)
                return await createShare(request, env);

            const body = await env.SHARE_CODES.getByName(code).read();
            if (body === null)
                return json({ error: 'Share code is unknown or expired.' }, 404);
            return new Response(body, { headers: JSON_HEADERS });
        } catch (error) {
            console.error({ message: 'Share code request failed', method, error: error.name });
            return json({ error: 'Share service unavailable. Try again.' }, 503);
        }
    },
};
