#!/usr/bin/env bash
# Runs scripts/test_device.sh through the HarmonyOS app with hdc. Needs a guest test HAP, Zig and an ARM64
# Windows test fixture. The app keeps the fixture separate from the desktop's C: and the suite runs headlessly.
#   GUEST_TESTS=1 ohos/sign_app.sh <versionCode> hap
#   DEVICE=<hdc target> ohos/test_device.sh --prepare <Windows ARM64 ESD, WIM or ISO>
#   DEVICE=<hdc target> ohos/test_device.sh [test ...]   (REPEAT and --update as in scripts/test_device.sh)
#   DEVICE=<hdc target> GUEST_TEST_GPU=1 ohos/test_device.sh graphics vk_smoke vk_objects vk_draw
#   DEVICE=<hdc target> GUEST_TEST_TRACE=1 ohos/test_device.sh <test>   saves a native log beside the output
set -euo pipefail
cd "$(dirname "$0")/.."
source ohos/environment.sh
if [[ -n ${ZIG:-} ]]; then export PATH="$(dirname "$ZIG"):$PATH"; fi
: "${DEVICE:?Set DEVICE to the hdc target shown by hdc list targets}"

export OHOS_DEVICE=$DEVICE
export OHOS_BUNDLE=com.pocketnt.app
export PNT_DIR=/data/local/tmp/pnt  # scripts/test_device.sh paths are mapped into the guest fixture by the stand-in.
export NO_BUILD=1
export OHOS_TEST_TOOLS=$PWD/ohos/local
export OHOS_TEST_GPU=${GUEST_TEST_GPU:-0}
export OHOS_TEST_TRACE=${GUEST_TEST_TRACE:-0}
mkdir -p build/ohos/test
OHOS_TEST_DIR=$(mktemp -d "$PWD/build/ohos/test/run.XXXXXXXX")
export OHOS_TEST_DIR
source ohos/local/test_transport.sh
export OHOS_ROOT=$base/guest-test-root
start_ability '--ps pntGuestTests 1'
if [[ ${1:-} == --prepare ]]; then
    if [[ $# -ne 2 || ! -f $2 ]]; then
        echo 'Usage: ohos/test_device.sh --prepare <Windows image>' >&2
        exit 2
    fi
    result=$(request prepare-check '' '' 30)
    [[ $result == '[exit 0]' ]] || { printf '%s\n' "$result" >&2; exit 2; }
    send "$2" "$base/guest-test.esd"
    result=$(request prepare '' '' 1800)
    printf '%s\n' "$result"
    [[ $result == *'[exit 0]' ]]
    exit
fi

if ! command -v zig >/dev/null; then
    echo 'Zig is required to build programs for the guest tests.' >&2
    exit 2
fi
for arg in "$@"; do
    if [[ $arg == --update ]]; then export OHOS_UPDATE_EXPECTED=1; fi
done
result=$(request reset '' '' 30)
if [[ $result != '[exit 0]' ]]; then
    printf 'Could not reset the guest fixture: %s\n' "$result" >&2
    exit 2
fi
if [[ $OHOS_TEST_GPU == 1 ]]; then
    send driver/vulkan/pntvk.json "$OHOS_ROOT/Windows/System32/pntvk.json"
fi
echo "Saved HarmonyOS requests and output: $OHOS_TEST_DIR"
mkdir "$OHOS_TEST_DIR/bin"
ln -s "$OHOS_TEST_TOOLS/hdc_guest.sh" "$OHOS_TEST_DIR/bin/adb"
PATH="$OHOS_TEST_DIR/bin:$PATH" exec ./scripts/test_device.sh "$@"
