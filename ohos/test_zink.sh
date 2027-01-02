#!/usr/bin/env bash
# Runs the OpenGL guest tests through Zink. Install the opt-in guest test HAP
# and prepare its Windows fixture with ohos/test_device.sh first.
set -euo pipefail
cd "$(dirname "$0")/.."
source ohos/environment.sh
: "${DEVICE:?Set DEVICE to the HarmonyOS HDC target}"
export OHOS_DEVICE=$DEVICE OHOS_BUNDLE=com.pocketnt.app
mkdir -p build/ohos/test
OHOS_TEST_DIR=$(mktemp -d "$PWD/build/ohos/test/zink.XXXXXXXX")
source ohos/local/test_transport.sh
fixture=$base/guest-test-root

start_ability '--ps pntGuestTests 1'
echo "Requests and logs: $OHOS_TEST_DIR"
failed=0
for cpu in aarch64 x86_64 x86; do
    guest=zink_$cpu
    mkdir "$OHOS_TEST_DIR/$guest"
    cp "build/guest/zink/$cpu/opengl32.dll" "$OHOS_TEST_DIR/$guest/"
    for test in gl_old gl_draw gl_new; do
        "${ZIG:-zig}" c++ -target "$cpu-windows-gnu" -O1 -s -fno-exceptions -fno-rtti \
            "tests/guest/src/$test.cpp" -o "$OHOS_TEST_DIR/$guest/$test.exe" -lopengl32 -lgdi32 -luser32
    done
    send "$OHOS_TEST_DIR/$guest" "$fixture/t/"
    for test in gl_old gl_draw gl_new; do
        name=${guest}_$test
        printf '@echo off\r\ncd /d C:\\t\\%s\r\n%s.exe\r\nexit /b %%errorlevel%%\r\n' "$guest" "$test" > "$OHOS_TEST_DIR/$name.cmd"
        send "$OHOS_TEST_DIR/$name.cmd" "$fixture/t/$name.cmd"
        request run-gpu "$name" '' 90 | tr -d '\r' > "$OHOS_TEST_DIR/$name.result"
        expected="tests/guest/$test.expected"
        # Require Mesa's vendor in tests that query it. All other assertions
        # (including pixel values and errors) are the same as with the ICD.
        if diff -u <(sed -e 's/^vendor: PocketNT$/vendor: Mesa/' -e 's/^current: 1, PocketNT$/current: 1, Mesa/' "$expected") \
            "$OHOS_TEST_DIR/$name.result"; then
            echo "ok $name"
        else
            echo "not ok $name"
            failed=1
        fi
    done
done
exit "$failed"
