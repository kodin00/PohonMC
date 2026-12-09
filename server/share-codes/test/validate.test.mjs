// SPDX-License-Identifier: GPL-3.0-only

import assert from 'node:assert/strict';
import { readdirSync, readFileSync } from 'node:fs';
import { test } from 'node:test';
import { validateManifest } from '../validate.mjs';

const fixtures = new URL('../fixtures/', import.meta.url);
const expectations = JSON.parse(readFileSync(new URL('expectations.json', fixtures), 'utf8'));
const names = readdirSync(fixtures).filter(name => name.endsWith('.json') && name !== 'expectations.json');

function load(name) {
    return JSON.parse(readFileSync(new URL(`${name}.json`, fixtures), 'utf8'));
}

test('every fixture has an expectation and the other way round', () => {
    assert.deepEqual(names.map(name => name.replace(/\.json$/, '')).sort(), Object.keys(expectations).sort());
});

for (const [name, expectation] of Object.entries(expectations)) {
    test(`fixture ${name} is ${expectation.valid ? 'valid' : 'invalid'}`, () => {
        const reason = validateManifest(load(name));
        if (expectation.valid)
            assert.equal(reason, null);
        else
            assert.equal(typeof reason, 'string');
    });
}

const HASH = 'a'.repeat(128);

function manifest(changes = {}) {
    return {
        formatVersion: 2,
        game: 'minecraft',
        name: 'Test',
        dependencies: { minecraft: '1.21.1', 'fabric-loader': '0.16.10' },
        files: [],
        ...changes,
    };
}

function file(changes = {}) {
    return {
        path: 'mods/x.jar',
        hashes: { sha512: HASH },
        downloads: ['https://cdn.modrinth.com/data/A/versions/B/x.jar'],
        ...changes,
    };
}

function withFile(changes) {
    return manifest({ files: [file(changes)] });
}

function valid(value) {
    assert.equal(validateManifest(value), null);
}

function invalid(value) {
    assert.equal(typeof validateManifest(value), 'string');
}

test('top level', () => {
    valid(manifest());
    valid(manifest({ formatVersion: 1 }));
    for (const formatVersion of [0, 3, '2', undefined])
        invalid(manifest({ formatVersion }));
    invalid(manifest({ game: 'terraria' }));
    invalid(manifest({ files: 'none' }));
    invalid(manifest({ files: Array.from({ length: 5001 }, (_, i) => ({ path: `mods/${i}.jar`, pohonManualDownload: true })) }));
    valid(manifest({ files: Array.from({ length: 5000 }, (_, i) => ({ path: `mods/${i}.jar`, pohonManualDownload: true })) }));
    for (const value of [null, [], 'x', 1])
        invalid(value);
});

test('name', () => {
    valid(manifest({ name: 'x'.repeat(256) }));
    invalid(manifest({ name: 'x'.repeat(257) }));
    invalid(manifest({ name: '' }));
    invalid(manifest({ name: 'a\nb' }));
    invalid(manifest({ name: 'a\u0000b' }));
    invalid(manifest({ name: 5 }));
    valid(manifest({ name: '\u{1F332}'.repeat(256) }));
});

test('dependencies', () => {
    valid(manifest({ dependencies: { minecraft: '1.21.1' } }));
    for (const loader of ['fabric-loader', 'quilt-loader', 'forge', 'neoforge'])
        valid(manifest({ dependencies: { minecraft: '1.21.1', [loader]: '1.0.0+build.1' } }));
    invalid(manifest({ dependencies: { 'fabric-loader': '0.16.10' } }));
    invalid(manifest({ dependencies: { minecraft: '1.21.1', forge: '1', neoforge: '2' } }));
    invalid(manifest({ dependencies: { minecraft: '1.21.1', optifine: '1' } }));
    invalid(manifest({ dependencies: { minecraft: '1..2' } }));
    invalid(manifest({ dependencies: { minecraft: '-1' } }));
    invalid(manifest({ dependencies: { minecraft: 'a'.repeat(129) } }));
    valid(manifest({ dependencies: { minecraft: 'a'.repeat(128) } }));
    invalid(manifest({ dependencies: { minecraft: 1 } }));
    invalid(manifest({ dependencies: [] }));
});

test('pohonServer', () => {
    const server = address => manifest({ pohonServer: { name: 'S', address } });
    valid(server('myserver.example.id'));
    valid(server('play.example.id:25565'));
    valid(server('a-b.c-d.example.id:1'));
    valid(server('example.id:65535'));
    for (const address of ['10.0.0.1', '10.0.0.1:25565', '1.2.3.4', 'localhost', 'Example.ID', 'example.id:0', 'example.id:65536',
        'example.id:123456', 'example.id:', '-a.example.id', 'a-.example.id', '[::1]:25565', 'a..b', 'example.id/path',
        'user@example.id', 'example.id.1', `${'a'.repeat(64)}.id`, `${'a.'.repeat(130)}id`, '', 5])
        invalid(server(address));
    invalid(manifest({ pohonServer: { name: '', address: 'example.id' } }));
    invalid(manifest({ pohonServer: { name: 'x'.repeat(65), address: 'example.id' } }));
    valid(manifest({ pohonServer: { name: 'x'.repeat(64), address: 'example.id' } }));
    invalid(manifest({ pohonServer: { name: 'S' } }));
    invalid(manifest({ pohonServer: 'example.id' }));
    invalid(manifest({ pohonServer: null }));
});

test('paths', () => {
    valid(withFile({ path: 'mods/x.zip' }));
    valid(withFile({ path: 'mods/x.litemod' }));
    valid(withFile({ path: 'mods/x.jar.disabled' }));
    valid(withFile({ path: 'mods/X.JAR' }));
    for (const path of ['x.jar', 'config/x.jar', 'mods/', 'mods/x.txt', 'mods/x.jar.bak', 'mods/.x.jar', 'mods/../x.jar', 'mods/a..b.jar',
        'mods/sub/x.jar', 'mods/sub\\x.jar', 'mods/a:b.jar', 'mods/a*b.jar', 'mods/a?b.jar', 'mods/a<b.jar', 'mods/a"b.jar',
        'mods/a|b.jar', 'mods/a!b.jar', 'mods/a\u0001b.jar', 'mods/con.jar', 'mods/NUL.jar', 'mods/com1.jar', 'mods/lpt9.zip', 5])
        invalid(withFile({ path }));
    valid(withFile({ path: 'mods/console.jar' }));
});

test('paths are unique case-insensitively', () => {
    invalid(manifest({ files: [file({ path: 'mods/a.jar' }), file({ path: 'mods/A.JAR' })] }));
    valid(manifest({ files: [file({ path: 'mods/a.jar' }), file({ path: 'mods/b.jar' })] }));
});

test('downloadable files', () => {
    for (const host of ['cdn.modrinth.com', 'edge.forgecdn.net', 'mediafilez.forgecdn.net', 'media.forgecdn.net'])
        valid(withFile({ downloads: [`https://${host}/files/x.jar`] }));
    for (const url of ['http://cdn.modrinth.com/x.jar', 'https://example.com/x.jar', 'https://cdn.modrinth.com:8443/x.jar',
        'https://user@cdn.modrinth.com/x.jar', 'https://user:pw@cdn.modrinth.com/x.jar', 'https://cdn.modrinth.com/x.jar#frag',
        'https://CDN.MODRINTH.COM/x.jar', 'https://cdn.modrinth.com.evil.test/x.jar', 'https://evilcdn.modrinth.com/x.jar',
        'https://cdn.modrinth.com', 'https://cdn.modrinth.com/a b.jar', 'https://cdn.modrinth.com/a\\b.jar',
        'https://cdn.modrinth.com/%zz.jar', '//cdn.modrinth.com/x.jar', 'ftp://cdn.modrinth.com/x.jar', 'not a url', 5])
        invalid(withFile({ downloads: [url] }));
    valid(withFile({ downloads: ['https://cdn.modrinth.com/a%20b.jar'] }));
    invalid(withFile({ downloads: [] }));
    invalid(withFile({ downloads: ['https://cdn.modrinth.com/a.jar', 'https://cdn.modrinth.com/b.jar'] }));
    invalid(withFile({ downloads: 'https://cdn.modrinth.com/a.jar' }));
    invalid(withFile({ downloads: undefined }));
    invalid(withFile({ hashes: undefined }));
    invalid(withFile({ hashes: {} }));
    invalid(withFile({ hashes: { sha512: 'a'.repeat(127) } }));
    invalid(withFile({ hashes: { sha512: 'a'.repeat(129) } }));
    invalid(withFile({ hashes: { sha512: 'A'.repeat(128) } }));
    invalid(withFile({ hashes: { sha512: 'g'.repeat(128) } }));
    invalid(withFile({ path: 'mods/x.nilmod' }));
});

test('manual files', () => {
    const manual = changes => manifest({ files: [{ path: 'mods/x.jar', pohonManualDownload: true, ...changes }] });
    valid(manual({}));
    valid(manual({ path: 'mods/x.nilmod' }));
    valid(manual({ name: 'Private' }));
    invalid(manual({ hashes: { sha512: HASH } }));
    invalid(manual({ downloads: ['https://cdn.modrinth.com/x.jar'] }));
    invalid(manual({ pohonManualDownload: false }));
    invalid(manual({ pohonManualDownload: 'true' }));
});

test('env in format version 2', () => {
    valid(withFile({ env: {} }));
    valid(withFile({ env: { client: 'optional' } }));
    valid(withFile({ env: { server: 'optional' } }));
    valid(withFile({ env: { client: 'unsupported', server: 'required' } }));
    valid(withFile({ env: { client: 'optional', server: 'optional' } }));
    valid(withFile({ env: { client: 'required', server: 'unsupported' } }));
    invalid(withFile({ env: { client: 'unsupported', server: 'unsupported' } }));
    invalid(withFile({ env: { client: 'maybe' } }));
    invalid(withFile({ env: { server: 5 } }));
    invalid(withFile({ env: [] }));
    invalid(withFile({ env: 'required' }));
    invalid(withFile({ env: null }));
});

test('env in format version 1', () => {
    const v1 = env => ({ ...withFile({ env }), formatVersion: 1 });
    valid(v1({}));
    valid(v1({ client: 'required', server: 'required' }));
    valid(v1({ client: 'required', server: 'unsupported' }));
    invalid(v1({ client: 'unsupported', server: 'required' }));
    invalid(v1({ client: 'optional', server: 'required' }));
    invalid(v1({ client: 'required', server: 'optional' }));
    invalid(v1({ client: 'required' }));
});

test('optional file fields', () => {
    for (const value of ['required', 'optional', 'unknown'])
        valid(withFile({ pohonServerRequirement: value }));
    invalid(withFile({ pohonServerRequirement: 'always' }));
    valid(withFile({ name: 'x'.repeat(256), version: 'x'.repeat(256) }));
    invalid(withFile({ name: '' }));
    invalid(withFile({ name: 'x'.repeat(257) }));
    invalid(withFile({ version: 'a\u0007' }));
    invalid(withFile({ name: 5 }));
    valid(withFile({ fileSize: 0 }));
    valid(withFile({ fileSize: 123456 }));
    for (const fileSize of [-1, 1.5, '1', null, Number.MAX_SAFE_INTEGER + 1])
        invalid(withFile({ fileSize }));
});

test('reasons never echo manifest content', () => {
    const reason = validateManifest(withFile({ path: 'mods/secret-name!.jar' }));
    assert.match(reason, /^files\[0\]: /);
    assert.doesNotMatch(reason, /secret/);
});
