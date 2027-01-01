#!/usr/bin/env bash
# Puts what the app ships into the entry module: the native libraries from build/ohos/native, the Windows components from
# build/guest, PocketNT's notices and the Windows Vulkan ICD manifest. Everything goes under the module's libs/ and
# resources/rawfile/, which are generated here and never committed.
#   ohos/stage_runtime.sh ohos/app/entry
set -euo pipefail
cd "$(dirname "$0")/.."

entry=${1:?Specify the entry module directory}
libs="$entry/libs/arm64-v8a"
raw="$entry/src/main/resources/rawfile"
mkdir -p "$libs" "$raw" "$raw/pocketnt-licenses"
cp {LICENSE,ADDITIONAL-TERMS.md} "$raw/pocketnt-licenses/"
cp build/ohos/native/{libpnt_ohos,libpnt_ohos_child,libpnt_ohos_renderer,libpnt_ohos_vulkan}.so "$libs/"
cp build/guest/pntshell.exe "$raw/"
cp build/guest/{pntaudio,pntd3d,pntgl,pntsxs,pntui,pntvk}{,64,32}.dll "$raw/"
# Windows looks for the manifest under this name (driver/vulkan's registry entries).
cp driver/vulkan/pntvk.json "$raw/pntvk.json"
