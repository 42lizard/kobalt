#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
root=$PWD
host="$root/build/pocketbook/host-beta8"
arm="$root/build/pocketbook/arm-beta8"
firmware="$root/build/pocketbook/firmware"
fixtures=$(mktemp -d "$root/build/pocketbook/fixtures.XXXXXX")
trap 'cmake "-DPATHS=$fixtures" -P platforms/cleanup.cmake' EXIT
"$host/pocketbook-fixtures" "$fixtures"
runtime="$fixtures/runtime"
mkdir "$runtime"
export KOBALT_LOOKUP_FIXTURE="$fixtures/lookup.epub" KOBALT_DICTIONARY_FIXTURE="$fixtures/dictionary-fixture.zip"
export QT_QPA_PLATFORM=offscreen QT_STYLE_OVERRIDE=Fusion QT_LOGGING_RULES='*.debug=false'
export KOBALT_STRICT_MAIN_THREAD=1
mkdir -p build/pocketbook/host-captures build/pocketbook/arm-captures
test_uid=${KOBALT_TEST_UID:-$(stat -c %u "$root")}
test_gid=${KOBALT_TEST_GID:-$(stat -c %g "$root")}
if [[ $(id -u) == 0 ]]; then
    chown -R "$test_uid:$test_gid" "$fixtures" build/pocketbook/host-captures build/pocketbook/arm-captures
fi
KOBALT_TEST_CAPTURE="$root/build/pocketbook/host-captures/reader.png" bash platforms/pocketbook/run-test.sh timeout 240 "$host/pocketbook-test"
arm-linux-gnueabi-gcc -shared -fPIC tests/pocketbook/inkview_stub.c -o "$runtime/libinkview-test.so"
run_arm() {
    bash "$root/platforms/pocketbook/run-test.sh" timeout 240 qemu-arm -L "$firmware/rootfs" \
        -E "LD_LIBRARY_PATH=$runtime:$firmware/runtime/lib:$firmware/rootfs/lib:$firmware/rootfs/usr/lib" \
        -E "LD_PRELOAD=$runtime/libinkview-test.so" \
        -E "QT_PLUGIN_PATH=$firmware/ebrmain/plugins" "$@"
}
export KOBALT_TEST_CAPTURE="$root/build/pocketbook/arm-captures/reader.png"
# Disabling networking demonstrates that saved books and dictionaries work offline.
unshare --net true
export -f run_arm
export root arm firmware runtime
unshare --net bash -c 'run_arm "$arm/pocketbook-test"'
run_arm "$arm/pocketbook-network-test"
run_arm "$arm/kobalt-profile-storage-tests"
KOBALT_TEST_EMULATOR=/usr/bin/qemu-arm QEMU_LD_PREFIX="$firmware/rootfs" run_arm "$arm/kobalt-annotation-database-tests"
