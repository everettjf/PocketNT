#!/usr/bin/env bash
# Builds what runs on the HarmonyOS side of the app's own process and of the renderer processes into build/ohos/native:
# libpnt_ohos.so (the display, sound, input and the launcher of the renderer processes), libpnt_ohos_renderer.so (the host half
# of the Direct3D driver, driver/gpu) and libpnt_ohos_vulkan.so (the host half of the Vulkan driver, driver/vulkan). Each
# renderer runs in a native child process of its own.
#   ohos/build_host.sh
set -euo pipefail
cd "$(dirname "$0")/.."
. ohos/configure.sh
targets=(pnt_ohos pnt_ohos_renderer pnt_ohos_vulkan)
if [[ -n ${ZINK_LIBS:-} ]]; then targets+=(pnt_ohos_zink); fi
cmake --build "$out" --target "${targets[@]}" --parallel "${JOBS:-$(nproc)}" >"$out/build-host.txt" 2>&1 ||
    { grep -A5 "error" "$out/build-host.txt" | head -40; exit 1; }
ls -l "$out"/libpnt_ohos.so "$out"/libpnt_ohos_renderer.so "$out"/libpnt_ohos_vulkan.so
