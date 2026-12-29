// SPDX-License-Identifier: GPL-3.0-only

// Entry point. The environment variables are described in README.md.

import { readdirSync, rmSync } from 'node:fs';
import { join } from 'node:path';
import { setImmediate } from 'node:timers/promises';
import { createShareServer } from './http.mjs';
import { createLimits } from './limiter.mjs';
import { describeError, log } from './log.mjs';
import { ShareStore, TEMPORARY_BACKUP_PREFIX, databasePath } from './store.mjs';

const HOST = '0.0.0.0';
const MIB = 1024 * 1024;
const SWEEP_INTERVAL_MS = 10 * 60 * 1000;
// Below the 10 seconds Docker waits before it kills the container.
const SHUTDOWN_MS = 8 * 1000;

function integerSetting(name, fallback, minimum, maximum) {
    const text = process.env[name] || String(fallback);
    const value = Number(text);
    if (!/^[0-9]+$/.test(text) || value < minimum || value > maximum) {
        log(`${name} must be a whole number from ${minimum} to ${maximum}`);
        process.exit(1);
    }
    return value;
}

function openStore(dataDir, maxBytes) {
    try {
        for (const name of readdirSync(dataDir)) {
            if (name.startsWith(TEMPORARY_BACKUP_PREFIX))
                rmSync(join(dataDir, name));
        }
        return new ShareStore(databasePath(dataDir), { maxBytes });
    } catch (error) {
        // No request has arrived yet, so the message cannot quote input, and it is what says why.
        log('Could not open the database', { ...describeError(error), reason: error.message });
        process.exit(1);
    }
}

process.umask(0o077);
const port = integerSetting('PORT', 8080, 0, 65535);
const maxStorageMiB = integerSetting('SHARE_MAX_STORAGE_MB', 1024, 1, 1024 * 1024);
const store = openStore(process.env.DATA_DIR || '/data', maxStorageMiB * MIB);
// A token read from a file with Windows line endings ends in a carriage return, which no request can send.
const serviceToken = process.env.SHARE_SERVICE_TOKEN?.trim();
const server = createShareServer({
    store,
    ...createLimits(),
    serviceToken,
});
let stopping = false;
let sweeping = false;

async function sweep() {
    if (sweeping)
        return;
    sweeping = true;
    try {
        let total = 0;
        // Other requests get their turn between two steps.
        while (!stopping) {
            const deleted = store.sweep();
            if (deleted === 0)
                break;
            total += deleted;
            await setImmediate();
        }
        if (total > 0)
            log('Deleted expired snapshots', { count: total });
    } catch (error) {
        log('Could not delete expired snapshots', describeError(error));
    } finally {
        sweeping = false;
    }
}

function stop(signal) {
    if (stopping)
        return;
    stopping = true;
    log('Stopping', { signal });
    clearInterval(sweepTimer);
    setTimeout(() => server.closeAllConnections(), SHUTDOWN_MS).unref();
    server.close(() => {
        store.close();
        log('Stopped');
    });
}

const sweepTimer = setInterval(sweep, SWEEP_INTERVAL_MS);
process.on('SIGTERM', stop);
process.on('SIGINT', stop);
server.on('error', error => {
    log('Could not listen', { ...describeError(error), port });
    process.exit(1);
});
await sweep();
if (!stopping) {
    server.listen(port, HOST, () => {
        log('Listening', {
            port: server.address().port,
            maxStorageMiB,
            serviceToken: serviceToken ? 'set' : 'not set',
        });
    });
}
