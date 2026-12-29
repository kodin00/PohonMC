// SPDX-License-Identifier: GPL-3.0-only

// Checks for the site in docs/. Run with: node --test scripts/website.test.mjs

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';
import { runInNewContext } from 'node:vm';

const read = path => readFileSync(new URL(`../${path}`, import.meta.url), 'utf8');

// Runs docs/downloads.js against a minimal document and the given fetch, and returns every element it created.
async function renderDownloadPage(fetch) {
    const elements = [];
    const createElement = tag => {
        const element = { tag, children: [], textContent: '', append(...nodes) { this.children.push(...nodes); } };
        elements.push(element);
        return element;
    };
    const byId = { 'download-status': createElement('p'), 'download-list': createElement('div') };
    runInNewContext(read('docs/downloads.js'), { fetch, document: { createElement, getElementById: id => byId[id] } });
    await new Promise(resolve => setImmediate(resolve));
    return { elements, status: byId['download-status'] };
}

test('a failed release lookup still offers a way to download', async () => {
    const { status } = await renderDownloadPage(async () => ({ ok: false, status: 403 }));
    assert.match(status.textContent, /Could not load installer downloads/);
    const link = status.children.find(child => child.tag === 'a');
    assert.equal(link?.href, 'https://github.com/kodin00/PohonMC/releases');
    assert.ok(link.textContent);
});
