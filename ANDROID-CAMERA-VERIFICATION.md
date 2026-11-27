# Android camera controls — audit and verification

## Status

Camera input changes implemented and host regressions passed. Clean Android release APK (`0.47-beta`, `versionCode=47`) built for `arm64-v8a` and `x86_64`. Untracked template launcher artwork was replaced with a temporary original geometric XML adaptive icon (`@drawable/ic_launcher_beta`) pending dedicated Ultimate Spider-Man artwork, and the legacy `europe.patch` regional patch was removed.

No Android device was connected to ADB during verification. Actual on-screen gameplay direction, feel, physical-controller behavior and launcher-mask appearance remain device-test items.

## Root causes (established before production edits)

- `native/touch.cpp` accumulated right-side drags into mouse-count atomics. The USM integration has no consumer calling `TakeMouse`, and `touch::Apply()` populated only the left stick. Touch camera therefore never reached the Xbox right axes. The original regression produced `L=(22754,15169), R=(0,0)`.
- Java only forwarded `AXIS_Z/AXIS_RZ`, excluding controllers exposing right stick as `AXIS_RX/AXIS_RY`. Its source test used a nonzero mask intersection instead of checking complete Android source masks.
- SDL and Java loose axes were merged before radial deadzone shaping. Noise from one source could survive using the other source's magnitude; the original regression yielded `R=(20000,-4915)` where the independent-source result must be `(20000,0)`.
- A finger sliding off a button became a camera-look finger, and several action buttons also permitted look deltas. This conflicted with independent action/camera ownership.
- Touch movement assigned left axes directly instead of preserving the larger active physical input.

The Xbox ABI was **not** broken. Classic Xbox has 8 analog button bytes, unlike Windows XInput. The existing shim writes signed 16-bit right axes at `XINPUT_STATE+0x12` and `+0x14` (`GAMEPAD+0x0e` and `+0x10`). Those offsets are preserved.

The real generated decoder removes 7000 units, scales the remainder, then discards results below 0.1. The first nonzero integer input is `±9577`; `±9576` is still zero. Decoder ID 7 consumes positive RX, while ID 8 negates RY. Android down-positive Y is converted to Xbox up-positive Y once before the decoder.

## Changes

- `UsmActivity.java` and `GamepadAxes.java`: complete source-mask matching; right-stick pair selection from centered motion ranges; fallback `RX/RY`; reject unipolar trigger ranges as sticks; apply device flat values; retain standard loose-axis behavior when virtual devices expose no range metadata. Existing SDL event forwarding remains.
- Java touch events retain SDL's native `getPointerId()` route, avoiding duplicate JNI streams. Cancellation additionally clears touch state without clearing physical-controller state.
- `native/stick_input.h` and `native/input.cpp`: shared finite/clamped signed-axis conversion; independent SDL/loose shaping before per-axis larger-magnitude merge; no idle-source zero overwrite; release loose-state mutex before entering touch release; serialize mutable poll diagnostics.
- `native/touch.cpp`: one owner per movement/camera role; duplicate pointer downs ignored; action gestures never become camera gestures. Free right-side space acts as a floating camera stick using 12% of screen height as full travel, 0.65 sample smoothing and a 2% touch deadzone. Touch sensitivity and inversion settings remain usable. Active touch camera output is mapped beyond the verified engine threshold. Pointer up/cancel and release clear camera immediately; returning to its anchor clears without a smoothing tail.
- Logs limited to one per 500 ms: `[CAMERA-RAW]`, `[CAMERA-TOUCH]`, `[CAMERA-XINPUT]`. The final marker logs the actual values written by `XInputGetState`, including the return to zero.

## Reproducible regression suite

```bash
python3 tests/run_camera_tests.py
```

Passed:
- Simultaneous left movement and right camera; camera release preserves movement.
- Action-button slide cannot feed mouse/camera.
- Stronger physical axes survive touch merge; idle/released touch preserves physical axes.
- Pointer ownership, duplicate down, secondary pointer release, and SDL canceled events.
- Anchor reset, negative X/Y, release-all, and concurrent poll/event/release stress.
- Independent source deadzones, full signed endpoints, finite-value guards, Android Y polarity, and button preservation.
- Actual XAPI shim plus the unmodified generated game's decoder: byte offsets, bounds, stack cleanup, nonzero camera decode, threshold boundary and polarity. Example: `RX=24485, RY=18005` decodes to `(0.678581,-0.427097)`.
- Pure Java centered-axis/fallback/trigger/flat selection.

ThreadSanitizer build (`-fsanitize=thread -O1 -g`) of all touch scenarios (`look`, `button`, `merge`, `fixed-pointer`, `pointer`, `reset`, `concurrent-settings`, `concurrent`) passed with no reported data race. Existing standalone `hud_projection`, `hud_render`, `nv2a_methods`, `nv2a_program`, `r45_shader`, `render_state`, `savegame`, `skinning`, `ui_layering`, and `vk_capture` tests passed. `git diff --check` passed.

## Android build and package verification

Executed from repository root:

```bash
JAVA_HOME="$PWD/jdk-21" ANDROID_HOME="$PWD/android-sdk" \
ANDROID_SDK_ROOT="$PWD/android-sdk" CMAKE_BUILD_PARALLEL_LEVEL=2 \
./gradlew clean :app:assembleRelease --no-daemon --max-workers=2 \
-Dorg.gradle.jvmargs=-Xmx2g
```

Result: `BUILD SUCCESSFUL in 5m 20s`; Gradle/NDK/AAPT2 errors: none. Existing warnings remain for SDL's deprecated sensor API, deprecated Java APIs, and `extractNativeLibs` packaging configuration; warning-free status is not claimed.

APK: `app/build/outputs/apk/release/app-release.apk`

- Size: `22512841` bytes.
- SHA-256: `b5c12f776a13401d0e261c25071b8865d91874b91e66027758dacdb63e785857`.
- `apksigner verify --verbose --min-sdk-version 24`: verifies; APK Signature Scheme v2 (`true`) and v3 (`true`), one signer (`CN=Android Debug`, SHA-256 `072df595f2c51b424aa34171f168475fd8bfd5fa4e6c5f07932bdb5cba0a90b2`).
- `aapt2 dump badging`: `com.racas.usm`, `versionCode='47'`, `versionName='0.47-beta'`, min SDK 29, target SDK 34, both ABIs (`arm64-v8a`, `x86_64`).
- Packaged application label: `Ultimate Spider-Man Android`.
- Packaged application icon: `res/BW.xml` adaptive icon referencing `res/R4.xml` (`@drawable/ic_launcher_beta`, temporary original geometric XML icon; no legacy PNG launcher icons packaged).

```bash
android-sdk/build-tools/34.0.0/aapt2 dump badging app/build/outputs/apk/release/app-release.apk
PATH="$PWD/jdk-21/bin:$PATH" android-sdk/build-tools/34.0.0/apksigner verify --verbose --min-sdk-version 24 --print-certs app/build/outputs/apk/release/app-release.apk
```

## Device acceptance checklist — not yet executed

- [ ] While moving with left thumb, drag free right-side space in all directions. Confirm camera rotation and acceptable sensitivity; lift only right finger and verify camera stops immediately.
- [ ] Hold A/B/X/Y, triggers and swing/jump while moving/camera-looking with other fingers. Confirm no ownership stealing or button-induced camera rotation.
- [ ] Exercise secondary-finger up, gesture cancel, app pause/resume and focus loss. Confirm no drift or stuck movement/buttons.
- [ ] Connect standard `Z/RZ` controller, then an `RX/RY` controller. Verify right X/Y rendered direction, left movement, buttons and triggers. Release both sticks and confirm no visible drift.
- [ ] Mix touch with a connected idle controller, then move both sources oppositely. Confirm stronger input wins per axis and releases do not zero the other source.
- [ ] Inspect the logs for raw pair, touch displacement and final `state+0x12/state+0x14`; verify return to zero.
- [ ] After a real local USM image is supplied, generate all legacy/round/adaptive resources, update manifest roundIcon, rebuild and re-run badging. Verify circular, squircle and rounded-square masks visually. **Blocked pending artwork.**
