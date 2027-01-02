#!/usr/bin/env bash
# Runs the opt-in hardware tests in the HarmonyOS guest fixture. Prepare it with ohos/test_device.sh first.
set -euo pipefail
cd "$(dirname "$0")/.."
: "${DEVICE:?Set DEVICE to the HarmonyOS HDC target}"
export OHOS_DEVICE=$DEVICE OHOS_BUNDLE=com.pocketnt.app
root=${D3D12_LIBS:-build/ohos/d3d12}
mkdir -p build/ohos/test
OHOS_TEST_DIR=$(mktemp -d "$PWD/build/ohos/test/d3d12.XXXXXXXX")
source ohos/local/test_transport.sh
fixture=$base/guest-test-root
start_ability '--ps pntGuestTests 1'
send build/guest/pntvk.dll "$fixture/Windows/System32/pntvk.dll"
send build/guest/pntvk64.dll "$fixture/Windows/System32/pntvk64.dll"
echo "Requests and logs: $OHOS_TEST_DIR"

for cpu in aarch64 x86_64; do
    guest="d3d12_$cpu"
    mkdir "$OHOS_TEST_DIR/$guest"
    cp "$root/$cpu/"{d3d12.dll,dxgi.dll,pw12.exe,pw12-draw.exe,flip.exe} "$OHOS_TEST_DIR/$guest/"
    send "$OHOS_TEST_DIR/$guest" "$fixture/t/"
    for test in device draw flip unscaled; do
        name="${guest}_$test"
        case $test in
            device) command='pw12.exe' ;;
            draw) command='pw12-draw.exe' ;;
            flip) command='flip.exe' ;;
            unscaled) command='flip.exe --unscaled' ;;
        esac
        printf '@echo off\r\ncd /d C:\\t\\%s\r\n%s\r\nexit /b %%errorlevel%%\r\n' "$guest" "$command" >"$OHOS_TEST_DIR/$name.cmd"
        send "$OHOS_TEST_DIR/$name.cmd" "$fixture/t/$name.cmd"
        result=$(request run-gpu "$name" '' 120 | tr -d '\r')
        printf '%s\n%s\n' "$name" "$result"
        [[ "$result" == *'[exit 0]' ]]
        if [[ $test == device || $test == draw ]]; then
            log="$OHOS_TEST_DIR/$name.log"
            hdc file recv -b "$OHOS_BUNDLE" "$fixture/t/$guest/pw12.log" "$log"
            rg '^PASS ' "$log"
        fi
    done
done
