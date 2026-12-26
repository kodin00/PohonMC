// SPDX-License-Identifier: GPL-3.0-only

// One JSON object per line. Never pass codes, manifests, tokens, write secrets or client addresses.
export function log(message, details = {}) {
    console.log(JSON.stringify({ time: new Date().toISOString(), message, ...details }));
}

// What is safe to log about an error. Not its message, which could quote input.
export function describeError(error) {
    return { error: error?.name, code: error?.code, sqlite: error?.errcode };
}
