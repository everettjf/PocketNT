#!/usr/bin/env python3
"""Verify the HAP payload and the native standalone tools."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import zipfile

project = Path(__file__).resolve().parent.parent
readelf = Path(os.environ["OHOS_NATIVE_SDK"]) / "llvm/bin/llvm-readelf"


def verify_arm64(data, kind, name):
    if data[:6] != b"\x7fELF\x02\x01" or struct.unpack_from("<HH", data, 16) != (kind, 183):
        raise SystemExit(f"{name}: expected little-endian ARM64 ELF type {kind}")


with zipfile.ZipFile(sys.argv[1]) as hap:
    for library in ("libpnt_ohos.so", "libpnt_ohos_child.so", "libpnt_ohos_renderer.so", "libpnt_ohos_vulkan.so"):
        path = f"libs/arm64-v8a/{library}"
        verify_arm64(hap.read(path), 3, path)
    zink = ("libpnt_ohos_zink.so", "libEGL_pnt_zink.so", "libgallium-25.0.1.so", "libc++_shared.so")
    if os.environ.get("ZINK_LIBS"):
        for library in zink:
            path = f"libs/arm64-v8a/{library}"
            verify_arm64(hap.read(path), 3, path)
        renderer = hap.read(f"libs/arm64-v8a/{zink[0]}")
        exports = subprocess.check_output([readelf, "--dyn-syms", "--wide", "-"], input=renderer).decode()
        if not any(line.endswith(" PntOhosZinkRun") and "GLOBAL" in line and "UND" not in line for line in exports.splitlines()):
            raise SystemExit("Zink renderer is missing its native child entry")
        for notice in ("Mesa.rst", "libdrm.txt", "LLVM.txt"):
            hap.getinfo(f"resources/rawfile/zink-licenses/{notice}")
    elif any(f"libs/arm64-v8a/{library}" in hap.namelist() for library in zink[:3]):
        raise SystemExit("Default HAP contains an optional Zink library")
    guest_tests = os.environ.get("GUEST_TESTS") == "1"
    if (b"runTest\0" in hap.read("libs/arm64-v8a/libpnt_ohos.so")) != guest_tests:
        raise SystemExit("Unexpected guest test binding")
    child = hap.read("libs/arm64-v8a/libpnt_ohos_child.so")
    exports = subprocess.check_output([readelf, "--dyn-syms", "--wide", "-"], input=child).decode()
    if any(line.endswith(" PntOhosTest") for line in exports.splitlines()) != guest_tests:
        raise SystemExit("Unexpected guest test entry point")
    if not any(path.endswith("modules.abc") for path in hap.namelist()):
        raise SystemExit("HAP is missing compiled ArkTS code")
    for notice in ("LICENSE", "ADDITIONAL-TERMS.md"):
        path = f"resources/rawfile/pocketnt-licenses/{notice}"
        if hap.read(path) != (project / notice).read_bytes():
            raise SystemExit(f"HAP contains an unexpected PocketNT license notice: {notice}")
    guest = project / "build/guest"
    manifest = "pntvk.json"
    if hap.read(f"resources/rawfile/{manifest}") != (project / "driver/vulkan/pntvk.json").read_bytes():
        raise SystemExit("Unexpected Windows Vulkan ICD manifest")
    guest_components = {"resources/rawfile/pntshell.exe": (guest / "pntshell.exe", "COFF-ARM64", set())}
    for suffix, arch, machine in (("", "arm64", "COFF-ARM64"), ("64", "x64", "COFF-x86-64"), ("32", "x86", "COFF-i386")):
        for library, symbols in {
            "pntaudio": {"ActivateAudioInterfaceAsync", "DllGetClassObject", "DllCanUnloadNow",
                         "DriverProc", "widMessage", "wodMessage"},
            "pntcapture": {"DllGetActivationFactory"},
            "pntd3d": {"OpenAdapter10_2"},
            "pntgl": {"DrvCreateContext", "DrvSetContext", "DrvGetProcAddress", "DrvSwapBuffers"},
            "pntsxs": {"SxsFindClrClassInformation"},
            "pntui": {"DllCanUnloadNow", "DllGetActivationFactory"},
            "pntvk": {"vk_icdNegotiateLoaderICDInterfaceVersion", "vk_icdGetInstanceProcAddr",
                      "vk_icdGetPhysicalDeviceProcAddr"},
        }.items():
            name = f"{library}{suffix}.dll"
            guest_components[f"resources/rawfile/{name}"] = (guest / name, machine, symbols)
    for path, (component, machine, required) in guest_components.items():
        if hap.read(path) != component.read_bytes():
            raise SystemExit(f"HAP contains an unexpected guest component: {path}")
        info = subprocess.check_output([readelf.with_name("llvm-readobj"), "--coff-exports", component], text=True)
        if f"Format: {machine}" not in info.splitlines():
            raise SystemExit(f"{component.name}: expected a {machine} image")
        names = {line.split()[1] for line in info.splitlines() if line.strip().startswith("Name: ")}
        if required - names:
            raise SystemExit(f"{component.name}: missing exports {sorted(required - names)}")
    for path in hap.namelist():
        if path not in guest_components and path.lower().endswith((".wim", ".esd", ".iso", ".dll", ".exe")):
            raise SystemExit(f"unexpected guest payload: {path}")

for tool in ("pocketnt", "pntsetup"):
    binary = project / "build/ohos/native" / tool
    verify_arm64(binary.read_bytes(), 2, tool)
    segments = subprocess.check_output([readelf, "-l", binary], text=True)
    if "INTERP" in segments:
        raise SystemExit(f"{tool}: expected a standalone static binary")

for library, symbols in (
    ("libpnt_ohos_child.so", ("PntOhosSession", "PntOhosInstall", "PntOhosInspectImage",
                            "NativeChildProcess_OnConnect", "NativeChildProcess_MainProc", "PntOhosPhoneGraphics")),
    ("libpnt_ohos_renderer.so", ("PntOhosRendererProbe", "PntOhosRendererRun", "PntOhosRendererInfo")),
    ("libpnt_ohos_vulkan.so", ("PntOhosVulkanRun",)),
):
    exports = subprocess.check_output([readelf, "--dyn-syms", "--wide", project / "build/ohos/native" / library], text=True)
    for symbol in symbols:
        if not any(line.endswith(" " + symbol) and "GLOBAL" in line and "UND" not in line for line in exports.splitlines()):
            raise SystemExit(f"{library}: missing native entry point {symbol}")
print("HAP, ARM64 native exports and standalone ELF verified")
