# Ultimate Spider-Man — Android Port (Beta)

**Beta / work in progress** · Android package: `com.racas.usm`

A native Android Vulkan static-recompilation port of the original Xbox version of **Ultimate Spider-Man**, targeting `arm64-v8a` and `x86_64`. Original Xbox instructions are recompiled to C++ ahead of time and run alongside the port's runtime and D3D8-to-Vulkan renderer.

> This is an experimental beta, not a finished port. Automated camera checks and a dual-ABI APK build have passed; real-device gameplay, touchscreen feel, controller compatibility and overall playability still need verification. You must supply your own legally obtained game data.

## Current beta features

- **Android Vulkan rendering:** a D3D8-to-Vulkan pipeline with the port's native runtime.
- **Two ABIs in one APK:** `arm64-v8a` for compatible physical Android devices; `x86_64` for Waydroid and compatible emulators. Vulkan support is required in either case.
- **Mobile touchscreen controls:** multi-touch virtual movement, action buttons and a dedicated camera gesture in free right-side screen space. Movement, camera and action pointers stay separate; lifting or canceling the camera pointer resets its output immediately without stopping another active input source.
- **Physical gamepads:** standard `AXIS_Z` / `AXIS_RZ` camera input with automatic `AXIS_RX` / `AXIS_RY` fallback when centered ranges are advertised. Unipolar trigger ranges are rejected as sticks, device flat values are respected, and each source is deadzone-filtered before the larger-magnitude axes are merged.
- **Mixed input:** touch and physical controls can be used together without an idle source overwriting an active one.

## Controls overview

| Input | Movement | Camera | Actions |
| --- | --- | --- | --- |
| Touchscreen | Drag the left virtual movement control. | Touch free right-side space and drag away from the initial anchor; return to the anchor or lift to stop. Avoid action-button areas. | Use the on-screen Xbox-style action buttons and triggers. A button gesture never becomes a camera gesture. |
| Physical gamepad | Left stick. | Right stick, using `Z/RZ` or the centered `RX/RY` fallback. | Face buttons, shoulders, triggers and D-pad are forwarded to the Xbox pad. |

Exact in-game action bindings and camera direction/feel remain part of beta gameplay validation; this table describes the implemented input routing, not a claim that every controller has been tested.

## Install and provide game data

Requirements: **Android 10 / API 29 or later**, a compatible 64-bit ABI, and **Vulkan 1.1** support. A Waydroid/emulator installation must expose compatible Vulkan support too.

1. Install the APK from this repository's GitHub prereleases. A single APK contains both supported ABIs.
2. Put your own Xbox game disc image (`.iso`), or `default.xbe` with the complete extracted directory tree, in:

   ```text
   /storage/emulated/0/UltimateSpiderMan/
   ```

   A nested `assets/` directory inside that folder is also checked. Preserve the original game directory layout.
3. Grant the storage access requested by the app. Alternatively, use its disc-image import dialog; without shared-storage access it copies into the app-specific `Android/data/com.racas.usm/files/assets/` directory.
4. Use game data matching the **exact US Xbox executable (`default.xbe`) build** that the APK was recompiled from. The legacy regional binary patch was removed for clean public-repository compliance, so only the matching US XBE build is supported; other regions, platforms, or revisions are not interchangeable.

No game download links are provided. Never upload a disc image, extracted game files or generated game recompilation output to this repository.

## Build from source

### Prerequisites

The versions below come from `app/build.gradle`, the Gradle wrapper and `CMakeLists.txt`, rather than a generic Android setup guide.

| Component | Project configuration |
| --- | --- |
| Java | JDK 17 or 21; Java source/target compatibility is 17. The recorded clean Android build used JDK 21. |
| Gradle | **8.7**, supplied by `./gradlew` |
| Android Gradle Plugin | **8.5.2** |
| Android SDK | Platform **34**; Build Tools **34.0.0** for package/signature checks |
| Android NDK | **28.2.13676358** |
| Android CMake | **3.31.6** selected by Gradle; CMake files require at least 3.22 |
| Host tools | Linux shell, Git, Python 3, CMake 3.22+, a C++20 compiler and a native build tool such as Ninja or Make |
| SDL | **release-3.4.16**, fetched by Gradle; other pinned native dependencies are fetched by CMake |
| Game input | Your own executable and locally generated game code, ignored by Git; neither is tracked or supplied |

The public repository does not contain the executable or generated C++ required to link the game. An APK build is possible only after you supply a legally obtained matching input and generate its C++ locally. The prebuilt APK corresponds to the exact input revision used by its maintainer; the executable may vary between builds.

```bash
sdkmanager --licenses
sdkmanager "platform-tools" "platforms;android-34" "build-tools;34.0.0" \
  "ndk;28.2.13676358" "cmake;3.31.6"
```

From the repository root, set `JAVA_HOME` to your JDK installation and `ANDROID_HOME` to your Android SDK installation. Also set `ANDROID_SDK_ROOT="$ANDROID_HOME"` if your environment uses it. The local verification layout uses `jdk-21/` and `android-sdk/`; those directories are ignored and are not part of a clone.

### Generate the game-specific sources

Copy your legally obtained matching executable to `assets/default.xbe`. To extract it from your own original Xbox disc image instead:

```bash
mkdir -p assets
python3 -I tools/xdvdfs.py /path/to/your-own-game.iso default.xbe assets/default.xbe
```

Build the host recompiler and generate the configured 128 partitions:

```bash
cmake -S tools -B out/build/linux-tools -DCMAKE_BUILD_TYPE=Release
cmake --build out/build/linux-tools --parallel 2
out/build/linux-tools/xbe_recomp config/game.toml --xdk "$PWD/sdk/xdk"
```

`config/game.toml` already contains the symbol mapping. The resulting `generated/game/` contains game-derived code and must remain local. The optional `./build.sh` helper combines extraction, recompiler generation and APK assembly; the explicit commands here separate those steps so a clean Android rebuild does not rerun the recompiler unnecessarily.

### Build a clean release APK

With `JAVA_HOME` and `ANDROID_HOME` set and the local game-specific inputs generated:

```bash
ANDROID_SDK_ROOT="$ANDROID_HOME" CMAKE_BUILD_PARALLEL_LEVEL=2 \
./gradlew clean :app:assembleRelease --no-daemon --max-workers=2 \
  -Dorg.gradle.jvmargs=-Xmx2g
```

Output:

```text
app/build/outputs/apk/release/app-release.apk
```

Both `arm64-v8a` and `x86_64` are included by default. Version metadata can be supplied with `-PversionCode=<integer>` and `-PversionName=<name>`; the source defaults are `versionCode=48` and `versionName=0.48-beta`.

**Signing:** `assembleRelease` uses the Android debug signing configuration unless `USM_KEYSTORE`, `USM_KEYSTORE_PASSWORD`, `USM_KEY_ALIAS` and `USM_KEY_PASSWORD` are provided. A debug-signed beta is installable but is not a production-key release. Keep keys/passwords outside Git, and retain the same signing key for compatible updates.

Optional install and package checks:

```bash
adb install -r app/build/outputs/apk/release/app-release.apk
"$ANDROID_HOME/build-tools/34.0.0/aapt2" dump badging \
  app/build/outputs/apk/release/app-release.apk
PATH="$JAVA_HOME/bin:$PATH" "$ANDROID_HOME/build-tools/34.0.0/apksigner" verify \
  --verbose --print-certs app/build/outputs/apk/release/app-release.apk
```

## Camera verification

After configuring/building native dependencies and generating the local game sources:

```bash
python3 tests/run_camera_tests.py
```

The suite exercises production touch ownership/reset behavior, source deadzones, pure Java stick selection, the Xbox XInput shim and the matching generated camera decoder. It needs a host C++20 compiler plus `java`/`javac`; it is not a device gameplay test. The concurrent touch case was also checked with ThreadSanitizer.

See [Android camera audit and verification](ANDROID-CAMERA-VERIFICATION.md) for build evidence, technical details and the still-open device acceptance checklist. `README-USM.md` is an older development snapshot, not the current setup guide.

## Known beta issues and roadmap

- Real-device gameplay testing for the new mobile camera controls (touchscreen and physical-gamepad) is ongoing in `v0.47-beta`. Camera direction, sensitivity, cancel/focus behavior, and mixed-input feel need gameplay feedback.
- Dedicated Ultimate Spider-Man launcher artwork is still pending; `v0.47-beta` uses a temporary original XML launcher icon (`@drawable/ic_launcher_beta`).
- Only the exact matching US Xbox XBE build is supported since the legacy regional patch was removed.
- Overall gameplay completion, compatibility and performance are not guaranteed. Earlier rendering caveats include a dark blue-gray healthbar undertrack and intermittently blank minimap contents; the camera update does not claim to fix them.
- Existing SDL/deprecated Java and native-library-packaging build warnings remain; warning-free status is not claimed.
- Report issues with device/emulator, Android version, GPU/Vulkan driver, ABI, controller model/axis layout and reproduction steps. Do not attach copyrighted data, signing material or private device information.

## Legal and repository contents

This is an unofficial port/recompilation project, not affiliated with or endorsed by the original game's publishers, developers or rights holders. Ultimate Spider-Man and associated names belong to their respective owners.

This repository is for port/recompilation source, build scripts, tests, documentation and required port support resources. Original copyrighted game assets, original executable binaries such as `default.xbe`, disc images, textures and proprietary game data must not be distributed here. You must provide your own legal copy of the game and generate game-specific sources locally. The APK is an application build, not a copy of the game's data files.

Build outputs, APK/AAB packages, SDK caches, keystores, `local.properties`, captures and game-data directories are excluded from version control. The Gradle wrapper and port UI resources are build/support files, not commercial game data. Third-party components retain their own notices, including those under `sdk/`; this README does not grant rights to the original game.

## 0.48-beta in-game settings

Gear (Android) or F10 (Android/Linux) opens the native settings overlay. Graphics and Camera / Controls apply immediately and save to app storage (`usm.toml`). Linux touch drawing remains disabled. Closing/resetting the panel cancels active touch gestures; game input is blocked while it is open, simulation continues.

Graphics: 50–125% scale, hardware-limited AF (Off/2x/4x/8x/16x, plus legacy Game default), VSync when the surface supports alternatives, FPS counter, FXAA and screen filters. Timing remains locked to safe 30 FPS. Unverified inherited bloom/fog/FOV/draw-distance options are omitted. Camera: separate touch/gamepad sensitivity (0.25–3.00x), physical-stick deadzone (0–30%, before source merging), shared invert X/Y; Android additionally exposes touch visibility/opacity. Each category has its own Reset to Defaults.

Strict config, persistence-failure, input and concurrency tests: `python3 tests/run_settings_tests.py`. ThreadSanitizer: `CXX=clang++ python3 tests/run_settings_tests.py --tsan`. Audit and verification: [IN-GAME-SETTINGS.md](docs/IN-GAME-SETTINGS.md). Real Android device acceptance remains required.

Cheats uses session-only atomic state and ignores inherited cheat config keys. No gameplay cheat has passed runtime verification yet, so the tab shows the safety banner and Disable All Cheats without unverified toggles or Black weapon controls. Audit, limitations, tests and local APK verification: [IN-GAME-CHEATS.md](docs/IN-GAME-CHEATS.md).
