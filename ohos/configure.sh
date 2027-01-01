# Configures build/ohos/native with the HarmonyOS toolchain. Sourced by build_kernel.sh and build_host.sh after they
# have changed to the repository root; leaves `out` set to that build directory.
source ohos/environment.sh
out=$PWD/build/ohos/native
mkdir -p "$out"
with_guest_tests=OFF
if [[ ${GUEST_TESTS:-0} == 1 ]]; then with_guest_tests=ON; fi
cmake -S ohos -B "$out" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$OHOS_NATIVE_SDK/build/cmake/ohos.toolchain.cmake" \
    -DOHOS_ARCH=arm64-v8a -DOHOS_STL=c++_static \
    -DCMAKE_BUILD_TYPE=Release -DWITH_GUEST_TESTS="$with_guest_tests" >"$out/configure.txt" 2>&1 ||
    { tail -30 "$out/configure.txt"; exit 1; }
