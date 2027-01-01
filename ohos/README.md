# HarmonyOS

PocketNT on HarmonyOS (OpenHarmony, ARM64). The app is `com.pocketnt.app`; the Windows desktop runs
full screen in an `XComponent`, with touch, trackpad, soft keyboards, the HarmonyOS input method and external
keyboards and mice.

This directory is to HarmonyOS what `app/` is to Android and `linux/`, `macos/` are to a computer: everything
that runs only on this host, with its build scripts. The kernel, the drivers and the Windows programs are the
ones every host shares (`kernel/`, `driver/`, `setup/`, `shell/`).

| Path | What it is |
| --- | --- |
| `app/` | The hvigor project: `AppScope/` and the `entry` module (ArkTS pages, the desktop's input and clipboard glue, the Windows image download and setup, `module.json5`). |
| `host/app/` | The application process's native library: `display.cpp` (the session's frame buffer, copied by damage region into `NativeBuffer`s or drawn through GLES, and handed to the window on `DisplaySync`), `application.cpp` (the NAPI surface: start and stop the session, pointer, keys, IME, clipboard, gamepad, the renderer launcher). |
| `host/session/` | The native child entry points and the HarmonyOS implementations of signal dispatch and ARM64 translator fixups. `PntOhosSession` runs the kernel with `--session`. `PntOhosInstall` and `PntOhosInspectImage` run the setup program on an image the app hands over. |
| `host/graphics/` | The renderer launcher: the app's process starts a native child for each renderer the kernel asks for (Direct3D, Vulkan, OpenGL) and passes it the sockets and shared memory over IPC. |
| `host/audio/` | OHAudio playback of the stream the session sends over the display socket. |
| `host/filesystem/` | The private Windows volume's hard-link implementation for filesystems where the sandbox refuses `link()`. |
| `host/cli/` | `main` for the standalone `pocketnt` and `pntsetup`, built for the build machine's tests. |
| `CMakeLists.txt` | All of the above, plus the kernel itself compiled into `libpnt_ohos_child.so`: a native child process can only run code from a shared library, so the kernel cannot be an executable as on Android. |

## Building

Needs the HarmonyOS Native SDK (set `HARMONY_HOME` to DevEco's command line tools, or `DEVECO_SDK_HOME` or
`OHOS_NATIVE_SDK`), and for the HAP DevEco's `hvigorw` and `ohpm`. The Windows components need Zig 0.17.0
(`ZIG`, `zig` in `PATH`, or the `ziglang` Python package).

```bash
ohos/build_app.sh release     # build/ohos/hap/PocketNT-release-unsigned.hap
ohos/sign_app.sh VERSION hap  # build/ohos/hap/PocketNT-release-signed.hap, SIGNING_PROFILE names the signing configuration
```

`build_app.sh` runs `build_kernel.sh` and `build_host.sh` (the native libraries into `build/ohos/native/`), then
`scripts/build_driver.sh` and `scripts/build_shell.sh` (the Windows components into `build/guest/`, as for every
host), stages everything into the entry module and runs hvigor.

Install with `hdc install -r build/ohos/hap/PocketNT-release-signed.hap`; `VERSION` must be at least the
installed one.

## How the processes fit together

```
app (ArkTS + libpnt_ohos.so)
 ├─ native child: libpnt_ohos_child.so:PntOhosSession   pocketnt --session, with the kernel inside
 │    └─ fork service: every Windows process
 └─ native children on request: libpnt_ohos_renderer.so (driver/gpu), libpnt_ohos_vulkan.so (driver/vulkan)
```

HarmonyOS lets only the app's own process start native child processes, so the kernel cannot fork its helpers
itself: the session asks the app over a socket pair, and the app starts the child and passes it the descriptors
through IPC (`host/graphics/graphics_launcher.cpp`). The display, input and sound go over the session host's socket
(`kernel/src/win32k/host.cpp`): the frame buffer as shared memory, audio as a stream descriptor, and lines of text
for input and control. The display receives the same dirty rectangles as Android and acknowledges each update
after reading it. It keeps a short local history for recycled HarmonyOS surface buffers.
