// SPDX-License-Identifier: GPL-3.0-only

// The image's HEALTHCHECK: exits with 0 when the service says it is healthy.

try {
    const response = await fetch(`http://127.0.0.1:${process.env.PORT || 8080}/healthz`, { signal: AbortSignal.timeout(4000) });
    process.exitCode = response.ok ? 0 : 1;
} catch {
    process.exitCode = 1;
}
