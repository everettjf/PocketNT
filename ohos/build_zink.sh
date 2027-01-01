#!/usr/bin/env bash
# Builds Mesa's Zink (OpenGL on Vulkan) for HarmonyOS into build/ohos/zink: libEGL_pnt_zink.so, libgallium and libc++_shared.so
# with their notices, from pinned libdrm and mesa-ohos sources. MESA_SOURCE and LIBDRM_SOURCE
# name local checkouts with the pinned commits; otherwise the pinned Git objects are fetched into the build directory. Needs Meson, Ninja, pkg-config
# and the HarmonyOS Native SDK. Pass the printed directory as ZINK_LIBS to build_app.sh or sign_app.sh.
#   ohos/build_zink.sh
set -euo pipefail
cd "$(dirname "$0")/.."
source ohos/environment.sh

project=$PWD
workspace=$project/build/ohos/zink-build
mesa_revision=e975a707302d57423d5a1ccc3ab3dad473a4dc46
libdrm_revision=bdd6856d4a488121c120237c2b7c33b17f6a1df1
mesa_patches=(ohos/mesa.patch ohos/mesa-gl-state.patch)
read -r patch_id _ < <(sha256sum "${mesa_patches[@]}" | sha256sum)
work=$workspace/${mesa_revision:0:12}-${libdrm_revision:0:12}-${patch_id:0:16}
prefix=$work/prefix
cross=$work/arm64-ohos.ini
output=$project/build/ohos/zink
mkdir -p "$work" "$output"
exec 9>"$workspace/build.lock"
flock 9

prepare_source() {
    local name=$1 url=$2 revision=$3 source_option=$4
    shift 4
    local source=$work/$name reference=${!source_option:-} stamp patch_file
    if [[ -n "$reference" ]]; then
        if ! git -C "$reference" cat-file -e "$revision^{commit}" 2>/dev/null; then
            printf '%s must name a Git repository containing commit %s (got %s)\n' "$source_option" "$revision" "$reference" >&2
            exit 2
        fi
    else
        reference=$workspace/git-cache/$name.git
        mkdir -p "$(dirname "$reference")"
        if [[ ! -d "$reference" ]]; then
            git init -q --bare "$reference"
        fi
        if ! git -C "$reference" cat-file -e "$revision^{commit}" 2>/dev/null; then
            git -C "$reference" fetch --depth 1 "$url" "$revision"
        fi
    fi

    if [[ -f "$source/.pnt-source" ]]; then return; fi
    stamp=$(mktemp -d "$work/$name-source.XXXXXXXX")
    git -C "$reference" archive "$revision" | tar -x -C "$stamp"
    for patch_file in "$@"; do
        patch -s -d "$stamp" -p1 --batch --forward --fuzz=0 < "$patch_file"
    done
    printf '%s\n' "$revision" > "$stamp/.pnt-source"
    mv -T "$stamp" "$source"
}

prepare_source libdrm https://gitee.com/openharmony/third_party_libdrm.git \
    "$libdrm_revision" LIBDRM_SOURCE
prepare_source mesa https://github.com/winehua/mesa-ohos.git \
    "$mesa_revision" MESA_SOURCE "${mesa_patches[@]}"

cat > "$cross" <<EOF
[binaries]
c = ['$OHOS_NATIVE_SDK/llvm/bin/clang', '--target=aarch64-linux-ohos', '--sysroot=$OHOS_NATIVE_SDK/sysroot']
cpp = ['$OHOS_NATIVE_SDK/llvm/bin/clang++', '--target=aarch64-linux-ohos', '--sysroot=$OHOS_NATIVE_SDK/sysroot']
ar = '$OHOS_NATIVE_SDK/llvm/bin/llvm-ar'
strip = '$OHOS_NATIVE_SDK/llvm/bin/llvm-strip'
pkg-config = 'pkg-config'

[properties]
needs_exe_wrapper = true
pkg_config_libdir = '$prefix/lib/pkgconfig'

[host_machine]
system = 'linux'
cpu_family = 'aarch64'
cpu = 'aarch64'
endian = 'little'
EOF

meson setup "$work/libdrm-out" "$work/libdrm" --cross-file "$cross" --prefix "$prefix" --libdir lib \
    -Ddefault_library=static -Dauto_features=disabled -Dtests=false -Dinstall-test-programs=false -Dbuildtype=release
meson install -C "$work/libdrm-out"
meson setup "$work/mesa-out" "$work/mesa" --cross-file "$cross" --prefix "$prefix" --libdir lib \
    -Dbuildtype=release -Dplatforms=[] -Degl-native-platform=surfaceless -Dgallium-drivers=zink -Dvulkan-drivers=[] \
    -Degl-lib-suffix=_pnt_zink -Degl=enabled -Dopengl=true -Dgles1=disabled -Dgles2=disabled -Dglx=disabled \
    -Dgbm=disabled -Dglvnd=disabled -Dshared-glapi=enabled -Dshader-cache=disabled -Dllvm=disabled -Ddraw-use-llvm=false \
    -Dzstd=disabled -Dzlib=disabled -Dxmlconfig=disabled -Dexpat=disabled -Dvideo-codecs=[] -Dlibunwind=disabled \
    -Dvalgrind=disabled -Dbuild-tests=false -Dxlib-lease=disabled -Dc_link_args=-lhilog_ndk.z -Dcpp_link_args=-lhilog_ndk.z
ninja -C "$work/mesa-out" -j "${JOBS:-12}"

install -m 755 "$work/mesa-out/src/egl/libEGL_pnt_zink.so" \
    "$work/mesa-out/src/gallium/targets/dri/libgallium-25.0.1.so" \
    "$OHOS_NATIVE_SDK/llvm/lib/aarch64-linux-ohos/libc++_shared.so" "$output/"
"$OHOS_NATIVE_SDK/llvm/bin/llvm-strip" --strip-unneeded "$output"/{libEGL_pnt_zink.so,libgallium-25.0.1.so}

mkdir -p "$output/licenses/mesa"
cp -R "$work/mesa/licenses/." "$output/licenses/mesa/"
install -m 644 "$work/mesa/docs/license.rst" "$output/licenses/Mesa.rst"
install -m 644 "$work/libdrm/LICENSE" "$output/licenses/libdrm.txt"
install -m 644 "$OHOS_NATIVE_SDK/llvm/NOTICE" "$output/licenses/LLVM.txt"
printf 'ZINK_LIBS=%s\n' "$output"
