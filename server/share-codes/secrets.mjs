// SPDX-License-Identifier: GPL-3.0-only

// Secret handling: hashing, comparing and making the service token and the write secrets. Pure Web Crypto.

const encoder = new TextEncoder();

export function base64url(bytes) {
    let binary = '';
    for (const byte of bytes)
        binary += String.fromCharCode(byte);
    return btoa(binary).replaceAll('+', '-').replaceAll('/', '_').replaceAll('=', '');
}

// SHA-256 of a text, base64url without padding. Fixed length, so comparing two of them leaks nothing about the inputs.
export async function digest(text) {
    return base64url(new Uint8Array(await crypto.subtle.digest('SHA-256', encoder.encode(text))));
}

// Constant time for equal-length strings, which digests always are.
export function equalDigests(a, b) {
    if (typeof a !== 'string' || typeof b !== 'string' || a.length !== b.length)
        return false;

    let difference = 0;
    for (let index = 0; index < a.length; ++index)
        difference |= a.charCodeAt(index) ^ b.charCodeAt(index);
    return difference === 0;
}

// 32 random bytes, base64url without padding.
export function newWriteSecret() {
    return base64url(crypto.getRandomValues(new Uint8Array(32)));
}

export function bearerToken(header) {
    const match = /^Bearer +(\S+)$/i.exec(header ?? '');
    return match ? match[1] : null;
}

// True when the request carries the service token `expected`; never when that is unset or empty. Both sides are hashed
// before comparing.
export async function hasServiceToken(request, expected) {
    const provided = bearerToken(request.headers.get('Authorization'));
    if (typeof expected !== 'string' || expected === '' || provided === null)
        return false;
    return equalDigests(await digest(provided), await digest(expected));
}
