#!/usr/bin/env bash
# Permission regressions must run without root's DAC override, on host and ARM.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
uid=${KOBALT_TEST_UID:-$(stat -c %u "$root")}
gid=${KOBALT_TEST_GID:-$(stat -c %g "$root")}
[[ $uid =~ ^[1-9][0-9]*$ && $gid =~ ^[0-9]+$ ]] || { echo "PocketBook tests require a non-root test UID and a numeric GID" >&2; exit 64; }
# Fontconfig must not try to update root's cache after dropping privileges.
export XDG_CACHE_HOME=${XDG_CACHE_HOME:-$root/build/pocketbook/test-cache}
mkdir -p "$XDG_CACHE_HOME"
if [[ $(id -u) == 0 ]]; then
    chown "$uid:$gid" "$XDG_CACHE_HOME"
    exec setpriv --reuid="$uid" --regid="$gid" --clear-groups "$@"
fi
exec "$@"
