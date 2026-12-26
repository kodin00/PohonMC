// SPDX-License-Identifier: GPL-3.0-only

import { createServer } from 'node:http';
import { clientGroup } from './limiter.mjs';
import { describeError, log } from './log.mjs';
import { handleRequest } from './service.mjs';

const OPTIONS = {
    headersTimeout: 10 * 1000,
    // The whole request, body included.
    requestTimeout: 60 * 1000,
    connectionsCheckingInterval: 5 * 1000,
    // Longer than Caddy keeps idle upstream connections (2 minutes), so it never reuses one that is being closed.
    keepAliveTimeout: 130 * 1000,
};
// A client that neither sends nor reads for this long is cut off.
const IDLE_MS = 60 * 1000;
const MAX_CONNECTIONS = 256;
// How long a client may take to read an answer.
const ANSWER_MS = 2 * 60 * 1000;
// Answers up to this size are always sent. Only stored manifests are larger, so a change is never made and then answered
// with an error.
const SMALL_ANSWER = 64 * 1024;
// How long a client may keep sending a body nobody reads after it got its answer.
const DISCARD_MS = 5 * 1000;

// The Host header is not used, so a fixed origin stands in for it. Null when the target makes no sense.
function requestUrl(target) {
    return URL.parse(target.startsWith('/') ? `http://localhost${target}` : target)?.href ?? null;
}

function toRequest(incoming, url) {
    const { headers } = incoming;
    const hasBody = headers['transfer-encoding'] !== undefined || Number(headers['content-length'] ?? 0) > 0;
    return {
        method: incoming.method,
        url,
        headers: { get: name => headers[name.toLowerCase()] ?? null },
        // Leaving the loop early must not cut the connection: the client still has to get its answer.
        body: hasBody ? incoming.iterator({ destroyOnReturn: false }) : null,
    };
}

// Reads and drops the rest of the body. Closing right away could reset the connection before the client has the answer.
function discardBody(incoming) {
    if (incoming.complete || incoming.destroyed)
        return;
    const timer = setTimeout(() => {
        if (!incoming.complete)
            incoming.destroy();
    }, DISCARD_MS);
    incoming.once('close', () => clearTimeout(timer));
    incoming.resume();
}

async function respond(incoming, outgoing, context, server) {
    const url = requestUrl(incoming.url);
    const response = url === null
        ? Response.json({ error: 'Bad request.' }, { status: 400 })
        : await handleRequest(toRequest(incoming, url), context);
    const body = Buffer.from(await response.arrayBuffer());
    if (outgoing.destroyed)
        return;

    // The answer stays in memory until the client has read it.
    const client = clientGroup(incoming.headers['x-real-ip']);
    const cost = body.byteLength > SMALL_ANSWER ? body.byteLength : 0;
    if (!context.downloads.take(client, cost)) {
        outgoing.writeHead(503, { 'Content-Type': 'application/json', 'Retry-After': '60', Connection: 'close' });
        outgoing.end('{"error":"The share service is busy. Try again."}');
        discardBody(incoming);
        return;
    }
    const timer = setTimeout(() => outgoing.destroy(), ANSWER_MS);
    outgoing.once('close', () => {
        clearTimeout(timer);
        context.downloads.release(client, cost);
    });

    outgoing.statusCode = response.status;
    outgoing.setHeaders(response.headers);
    if (!server.listening)
        outgoing.setHeader('Connection', 'close');
    outgoing.end(body);
    discardBody(incoming);
}

// The HTTP server, not listening yet. `context` is what handleRequest takes.
export function createShareServer(context) {
    const server = createServer(OPTIONS, (incoming, outgoing) => {
        respond(incoming, outgoing, context, server).catch(error => {
            log('Could not answer a request', describeError(error));
            outgoing.destroy();
        });
    });
    server.setTimeout(IDLE_MS);
    server.maxConnections = MAX_CONNECTIONS;
    return server;
}
