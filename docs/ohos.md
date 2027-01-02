# On HarmonyOS

PocketNT can run Windows 11 on an ARM64 HarmonyOS phone, tablet or 2-in-1. It uses the same Windows image catalogue as Android.

## What you need

- A HarmonyOS device that lets the app start native child processes and use writable code memory.
- Enough free space for the image and the Windows installation.
- A Windows 11 license. PocketNT downloads the installation files from Microsoft or opens a file you supply.

## Installing Windows

Choose the language of Windows, read and accept Microsoft's license terms, then choose **Download and install**.
**Choose file** takes a supported ESD or an ARM64 Windows ISO containing Windows 11 Pro. The app checks the size and
hash of an ESD against the same catalogue Android uses. When installation finishes, choose **Start Windows**.

**Install Windows again** replaces the C: drive after a successful installation. Copy files you want to keep first.
Upgrading PocketNT keeps the existing Windows installation.

## The desktop

- On a phone the Windows desktop runs in landscape. Shutting down Windows restores the app's previous orientation.
- Touch the screen directly or select touchpad mode from the desktop menu. Physical keyboards and mice also work.
- Open the PocketNT menu from the Windows taskbar. The left-edge handle opens the same menu if the taskbar button is out of reach.
- Use **Display** to lower the Windows rendering resolution or return to the screen's native resolution. The desktop still fills the window.
- The menu can keep the screen awake. Under **More**, enable Windows touch input to send separate contacts to programs that support a touchscreen. Reopen the Windows program if it detected its input devices at startup. The touchpad option uses the host's touchpad gestures.
- On a device with movable windows and an extended display, the **Display** menu can move the Windows desktop to another connected screen.
- The HarmonyOS input method follows the active Windows text field. The clipboard shares text with Windows.
- Windows uses the app's Download folder as D: when HarmonyOS grants access to it.
- With Windows shut down, choose a folder to make it available as E: on the next start. The same authorized folder becomes available again if its storage is reconnected. Use **Remove** to clear the folder selection.
- PocketNT probes the GPU before opening Windows and can fall back to software graphics.
- Choose **Shut down Windows** in the desktop menu to end the session.

Windows Quick Settings shows the host's network type and power state. Its brightness slider applies to the PocketNT window. It shows a percentage when the device reports its brightness position or you choose a level for the window. Switch networks and manage new removable media in HarmonyOS. Host microphones and cameras are currently unavailable.

## For developers

`ohos/` holds what runs only on HarmonyOS, as `app/` does for Android and `linux/` and `macos/` for computers: the hvigor project (`app/`),
the application process's native library and the native child processes' entry points (`host/`), and the build scripts, with their own
[README](../ohos/README.md). The kernel and the drivers are the ones every host shares.

On phones, a single-threaded process starts and reaps the installer, kernel and graphics workers with `fork()`.
It hands them the same arguments and file descriptors as the native child process API used on tablets and 2-in-1 devices.

The GPU renderer can import a HarmonyOS native BLOB through `VK_OHOS_external_memory` and share its DMA descriptor
with the Windows process. The renderer probe checks that both mappings see the same data, in both directions.

```bash
ohos/build_app.sh release       # build/ohos/hap/PocketNT-release-unsigned.hap
ohos/sign_app.sh VERSION hap    # signed, with SIGNING_PROFILE; VERSION at least the installed one
hdc install -r build/ohos/hap/PocketNT-release-signed.hap
```

The guest tests ([tests/guest](../tests/guest)) use a dedicated HAP and a separate Windows installation. Use the
[Windows image tested by PocketNT](windows-image.md) and close the desktop session before running the suite.

```bash
GUEST_TESTS=1 ohos/sign_app.sh VERSION hap
hdc install -r build/ohos/hap/PocketNT-guest-test-signed.hap
DEVICE=<hdc target> ohos/test_device.sh --prepare <Windows image>
DEVICE=<hdc target> ohos/test_device.sh          # or provide test names, for example pipes dpi limits
```

Prepare the fixture once per device. The app runs each test in its own native child process and saves the output
under `build/ohos/test/run.*` on the build machine. Set `GUEST_TEST_GPU=1` to run graphics tests with the HarmonyOS
renderer, for example `ohos/test_device.sh graphics gpu vk_smoke vk_objects vk_draw`. Renderer diagnostics are saved
alongside the test output. Set `GUEST_TEST_TRACE=1` to include verbose kernel logs. The test fixture has no desktop sound service.

### Experimental hardware Direct3D 12

Build the optional vkd3d-proton renderer with Zig 0.17.0, Meson, Ninja, widl, the HarmonyOS Native SDK and a DirectX
Shader Compiler. `VKD3D_SRC` can name a local checkout with the revisions in
[`sources.json`](../driver/d3d12/vkd3d/sources.json). Without it the builder fetches the pinned Git objects.
Set `DXC` to use a local compiler.

```bash
scripts/build_d3d12.sh
D3D12_LIBS=build/ohos/d3d12 GUEST_TESTS=1 ohos/sign_app.sh VERSION hap
hdc install -r build/ohos/hap/PocketNT-guest-test-signed.hap
DEVICE=<hdc target> ohos/test_d3d12.sh
```

The optional HAP contains the renderer and its notices. The driver DLLs are used beside the Windows test executables
for their respective architectures. The suite checks device creation, drawing, compute, pixel readback and both
stretched and unscaled DXGI presentation. The ordinary app build continues to use the system's Direct3D 12.

### Experimental OpenGL through Zink

`ohos/build_zink.sh` builds Mesa's Vulkan-backed OpenGL with the HarmonyOS Native SDK, Meson, Ninja, pkg-config,
and Mesa's Python build dependencies. Set `MESA_SOURCE` and `LIBDRM_SOURCE` to local Git repositories with the
commits pinned in the script to reuse existing sources. Otherwise the script fetches those commits.

```bash
ohos/build_zink.sh
ZINK_LIBS=build/ohos/zink GUEST_TESTS=1 ohos/sign_app.sh VERSION hap
hdc install -r build/ohos/hap/PocketNT-guest-test-signed.hap
DEVICE=<hdc target> ohos/test_zink.sh
```

The optional renderer runs in a native child process. Select it for a Windows program by placing the corresponding
`build/guest/zink/{aarch64,x86_64,x86}/opengl32.dll` beside that program's executable. Removing the local copy restores
PocketNT's default OpenGL ICD for that program. The test script runs the fixed-function, drawing, and modern OpenGL
guest tests on all three architectures. Results and renderer logs are saved under `build/ohos/test/zink.*`.
