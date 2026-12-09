// SPDX-License-Identifier: GPL-3.0-only

// Share manifest validation, SPEC.md section 3. Pure: no Worker imports, so Node can test it.

const LOADERS = ['fabric-loader', 'quilt-loader', 'forge', 'neoforge'];
const DOWNLOAD_HOSTS = new Set(['cdn.modrinth.com', 'edge.forgecdn.net', 'mediafilez.forgecdn.net', 'media.forgecdn.net']);
const ENV_SIDES = ['required', 'optional', 'unsupported'];
const REQUIREMENTS = ['required', 'optional', 'unknown'];
const MAX_FILES = 5000;
const VERSION_PATTERN = /^[A-Za-z0-9][A-Za-z0-9._+-]{0,127}$/;
const ADDRESS_PATTERN = /^[a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?(\.[a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?)+(:[0-9]{1,5})?$/;
const SHA512_PATTERN = /^[0-9a-f]{128}$/;
const FILENAME_PATTERN = /^[^<>:"/\\|?*!\p{Cc}]+\.(jar|zip|litemod|nilmod)(\.disabled)?$/iu;
const DOWNLOADABLE_PATTERN = /\.(jar|zip|litemod)(\.disabled)?$/i;
const RESERVED_NAME_PATTERN = /^(con|prn|aux|nul|com[1-9]|lpt[1-9])(\.|$)/i;
const CONTROL_PATTERN = /[\x00-\x1f\x7f-\x9f]/;

class ManifestError extends Error {}

function fail(reason) {
    throw new ManifestError(reason);
}

function isObject(value) {
    return value !== null && typeof value === 'object' && !Array.isArray(value);
}

// 1 to maxLength characters (code points), no control characters.
function validText(value, maxLength) {
    return typeof value === 'string' && value.length > 0 && value.length <= maxLength * 2
        && value.isWellFormed() && [...value].length <= maxLength && !CONTROL_PATTERN.test(value);
}

function validAddress(address) {
    if (typeof address !== 'string' || address.length > 253 || !ADDRESS_PATTERN.test(address))
        return false;

    const colon = address.indexOf(':');
    if (colon !== -1) {
        const port = Number(address.slice(colon + 1));
        if (port < 1 || port > 65535)
            return false;
    }

    // A host name never ends in an all-numeric label, so this refuses IPv4 addresses.
    const host = colon === -1 ? address : address.slice(0, colon);
    return !/^[0-9]+$/.test(host.slice(host.lastIndexOf('.') + 1));
}

function validDownload(downloads) {
    if (!Array.isArray(downloads) || downloads.length !== 1 || typeof downloads[0] !== 'string')
        return false;

    const raw = downloads[0];
    if (/[\s\x00-\x1f\x7f-\x9f\\#]|%(?![0-9a-f]{2})/i.test(raw))
        return false;

    let url;
    try {
        url = new URL(raw);
    } catch {
        return false;
    }
    return url.protocol === 'https:' && DOWNLOAD_HOSTS.has(url.hostname) && raw.startsWith(`https://${url.hostname}/`)
        && url.port === '' && url.username === '' && url.password === '' && url.hash === '';
}

function checkEnv(env, formatVersion) {
    if (!isObject(env))
        fail('env must be an object');

    if (formatVersion === 1) {
        if (Object.keys(env).length > 0 && (env.client !== 'required' || !['required', 'unsupported'].includes(env.server)))
            fail('invalid env');
        return;
    }

    for (const side of ['client', 'server']) {
        if (Object.hasOwn(env, side) && !ENV_SIDES.includes(env[side]))
            fail(`invalid env.${side}`);
    }
    if (env.client === 'unsupported' && env.server === 'unsupported')
        fail('env cannot be unsupported on both sides');
}

function checkFile(file, paths, formatVersion) {
    if (!isObject(file))
        fail('file must be an object');
    if (typeof file.path !== 'string' || !file.path.startsWith('mods/'))
        fail('invalid path');

    const filename = file.path.slice('mods/'.length);
    if (!FILENAME_PATTERN.test(filename) || filename.startsWith('.') || filename.includes('..')
        || RESERVED_NAME_PATTERN.test(filename))
        fail('invalid path');

    const lowerPath = file.path.toLowerCase();
    if (paths.has(lowerPath))
        fail('duplicate path');
    paths.add(lowerPath);

    if (Object.hasOwn(file, 'pohonManualDownload')) {
        if (file.pohonManualDownload !== true || Object.hasOwn(file, 'downloads') || Object.hasOwn(file, 'hashes'))
            fail('a manual file has no downloads or hashes');
    } else {
        if (!DOWNLOADABLE_PATTERN.test(filename))
            fail('this file type cannot be downloadable');
        if (!isObject(file.hashes) || typeof file.hashes.sha512 !== 'string' || !SHA512_PATTERN.test(file.hashes.sha512))
            fail('invalid sha512');
        if (!validDownload(file.downloads))
            fail('invalid download URL');
    }

    if (Object.hasOwn(file, 'env'))
        checkEnv(file.env, formatVersion);
    if (Object.hasOwn(file, 'pohonServerRequirement') && !REQUIREMENTS.includes(file.pohonServerRequirement))
        fail('invalid pohonServerRequirement');
    for (const key of ['name', 'version']) {
        if (Object.hasOwn(file, key) && !validText(file[key], 256))
            fail(`invalid ${key}`);
    }
    if (Object.hasOwn(file, 'fileSize') && !(Number.isSafeInteger(file.fileSize) && file.fileSize >= 0))
        fail('invalid fileSize');
}

function checkManifest(manifest) {
    if (!isObject(manifest))
        fail('manifest must be an object');
    if (manifest.formatVersion !== 1 && manifest.formatVersion !== 2)
        fail('formatVersion must be 1 or 2');
    if (manifest.game !== 'minecraft')
        fail('game must be minecraft');
    if (!validText(manifest.name, 256))
        fail('invalid name');

    const { dependencies } = manifest;
    if (!isObject(dependencies) || !Object.hasOwn(dependencies, 'minecraft'))
        fail('dependencies must include minecraft');
    let loaders = 0;
    for (const [name, version] of Object.entries(dependencies)) {
        if (name !== 'minecraft' && !LOADERS.includes(name))
            fail('unknown dependency');
        if (name !== 'minecraft' && ++loaders > 1)
            fail('at most one loader');
        if (typeof version !== 'string' || !VERSION_PATTERN.test(version) || version.includes('..'))
            fail(`invalid ${name} version`);
    }

    if (Object.hasOwn(manifest, 'pohonServer')) {
        const server = manifest.pohonServer;
        if (!isObject(server) || !validText(server.name, 64) || !validAddress(server.address))
            fail('invalid pohonServer');
    }

    if (!Array.isArray(manifest.files) || manifest.files.length > MAX_FILES)
        fail('files must be an array of at most 5000');
    const paths = new Set();
    for (const [index, file] of manifest.files.entries()) {
        try {
            checkFile(file, paths, manifest.formatVersion);
        } catch (error) {
            if (error instanceof ManifestError)
                fail(`files[${index}]: ${error.message}`);
            throw error;
        }
    }
}

// Returns null when the manifest is valid, otherwise a short reason without any manifest content.
export function validateManifest(manifest) {
    try {
        checkManifest(manifest);
        return null;
    } catch (error) {
        if (error instanceof ManifestError)
            return error.message;
        throw error;
    }
}
