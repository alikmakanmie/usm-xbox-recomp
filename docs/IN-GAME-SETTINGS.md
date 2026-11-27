# In-game settings audit — 2026-11-27

Baseline: v0.47-beta. Audit completed before feature writes.

- UI: native ImGui `src/common/menu.cpp`; gear in `native/touch.cpp`, F10 host binding. Java only forwards/cancels input. Existing panel shows cheats, while legacy settings rows contain BLACK-specific options. Reuse native overlay; no Java dialog.
- Persistence: `native/main.cpp` reads/writes app-specific `usm.toml`, plus `layout.toml` layout. Existing plain fields and direct truncating saves need synchronization and atomic replacement.
- Resolution: `RenderScale`, `VulkanBackend::ApplySettings` already submit/wait, retire targets and recreate lazily between frames. Keep R46 projection math untouched.
- AF: `StageSampler` builds/caches by sampler parameters and clamps `maxSamplerAnisotropy`; device feature enabled when available. Existing zero means guest default, NOT off. Add an explicit disabled value.
- VSync: `AcquireImage` detects mismatch; `CreateSwapchain` waits GPU and selects present mode. Surface may force FIFO; report effective capability.
- FPS: host cap defaults 30. Source explicitly warns Bink pacing hook is absent (`HAS_BinkWait=0`), frame-timed films/game logic can accelerate. Lock safe 30; no 60/unlimited UI.
- FPS counter: existing option has no active native draw. Add lightweight ImGui background counter at top center, away from health/minimap corners.
- Screen filter/FXAA/SSAA: `DrawFrame` and `native/vk_shaders.h` implement post processing; SSAA also changes render scale. Expose only Off/FXAA this round, retaining SSAA config compatibility.
- Bloom: switch reaches inherited `GlowComposite` heuristic, but no verified USM bloom pass. Do not expose.
- Fog: `FillFogConstants` reads guest render state, not `Options::fog`. Do not expose.
- FOV/viewmodel FOV/draw distance/reload blur: inherited BLACK rows; no verified USM implementation. Do not expose.
- Dynamic resolution: actual controller exists; omit UI this round. Preserve validated config compatibility.
- Camera: SDL and Android loose sources shaped independently BEFORE merge (`stick_input.h`). Touch has separate sensitivity, smoothing and calibrated engine threshold 9577. Preserve threshold and ownership. Inversion must precede merging; never invert a merged physical/touch result twice.
- Linux: keep `touch::Draw()` no-op. F10 opens native settings.

## Delivered local candidate

Gear/F10 now opens Graphics and Camera / Controls in the existing native overlay; the existing cheats page remains accessible. Panel size follows the viewport; sliders show live values, use larger touch targets, and avoid the inline text mode that interfered with keyboard navigation. Close and category reset remain outside the scrolling body. Linux touch drawing remains a no-op.

Active graphics: resolution scale 50–125%, 5% steps; AF Off/2x/4x/8x/16x restricted to device capability (plus legacy Game default); VSync when the surface offers an alternative to FIFO; top-center FPS counter; Off/FXAA; the existing nine screen-filter modes. Fixed 30 FPS is informational, not an adjustable unsafe cap. Presets, bloom, fog, FOV, viewmodel FOV, draw distance, reload blur, HDR and dynamic-resolution controls are omitted. Existing SSAA/HDR/dynamic-resolution config remains readable and bounded; moving the resolution slider selects fixed resolution.

Active camera: separate touch and physical right-stick multipliers 0.25–3.00x; physical right-stick radial deadzone 0–30%, independently applied to SDL and Android fallback before merging; shared invert X/Y before source merging. Touch retains its own 2% threshold, smoothing, pointer ownership and calibrated Xbox minimum 9577. Sensitivity/inversion now apply when sampling held touch input, so changing them takes effect even without another motion event. Android also has touch visibility and 20–100% opacity. Gear remains accessible when buttons are hidden. Each category resets itself; input is blocked while the panel is open, simulation continues. Opening/closing cancels held gestures and pending look deltas.

`settings::Store` serializes complete snapshots with a mutex. UI-owned legacy fields are staged only under `app::UiLock`; Vulkan latches its own snapshot at frame boundaries, input consumes copied snapshots. Sampler parameters select existing cache entries safely, or create a new sampler; old samplers remain alive. Render-scale changes use the existing submit/wait/retire target path. Saves use a checked temporary write/close followed by rename; failed writes preserve the previous config. Signed config integers, NaN/infinite sensitivity, wrong types and out-of-range values are validated. Legacy layout opacity and vertical inversion migrate when new keys are absent.

No changes to `files.cpp`, R46 projection helpers, skinning, guest camera decoder, or Java axis selection. Diagnostic defaults remain off (`rapid_fire=0`, no frame-dump/save-trace opt-in). No backup directories, Waydroid or HTTP server used during implementation and verification.

## Verification

- `python3 tests/run_settings_tests.py`: PASS, C++20 `-Wall -Wextra -Werror`. Production config decode/encode, real file round-trip, failed-write preservation, invalid values, camera math, independent sources, held-touch live changes, panel pointer routing, concurrent reads/writes.
- `CXX=clang++ python3 tests/run_settings_tests.py --tsan`: PASS, `-fsanitize=thread -O1 -g`, zero race reports. Instruments the settings store and production touch/gamepad input paths, not the entire game/Vulkan process.
- `python3 tests/run_camera_tests.py`: PASS, all ten touch scenarios plus native input, Xbox ABI/generated camera decoder and Java axis selection. Generated legacy C++ warning suppression remains limited to the XInput/decoder build; native touch/input tests use strict warnings.
- Existing standalone tests: savegame (mapping, capacity, flush, signature, overlapped 64-sector write, cycle), hud_projection, ui_layering, skinning, render_state, r45_shader, hud_render, nv2a_methods, nv2a_program, vk_capture: PASS with C++20 strict warnings.
- Auxiliary `character_shader_test.py` is stale: fails before shader compilation because its old `3D Character Cel-Shading` source marker no longer exists. Not counted as a passing test; no shader change was made for this feature.
- `cmake --build build -j 4`: PASS. Fresh root CMake configuration uses cached dependencies. The previous legacy `build-linux` configuration was unusable because it still required deleted `europe.patch`; no patch was restored. Existing dependency/compiler warnings remain.
- Native RADV smoke test: every execution used `timeout --signal=INT --kill-after=3s 55s` and `/tmp/usm-settings-validation-home` as HOME. Final run confirmed the Khronos validation instance AND device layers loaded. Validation errors: **0**; `VK_ERROR`: **0**. Timeout status 124 expected; application logged `Exit (0)`. UI navigated through real SDL keyboard events: resolution 75→80→85→90%, AF 2x, VSync off, FPS on, FXAA, CRT Light, then graphics reset (67%, default AF, VSync on, post effects off). Camera sensitivity 1.06x/deadzone 2%/both inversions on saved live; camera reset restored 1.00x/0%/off. Saved TOML and loader log were asserted by the acceptance check.
- Xvfb attempt could not present RADV without DRI3 and failed initialization; excluded from successful Vulkan results. Desktop mouse automation through the compositor was unreliable; final acceptance used keyboard. Physical mouse interaction and Android device gameplay are not claimed as tested.
- Native smoke run covers intro/menu rendering, UI resource transitions and post processing. AF is connected to mipmapped game samplers, but its visual quality in a 3D gameplay scene and all Android touch/device acceptance still require hardware testing. No 60 FPS physics claim.
- `git diff --check`: PASS.

Reproduction logs and local UI captures: `.test-cache/settings-verification/` (ignored, local only). `acceptance.txt` records the asserted final run. Native test compiler commands are in the respective logs; all save tests use `/tmp` storage.

## Changed files

- `src/common/live_settings.h`, `settings_config.h`, `settings_bridge.h`: validated snapshots, persistence helpers, UI staging.
- `src/common/menu.cpp`, `options.h`: graphics/camera panel, category resets, live values, counter, input cancellation, staged fields.
- `native/main.cpp`, `dynamic_resolution.cpp`, `vulkan.cpp`: config migration/save, safe timing, snapshot consumers, capability reporting and live sampler/render changes.
- `native/input.cpp`, `stick_input.h`, `touch.cpp`: per-source camera controls, held-touch updates, gesture blocking/routing and opacity/visibility.
- `tests/settings_test.cpp`, `run_settings_tests.py`, `input_camera_test.cpp`, `touch_camera_test.cpp`, `run_camera_tests.py`: strict production-code regressions and TSan coverage.
- `app/build.gradle`, `README.md`, `docs/IN-GAME-SETTINGS.md`: candidate version 48 / 0.48-beta and audit/usage/evidence.

## APK

`./gradlew :app:assembleRelease --offline --no-daemon --max-workers=2 -Dorg.gradle.jvmargs=-Xmx2g -PversionCode=48 -PversionName=0.48-beta`, JDK 21, Android SDK/NDK from local cache: **BUILD SUCCESSFUL**. Both `lib/arm64-v8a/libmain.so` and `lib/x86_64/libmain.so` packaged. AAPT2: `com.racas.usm`, versionCode **48**, versionName **0.48-beta**, min SDK 29, target SDK 34.

`apksigner verify --verbose --min-sdk-version 24`: verifies, **v2=true, v3=true**. Uses the local Android debug signing key, not a production release key. With the APK's declared min SDK 29, default verification can report only v3; the explicit SDK 24 check verifies both signature blocks.

APK: `app/build/outputs/apk/release/app-release.apk`, 22,536,305 bytes (final size/checksum recorded below). This APK contains no original game files.

SHA-256: `2660db110c887dee8e05db54d37ab79109915fc27229bf1469343b5084988267`

## Publication verification

Commit, push to `origin/main` and GitHub pre-release `v0.48-beta` explicitly authorized after local verification. Published v0.47-beta APK was downloaded from GitHub and verified directly: package `com.racas.usm`, versionCode 47. Candidate has the same package, versionCode 48 and versionName `0.48-beta`.

Both APKs have the identical Android Debug signer certificate SHA-256:
`072df595f2c51b424aa34171f168475fd8bfd5fa4e6c5f07932bdb5cba0a90b2`.
Signing identity and version permit a direct update over the published v0.47-beta APK; installation on a physical Android device has not been tested. Candidate signature blocks v2 and v3 verify successfully.

Verified copy: `/home/alikmakanmie/Downloads/usm-r48-beta-arm64.apk`. Despite the requested filename, this APK contains both arm64-v8a and x86_64. SHA-256 matches the candidate above. Release assets contain this APK and a SHA-256 sidecar; APKs, signing keys, game assets and local verification binaries are excluded from the source commit.
