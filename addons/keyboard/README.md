# Optional keyboard add-on

This companion APK supplies physical keyboard capture on Android 10-16. PocketNT itself does not declare an accessibility service. The companion is optional; mouse capture and Android 17 native keyboard capture do not depend on it.

The integration includes the official **v0.6.5** tag (`e030b4b3`) and upstream main at `eada81fe`. The improvements accepted from PR #1210 are kept as upstream implemented them.

## Install and use

1. Install the compatible PocketNT build first. An unmodified official APK has no add-on IPC receiver and cannot use this companion.
2. Install `PocketNT-keyboard-addon.apk`. Both APKs must be signed with the same certificate. A separately signed companion cannot attach to an official PocketNT build.
3. Open **PocketNT Keyboard Add-on**, read the explanation, and open Accessibility settings. Enable its keyboard service yourself. No setting is enabled programmatically.
4. PocketNT's menu includes **Capture keyboard (requires add-on)**. Open it for installation instructions, a link to the compatible installed add-on, and a saved capture on/off setting. Turning this setting off disconnects the companion on both phone and external Windows views.
5. Return to a Windows screen in PocketNT. Physical keyboard keys, including Win and Alt+Tab, are routed through PocketNT's existing Windows key translation. Held keys repeat.
6. Open the PocketNT menu or switch to another app to use Android shortcuts. To stop capture entirely, use **Disable keyboard capture** in the add-on or disable its service in Accessibility settings. Uninstalling the add-on leaves PocketNT usable.

Android/OEM security policy may restrict installation or activation of the add-on. Separating it does not guarantee acceptance by Play Protect. The main APK contains neither the accessibility service nor an accessibility-service binding permission.

The add-on UI and the main-app capture menu and explanation cover all 25 supported locales. The add-on exposes the same language list in Android’s per-app language settings. Added translations have not been reviewed by native speakers.

## Build

The main application is built using the normal repository instructions. Build the add-on separately with Python 3, an Android SDK (platform 36 or newer) and a JDK 17 or newer:

```sh
export ANDROID_HOME=/path/to/android-sdk
export JAVA_HOME=/path/to/jdk
export POCKETNT_KEYSTORE=/path/to/the-same-keystore-used-for-pocketnt
export POCKETNT_KS_PASS=your-keystore-password
python3 scripts/build_keyboard_addon.py
```

`POCKETNT_KEY_ALIAS` may select a key. The output is `build-keyboard-addon/PocketNT-keyboard-addon.apk`. The script compiles Java and resources, produces DEX, checks Android API compatibility when the SDK supplies its API database, aligns and signs the APK, and verifies the signature. Each build clears generated Java, class and DEX output to avoid packaging stale classes. It does not build or install PocketNT, access a phone, or generate a signing key.

## Signing and distribution

The proposed release model is a separate, opt-in APK signed by the project with the same certificate as PocketNT. The main app must include the receiver in this PR. This is a proposal for the maintainer to decide, not an existing official distribution channel. There is no automatic download, installation or accessibility enablement. If the project cannot sign both APKs with the same certificate, this transport should not be released as written; it deliberately does not relax identity checks to accept arbitrary companions.

CI builds both debug APKs with one temporary debug key and publishes the companion as a separate artifact. It uses no release key or signing secret. Store-specific signing arrangements, including a store that holds the application's signing key, need to be considered before release.

## IPC and lifecycle

- The bridge is an explicit bound service in `com.pocketnt.keyboard`. A signature permission defined by the main APK gates binding; the bridge additionally checks that the caller UID belongs to `com.pocketnt.app` and matches its own signing certificate.
- PocketNT checks the add-on signature before binding, and validates its UID on every callback. No input broadcast, socket, exported input receiver in the main APK, or network permission is used.
- Binder interface `com.pocketnt.keyboard.v1`: bridge transaction 1 registers a callback binder; callback transaction 1 carries a parcelled `KeyEvent` and returns whether it was accepted; callback transaction 2 releases keys. Callback work is dispatched to the UI thread with a 100 ms queue deadline. Timed-out queued work is cancelled. Work that has already started is acknowledged with its actual result, so a delivered key is not also passed through to Android. Each binding has its own callback; retired bindings cannot send keys or releases into a new session, and an old death notification cannot clear a replacement receiver.
- Only attached, visible Windows views with window focus accept events. The phone view also checks that its menu is closed and its Windows link exists. Android 17 does not bind the companion.
- Input device filtering permits only real alphabetic keyboards. Repeats use Android's configured key repeat timeout and delay, without forwarding a second stream of hardware repeat events. Modifier changes update repeats on the same input device. A consumed press retains ownership of its eventual key-up even after capture ends, so Android does not receive an orphan release.
- Focus loss, menu opening, view detachment, binder disconnection, service interruption and disablement release held guest keys and cancel repeats. No screen content is requested and no keys are logged or persisted.

## Verification

Host-side regression checks, without an Android emulator:

```sh
python3 tests/android/test_keyboard_addon.py
python3 tests/android/test_keyboard_transport.py
python3 tests/android/test_keyboard_release_delivery.py
```

These compile the actual keyboard filter, bridge, app receiver and delivery code against minimal host stubs. They check repeat timing and deduplication, modifier changes, key-up cancellation, reset/disconnect cleanup, device filtering, the Android 17 guard, identity and signature rejection, stale callbacks, queued cancellation and delivery acknowledgement. They also check manifest isolation and all 25 translations. The new filter, bridge and receiver regression cases each fail against the previous PR implementation. They model identity and scheduling, not Android's accessibility policy or platform Binder security enforcement.

On a physical phone, after the owner manually enables the service:

- Hold a letter in Notepad for over one second, then release it. Text must repeat and immediately stop.
- Try Win and Alt+Tab in the focused Windows view, then open the PocketNT menu and switch apps. Capture must apply only to Windows.
- Hold a key while changing focus or disconnecting the add-on. Return to Windows and check for stuck keys or continuing repeats.
- Disable and re-enable the service, and reconnect a physical keyboard.
- Confirm that a differently signed add-on cannot bind and that other applications cannot register an input receiver.
- Repeat with an external Windows display when available. Check that Android 17 continues to use native capture.

After synchronizing with 0.6.5, main-app resources, Java and DEX and the signed companion APK were rebuilt. Native/guest components were not rebuilt locally for this Android-only change; the normal CI APK job builds them. Earlier 0.6.3 development APKs used the upstream-supported x64 driver fallback because ARM64EC tools were unavailable. No new device runtime tests have been run. Android shortcut policy, external displays, Android 17 capture and actual cross-app disconnect/reconnect integration remain unverified on a phone.
