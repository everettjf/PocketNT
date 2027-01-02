#!/usr/bin/env bash
# Builds pntshell.exe, the desktop's host and taskbar, with zig (which has the Windows headers and
# import libraries). It goes into Windows/System32 of the root filesystem. pntshell64.exe is the same for a Windows for
# x64, where it is called pntshell.exe too.
set -euo pipefail
cd "$(dirname "$0")/.."
command -v zig >/dev/null || { echo "zig is not installed" >&2; exit 1; }
mkdir -p build/guest/rc
./scripts/version_rc.sh pntshell.exe "PocketNT desktop" > build/guest/rc/pntshell.rc
build() {
zig c++ -std=c++20 -target $1-windows-gnu -O2 -s -fno-exceptions -fno-rtti -municode -Wl,--subsystem,windows \
    -DUNICODE -D_UNICODE ${POCKETNT_LOOK:+-DBUILD_WIN$POCKETNT_LOOK} \
    -Wall -Wno-unused-parameter -Wno-missing-field-initializers -Wno-cast-function-type -Wno-pragma-pack \
    -o build/guest/pntshell$2.exe shell/*.cpp build/guest/rc/pntshell.rc -luser32 -lgdi32 -lshell32 -lole32 -luuid -ladvapi32 -lwindowscodecs -lversion -lcomctl32 -lshlwapi -lsecur32 -lnetapi32 -liphlpapi
rm -f build/guest/pntshell$2.pdb
echo "[shell] build/guest/pntshell$2.exe"
}
build aarch64 "" & a=$!
build x86_64 64 & b=$!
wait $a && wait $b
# explorer_win10.exe and explorer_win11.exe: the ARM64 shell with one fixed look, to replace pntshell.exe.
for v in 10 11; do
zig c++ -std=c++20 -target aarch64-windows-gnu -O2 -s -fno-exceptions -fno-rtti -municode -Wl,--subsystem,windows \
    -DUNICODE -D_UNICODE -DBUILD_WIN$v -o build/guest/explorer_win$v.exe shell/*.cpp build/guest/rc/pntshell.rc \
    -luser32 -lgdi32 -lshell32 -lole32 -luuid -ladvapi32 -lwindowscodecs -lversion -lcomctl32 -lshlwapi -lsecur32 -lnetapi32 -liphlpapi
rm -f build/guest/explorer_win$v.pdb
done
