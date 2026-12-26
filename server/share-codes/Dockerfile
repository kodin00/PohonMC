# SPDX-License-Identifier: GPL-3.0-only

# Node 26 is the active LTS line. Dependabot moves the digest, in both FROM lines.

# Runs on the build machine, so the image for the other architecture needs no emulation.
FROM --platform=$BUILDPLATFORM node:26-trixie-slim@sha256:a74d637856659a6f5bb7e8e815a0c9c0be1901711ae0d0279c1e8a53e8d0c27e AS directories
RUN mkdir -p /out/data

FROM node:26-trixie-slim@sha256:a74d637856659a6f5bb7e8e815a0c9c0be1901711ae0d0279c1e8a53e8d0c27e
LABEL org.opencontainers.image.title="PohonMC share codes" \
      org.opencontainers.image.source="https://github.com/kodin00/PohonMC" \
      org.opencontainers.image.licenses="GPL-3.0-only"
ENV NODE_ENV=production PORT=8080 DATA_DIR=/data
# A new named volume takes its owner from this directory.
COPY --from=directories --chown=1000:1000 /out/ /
WORKDIR /app
COPY *.mjs ./
USER 1000:1000
EXPOSE 8080
HEALTHCHECK --interval=30s --timeout=5s --start-period=30s --start-interval=1s CMD ["node", "healthcheck.mjs"]
CMD ["node", "server.mjs"]
