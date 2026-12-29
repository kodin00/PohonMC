// SPDX-License-Identifier: GPL-3.0-only

// Writes a consistent copy of the database to standard output, also while the service runs. README.md has the commands.
// The copy is only good when this exits with 0.

import { createReadStream, createWriteStream, fstatSync, rmSync } from 'node:fs';
import { join } from 'node:path';
import { Database } from 'node:sqlite';
import { pipeline } from 'node:stream/promises';
import { TEMPORARY_BACKUP_PREFIX, databasePath } from './store.mjs';

if (process.stdout.isTTY) {
    console.error('Redirect the output to a file.');
    process.exit(1);
}

process.umask(0o077);
const dataDir = process.env.DATA_DIR || '/data';
const temporary = join(dataDir, `${TEMPORARY_BACKUP_PREFIX}${crypto.randomUUID()}.db`);
try {
    // One read transaction: requests go on during the copy, and none of their changes ends up in it half.
    const source = new Database(databasePath(dataDir), { readOnly: true, timeout: 5000 });
    source.prepare('VACUUM INTO ?').run(temporary);
    source.close();

    const copy = new Database(temporary, { readOnly: true });
    const { quick_check: result } = copy.prepare('PRAGMA quick_check(1)').get();
    copy.close();
    if (result !== 'ok')
        throw new Error('The copy is damaged');

    // For a file, process.stdout drops the rest of a write which only partly fits; a file stream writes it or fails.
    const output = fstatSync(1).isFile() ? createWriteStream(null, { fd: 1, autoClose: false }) : process.stdout;
    await pipeline(createReadStream(temporary), output);
} catch (error) {
    console.error(`Backup failed: ${error.message}`);
    process.exitCode = 1;
} finally {
    // A copy which ran out of room also leaves its rollback journal.
    for (const suffix of ['', '-journal'])
        rmSync(temporary + suffix, { force: true });
}
