// SPDX-License-Identifier: GPL-3.0-only

import { isIP } from 'node:net';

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

// Fixed windows of `period` ms with at most `limit` requests per key, in memory.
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

    // Counts a request. False when the key is over its limit.
    allow(key) {
        const now = performance.now();
        for (const [oldKey, { expiresAt }] of this.#windows) {
            if (expiresAt > now)
                break;
            this.#windows.delete(oldKey);
        }

        const current = this.#windows.get(key);
        if (current !== undefined)
            return ++current.count <= this.limit;

        // Full of live windows: forget the one that would end first.
        if (this.#windows.size >= this.maxKeys)
            this.#windows.delete(this.#windows.keys().next().value);
        this.#windows.set(key, { count: 1, expiresAt: now + this.period });
        return true;
    }
}
