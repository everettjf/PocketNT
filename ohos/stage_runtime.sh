#!/usr/bin/env bash
# Puts what the app ships into the entry module: the native libraries from build/ohos/native, the Windows components from
# build/guest, PocketNT's notices and the Windows Vulkan ICD manifest. Everything goes under the module's libs/ and
# resources/rawfile/, which are generated here and never committed. D3D12_LIBS and ZINK_LIBS supply optional renderers and notices.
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
cp build/guest/{pntaudio,pntcapture,pntd3d,pntgl,pntsxs,pntui,pntvk}{,64,32}.dll "$raw/"
# Windows looks for the manifest under this name (driver/vulkan's registry entries).
cp driver/vulkan/pntvk.json "$raw/pntvk.json"
if [[ -d "$raw/d3d12-licenses" ]]; then
    rm -r -- "$raw/d3d12-licenses"
fi
if [[ -n ${D3D12_LIBS:-} ]]; then
    cp "$D3D12_LIBS/arm64-v8a/libpnt_d3d12_host.so" "$libs/"
    cp -R "$D3D12_LIBS/licenses" "$raw/d3d12-licenses"
else
    rm -f "$libs/libpnt_d3d12_host.so"
fi
zink=(libpnt_ohos_zink.so libEGL_pnt_zink.so libgallium-25.0.1.so libc++_shared.so)
if [[ -d "$raw/zink-licenses" ]]; then
    rm -r -- "$raw/zink-licenses"
fi
if [[ -n ${ZINK_LIBS:-} ]]; then
    cp build/ohos/native/libpnt_ohos_zink.so "$libs/"
    for library in "${zink[@]:1}"; do
        cp "$ZINK_LIBS/$library" "$libs/"
    done
    cp -R "$ZINK_LIBS/licenses" "$raw/zink-licenses"
else
    for library in "${zink[@]}"; do rm -f "$libs/$library"; done
fi
