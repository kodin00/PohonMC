#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only

# Runs the image with the hardening it has in production and checks that codes, backup and restore work.
# Usage: test/smoke-image.sh IMAGE (needs Docker, curl and jq)

set -euo pipefail

image=$1
name=share-codes-smoke-$$
work=$(mktemp -d)
fixture=$(cd "$(dirname "$0")/../fixtures" && pwd)/v2-full.json
hardening=(--read-only --tmpfs /tmp --cap-drop ALL --security-opt no-new-privileges --user 1000:1000 --volume "$name:/data")

cleanup() {
  status=$?
  if [ "$status" -ne 0 ]; then
    docker logs "$name" || true
  fi
  docker rm --force "$name" > /dev/null 2>&1 || true
  docker volume rm "$name" > /dev/null 2>&1 || true
  rm -rf "$work"
  exit "$status"
}
trap cleanup EXIT

# Waits for the image's own health check, then finds the port, which changes on every start.
wait_healthy() {
  for _ in $(seq 60); do
    if [ "$(docker inspect --format '{{.State.Health.Status}}' "$name")" = healthy ]; then
      base=http://$(docker port "$name" 8080/tcp)
      curl --fail --silent --show-error "$base/healthz"
      echo
      return
    fi
    sleep 1
  done
  echo "The container did not become healthy" >&2
  return 1
}

read_code() {
  curl --fail --silent --show-error "$base/api/v1/share-codes/$code" | cmp - "$fixture"
}

docker volume create "$name" > /dev/null
docker run --detach --name "$name" "${hardening[@]}" --publish 127.0.0.1::8080 "$image" > /dev/null
wait_healthy

code=$(curl --fail --silent --show-error --header 'Content-Type: application/json' --data-binary "@$fixture" \
  "$base/api/v1/share-codes" | jq --exit-status --raw-output .code)
read_code
echo "Created and read a code"

docker restart "$name" > /dev/null
wait_healthy
read_code
echo "Read it again after a restart"

docker exec "$name" node backup.mjs > "$work/backup.db"
docker stop "$name" > /dev/null
[ "$(docker inspect --format '{{.State.ExitCode}}' "$name")" = 0 ]
if grep --quiet --fixed-strings "$code" <<< "$(docker logs "$name" 2>&1)"; then
  echo "The log contains a share code" >&2
  exit 1
fi
echo "Made a backup and stopped cleanly"

# The restore of README.md.
restore_script='umask 077 && cat > /data/backup-restore.db &&
   node -e "
     const { Database } = require(\"node:sqlite\");
     const copy = new Database(\"/data/backup-restore.db\", { readOnly: true });
     const pragma = name => Object.values(copy.prepare(\"PRAGMA \" + name).get())[0];
     if (pragma(\"quick_check(1)\") !== \"ok\" || pragma(\"user_version\") !== 1 ||
         pragma(\"page_count\") * pragma(\"page_size\") !== require(\"node:fs\").statSync(\"/data/backup-restore.db\").size)
       throw new Error(\"The backup is empty, damaged or from another version. Nothing was replaced.\");
     copy.prepare(\"SELECT expires_at, secret_hash, manifest FROM shares LIMIT 1\").get();
   " &&
   rm -f /data/share-codes.db-wal /data/share-codes.db-shm && mv /data/backup-restore.db /data/share-codes.db'

restore() {
  docker run --rm --interactive "${hardening[@]}" "$image" sh -c "$restore_script"
}

# An empty or cut-off backup is refused and the database stays.
size=$(stat --format %s "$work/backup.db")
for length in 0 $((size - 100)); do
  if head --bytes "$length" "$work/backup.db" | restore; then
    echo "Restored a backup of $length bytes out of $size" >&2
    exit 1
  fi
done
docker start "$name" > /dev/null
wait_healthy
read_code
docker stop "$name" > /dev/null
echo "Kept the database when the backup was empty or cut off"

# The good backup, into an emptied volume.
docker run --rm "${hardening[@]}" "$image" sh -c 'rm /data/*'
restore < "$work/backup.db"
docker start "$name" > /dev/null
wait_healthy
read_code
echo "Read it again after a restore"

# A backup which runs out of room fails and leaves no file in the data directory. 10 MiB of manifests fit once in 16.
docker run --rm --read-only --tmpfs /tmp --tmpfs /data:size=16m,mode=1777 --cap-drop ALL \
  --security-opt no-new-privileges --user 1000:1000 "$image" sh -c '
  node --input-type=module -e "
    import { ShareStore } from \"./store.mjs\";
    const store = new ShareStore(\"/data/share-codes.db\");
    for (let index = 0; index < 40; ++index) store.create(String(index), Buffer.alloc(256 * 1024));
    store.close();
  " || exit 1
  if node backup.mjs > /dev/null; then
    echo "The backup fitted" >&2
    exit 1
  fi
  left=$(ls /data | grep "^backup-")
  [ -z "$left" ] || { echo "Left behind: $left" >&2; exit 1; }
'
echo "A backup without room left nothing behind"
