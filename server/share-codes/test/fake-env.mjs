// SPDX-License-Identifier: GPL-3.0-only

import { readFileSync } from 'node:fs';
import { ShareStore } from '../store.mjs';

export const SERVICE_TOKEN = 'test-service-token';

// In-memory stand-in for a Durable Object's `ctx.storage`.
export class FakeStorage {
    data = new Map();
    alarm = null;

    async get(keys) {
        if (typeof keys === 'string')
            return this.data.get(keys);
        return new Map(keys.filter(key => this.data.has(key)).map(key => [key, this.data.get(key)]));
    }

    async put(entries) {
        for (const [key, value] of Object.entries(entries))
            this.data.set(key, value);
    }

    async delete(keys) {
        for (const key of keys)
            this.data.delete(key);
    }

    async deleteAll() {
        this.data.clear();
        this.alarm = null;
    }

    async setAlarm(time) {
        this.alarm = time;
    }
}

export function fakeEnv({ token = SERVICE_TOKEN, limited = false } = {}) {
    const storages = new Map();
    const env = {
        storages,
        limitCalls: [],
        SHARE_SERVICE_TOKEN: token,
        SHARE_RATE_LIMIT: {
            limit: async options => {
                env.limitCalls.push(options.key);
                return { success: !limited };
            },
        },
        SHARE_CODES: {
            getByName(name) {
                if (!storages.has(name))
                    storages.set(name, new FakeStorage());
                return new ShareStore(storages.get(name));
            },
        },
    };
    return env;
}

export function fixture(name) {
    return readFileSync(new URL(`../fixtures/${name}.json`, import.meta.url), 'utf8');
}
