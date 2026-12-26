// SPDX-License-Identifier: GPL-3.0-only

import { isIP } from 'node:net';

const MIB = 1024 * 1024;
const LIMIT = 30;
const PERIOD_MS = 60 * 1000;
const MAX_KEYS = 50000;

// The eight hexadecimal groups of an IPv6 address. The URL parser does the canonicalization.
function ipv6Groups(address) {
    const [head, tail] = new URL(`http://[${address}]`).hostname.slice(1, -1).split('::');
    const left = head === '' ? [] : head.split(':');
    if (tail === undefined)
        return left;
    const right = tail === '' ? [] : tail.split(':');
    return [...left, ...Array(8 - left.length - right.length).fill('0'), ...right];
}

// Who a request counts against: an IPv4 address, or the /64 of an IPv6 address, since one customer usually gets at
// least that much. Everything that is not a single valid address shares one bucket.
export function clientGroup(address) {
    const version = isIP(address ?? '');
    if (version === 4)
        return address;
    if (version !== 6 || address.includes('%'))
        return 'unknown';

    const groups = ipv6Groups(address);
    if (groups.slice(0, 5).every(group => group === '0') && groups[5] === 'ffff') {
        const [high, low] = [parseInt(groups[6], 16), parseInt(groups[7], 16)];
        return [high >> 8, high & 255, low >> 8, low & 255].join('.');
    }
    return `${groups.slice(0, 4).join(':')}::/64`;
}

// Fixed windows of `period` ms that allow each key `limit` requests, or units of something else, in memory.
export class RateLimiter {
    // Every window is as long as the others and is inserted when it starts, so the map is ordered by expiry.
    #windows = new Map();

    constructor({ limit = LIMIT, period = PERIOD_MS, maxKeys = MAX_KEYS } = {}) {
        this.limit = limit;
        this.period = period;
        this.maxKeys = maxKeys;
    }

    get size() {
        return this.#windows.size;
    }

    // Whether allow() would say yes, without counting anything.
    hasRoom(key, cost = 1) {
        const current = this.#windows.get(key);
        const count = current !== undefined && current.expiresAt > performance.now() ? current.count : 0;
        return count + cost <= this.limit;
    }

    // Counts a request, or `cost` units. False when the key is over its limit.
    allow(key, cost = 1) {
        const now = performance.now();
        for (const [oldKey, { expiresAt }] of this.#windows) {
            if (expiresAt > now)
                break;
            this.#windows.delete(oldKey);
        }

        const current = this.#windows.get(key);
        if (current !== undefined) {
            current.count += cost;
            return current.count <= this.limit;
        }

        // Full of live windows: forget the one that would end first.
        if (this.#windows.size >= this.maxKeys)
            this.#windows.delete(this.#windows.keys().next().value);
        this.#windows.set(key, { count: cost, expiresAt: now + this.period });
        return cost <= this.limit;
    }
}

// Bytes held in memory for slow clients: at most `total`, and at most `perClient` for one of them.
export class MemoryBudget {
    #used = 0;
    #clients = new Map();

    constructor({ total = 64 * MIB, perClient = 8 * MIB } = {}) {
        this.total = total;
        this.perClient = perClient;
    }

    get used() {
        return this.#used;
    }

    // False, and nothing is taken, when there is no room.
    take(client, bytes) {
        const held = this.#clients.get(client) ?? 0;
        if (this.#used + bytes > this.total || held + bytes > this.perClient)
            return false;
        this.#used += bytes;
        this.#clients.set(client, held + bytes);
        return true;
    }

    release(client, bytes) {
        const held = (this.#clients.get(client) ?? 0) - bytes;
        this.#used -= bytes;
        if (held > 0)
            this.#clients.set(client, held);
        else
            this.#clients.delete(client);
    }
}

// Everything handleRequest and the HTTP server limit, with the production values.
export function createLimits() {
    return {
        limiter: new RateLimiter(),
        // Bytes of snapshots a client may store per day. Without it one client fills the storage in minutes.
        quota: new RateLimiter({ limit: 64 * MIB, period: 24 * 60 * 60 * 1000 }),
        uploads: new MemoryBudget(),
        downloads: new MemoryBudget(),
    };
}
