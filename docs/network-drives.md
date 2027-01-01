# Read-only SMB 3 network drives (experimental)

## Build

Use the Android build prerequisites in [development.md](development.md), including Zig.
The SMB helper is optional. Point the build at a separate checkout of
[libsmb2](https://github.com/sahlberg/libsmb2). The tested revision is shown below.

```sh
git clone https://github.com/sahlberg/libsmb2.git ../libsmb2
git -C ../libsmb2 checkout 0c773fceb7371c59c3cbbf84183ce0aa15f02e37
export LIBSMB2_SOURCE="$(cd ../libsmb2 && pwd)"
./scripts/build_apk.sh
```

This builds the ARM64 Windows network provider as an asset and a separate Android
executable with libsmb2 linked statically. Review the dependency's licensing and
source distribution requirements before distributing an APK. Leaving the variable
unset keeps the normal build free of this dependency.

## Connect

In File Explorer, choose **This PC → Map network drive**. Select a free letter
from F through Z, enter `\\server\share`, disable reconnection at sign-in and
choose to connect with different credentials. The Android NAS menu is a fallback
for Y:. Disconnect before switching shares. Do not send passwords or logs
containing private paths with a report.

The modern Windows prompt requires the matching inbox Microsoft.UI.Xaml.CBS
framework from your own Windows image. If already present under Windows/SystemApps,
register it from guest PowerShell if necessary, then restart the guest.

```powershell
Add-AppxPackage -Register C:\Windows\SystemApps\Microsoft.UI.Xaml.CBS_8wekyb3d8bbwe\AppxManifest.xml -DisableDevelopmentMode -ErrorAction Stop
```

The APK contains no Windows components. When the framework is absent the
provider uses classic CredUI. Cancelling either prompt ends the request.

## Limits

* One encrypted SMB 3 share per session. No writes to the server, saved credentials,
  automatic reconnection, or mapping a subfolder. Y: backs the mapping internally.
  Mapping Z: shadows the usual hidden host drive while connected.
* Directory listings are snapshots until reconnection. Ordinary reads fetch ranges.
  Memory-mapped files are cached privately, up to 512 MiB per file. Local cache
  cleanup is best effort. Treat the guest as trusted.
* The desktop framework index and app-hive snapshot support cover this registration
  path only. The XAML renderer handles the two-stop vertical outlines used here.
  The broker palette fallback and automatic keyboard detection depend on those visuals.

## Tests

Run the offline bridge test on Linux with the same libsmb2 headers.

```sh
tmp=$(mktemp -d)
c++ -std=c++17 -I"$LIBSMB2_SOURCE/include" app/nas/test.cpp -o "$tmp/test"
printf 'server\nshare\nuser\ndummy\n' | "$tmp/test" "$tmp/cache"
```

For the offline UI regression, build the guest test and run it in PocketNT.

```sh
zig cc -target aarch64-windows-gnu -Os -nostdlib -Wl,--entry,start app/nas/dialog.c -o dialog.exe -lkernel32 -luser32 -lcredui -lole32
```

At 175% scale, cancel the first prompt and drag the second by its title bar.
Release, then touch each field. Check that the Android keyboard appears, the
password stays masked and the desktop still responds. Submit dummy data and
check for an unpack result of 0. Repeat with Escape, Cancel and the close button.
The owner should report 1223 and no white overlay should remain. The test does
not contact a server. For an actual mapping on Z:, app/nas/probe.c checks the
drive type, connection, free space and directory access without printing filenames.
