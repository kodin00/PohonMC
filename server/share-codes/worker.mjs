// SPDX-License-Identifier: GPL-3.0-only

import { DurableObject } from 'cloudflare:workers';
import { handleRequest } from './service.mjs';
import { ShareStore } from './store.mjs';

// One Durable Object per share code; all logic lives in ShareStore so Node can test it.
export class ShareCode extends DurableObject {
    constructor(ctx, env) {
        super(ctx, env);
        this.store = new ShareStore(ctx.storage);
    }

    create(body, kind, secretHash) {
        return this.store.create(body, kind, secretHash);
    }

    read() {
        return this.store.read();
    }

    replace(body, secretHash) {
        return this.store.replace(body, secretHash);
    }

    remove(secretHash) {
        return this.store.remove(secretHash);
    }

    alarm() {
        return this.store.alarm();
    }
}

export default {
    fetch: handleRequest,
};
