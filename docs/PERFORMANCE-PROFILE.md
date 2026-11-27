# Frame profiling: hasil parsial, 27 November 2026

## Ringkasan penerimaan

**Belum memenuhi tujuan optimasi gameplay.** Profiler opt-in, audit flags,
regresi, TSan unit, Vulkan validation pada title, serta APK dual-ABI selesai.
Seluruh percobaan navigasi yang diperiksa masih menunjukkan intro/title
`PRESS START`; `CONTINUE` dan gameplay kota belum terverifikasi.
Karena syarat **measure first**, tidak ada optimasi algoritme renderer yang
diterapkan atau klaim penurunan frame time. Perubahan flags Android adalah
koreksi konfigurasi build, bukan optimasi terukur Before/After.

Bukti lokal: `/home/alikmakanmie/Projects/uspm-port/build/perf-evidence-20261127/`.
`checks.json` mencatat penerimaan parsial; `SHA256SUMS` mencakup arsip log,
JSONL, manifest save, screenshot, dan binary instrumented. HOME/cache/save
salinan tidak ikut diarsipkan. Nama `city-*`, `continue-menu`, atau `settings`
pada screenshot adalah label waktu capture, **bukan bukti scene tersebut**.

## Batas perubahan

- Pertahankan perubahan lokal yang sudah ada, kualitas grafis default, cap 30 FPS.
- Jangan akses `backup-*` atau `city-save-snapshot/`; jangan menjalankan Waydroid atau HTTP server.
- Semua peluncuran game memakai HOME salinan dan `timeout --signal=INT --kill-after=3s 55s`.
- Tidak melakukan commit, push, atau release.

## Urutan kerja

1. Audit build Release dan hot path; pasang instrumentasi saja.
2. Build profil; ukur Before dengan save kota salinan dan input terjadwal.
3. Pilih perubahan berdasarkan breakdown Before, bukan asumsi.
4. Ulangi skenario identik; pisahkan cache cold/warm dan startup/gameplay.
5. Jalankan regresi, TSan, Vulkan validation tanpa profiler, build APK dual-ABI.
6. Catat data mentah, keterbatasan, hash save asli dan APK.

## Profiler

`-DUSM_ENABLE_PERF_PROFILE=ON` mengompilasi instrumentasi; `USM_PERF_PROFILE=1`
mengaktifkannya saat proses mulai. Keduanya default OFF. Build normal menghapus
semua macro profil, termasuk evaluasi argumennya; tidak ada clock, counter,
alokasi, format string, atau logging profil pada hot path.

`USM_PERF_OUTPUT=/absolute/path/frames.jsonl` memilih hasil. Buffer tetap 8192
frame; penulisan batch setiap 300 frame dan saat SDL quit. Tidak ada alokasi
per-event. Counter lintas-thread atomic; stack scope thread-local; output
diserialisasi. Durasi scope exclusive agar tahap bersarang tidak dihitung ganda.

`guest_other` adalah sisa wall time setelah tahap host terukur, bukan ukuran CPU
guest murni; mencakup host lain yang belum diinstrumentasi. `gpu_wait` adalah
CPU blocking (fence/timeline, acquire, present), bukan GPU timestamp. Tahap yang
berjalan paralel di beberapa thread dapat melebihi wall time. Batch I/O profiler
di luar interval frame berikutnya; angka ini tidak menggantikan uji profiler OFF.
Frame pertama dibuang untuk menghindari boot tercampur ke gameplay. Persentil
menggunakan nearest-rank. Tidak ada penggantian cap FPS atau kualitas render.
Flag JSONL `gameplay` mengikuti heuristik draw renderer, bukan konfirmasi
berhasil masuk save kota. Pengukuran tick CPU guest murni dan GPU timestamp
belum tersedia. Buffer penuh menghitung `dropped`; run 55 detik masih berada
di bawah kapasitas.

## Audit awal

- Linux Release: `-O3 -DNDEBUG`; generated guest memiliki override `-O2` disengaja.
- Android sebelumnya memakai native `RelWithDebInfo` (`-O2 -g -DNDEBUG`)
  walaupun varian AGP bernama Release. `app/build.gradle` kini meminta native
  `Release`; host renderer memakai `-O3 -DNDEBUG`, profiler OFF pada kedua ABI.
  `-g` masih muncul untuk simbol native AGP; bukan pengaktifan assert.
  Generated guest tetap memiliki override `-O2` terakhir. Flags aktual disimpan
  dalam `build-flags.json`, bukan disimpulkan dari nama APK.
- LTO belum diaktifkan; jangan menambah tanpa ukuran manfaat/kompatibilitas.
- Renderer sudah mempunyai upload ring 32 MiB/frame, tiga frame-in-flight,
  descriptor cache per-frame, SPIR-V disk cache, dan `VkPipelineCache` disk.
- Cache pipeline yang diwarisi memuat blob langsung, mencoba cache kosong bila
  pembuatan gagal, lalu menyimpan berkala setiap 600 present. Validasi eksplisit
  header vendor/device/UUID belum ditambahkan; jangan mengklaim fitur itu selesai.
- `vkQueueWaitIdle` hanya swapchain resize/destruction; tidak ada
  `vkDeviceWaitIdle` dalam frame normal.
- Depth attachment memakai `STORE_OP_STORE`; belum diubah menjadi `DONT_CARE`
  karena kebutuhan load ulang dan visual kota belum dapat dibuktikan aman.
- Kandidat yang perlu diukur: texture fingerprint/bind/upload, pembuatan
  pipeline/shader, recording draw, ring overflow, limiter/present wait.

## Before / After: kota

`N/A` berarti belum ada pengukuran gameplay yang sah; **bukan nol**.

| Metrik | Before kota | After kota | Cold / warm kota |
| --- | --- | --- | --- |
| Average frame time (ms) | N/A | N/A | N/A |
| P95 (ms) | N/A | N/A | N/A |
| P99 (ms) | N/A | N/A | N/A |
| Max spike (ms) | N/A | N/A | N/A |
| Pembuatan pipeline | N/A | N/A | N/A |
| Upload tekstur/frame | N/A | N/A | N/A |
| Draw calls/frame | N/A | N/A | N/A |

Tidak ada daftar 2–3 bottleneck terbesar yang terbukti. Kandidat di bawah ini
adalah hasil audit, **bukan ranking performa**:

| Kandidat | Temuan | Keputusan |
| --- | --- | --- |
| Shader/pipeline stutter | Cache SPIR-V dan pipeline disk sudah ada; sampel title stabil tidak membuat pipeline | Jangan menggandakan cache atau mengklaim manfaat cold/warm kota |
| Buffer/descriptor churn | Ring persisten dan cache descriptor per-frame sudah ada; title stabil tidak membuat buffer atau overflow ring | Jangan mengganti allocator tanpa baseline kota |
| Texture dirty-check/unswizzle | Instrumentasi hit/miss/hash/upload tersedia; title stabil tidak mengunggah tekstur | Jangan mengubah cache/format/depth berdasarkan title |

### Angka preflight title saja — bukan Before kota

Sumber: `navigation-03/frames.jsonl`, interval elapsed **43.5–52.9 s**,
276 frame. Ini satu run, tidak memiliki pasangan After dan tidak membuktikan
perbaikan performa.

| Avg (ms) | P95 (ms) | P99 (ms) | Max (ms) | Pipeline create | Upload tekstur/frame | Draw/frame |
| --- | --- | --- | --- | --- | --- | --- |
| 34.052028 | 34.730462 | 34.877606 | 35.001049 | 0 | 0 | 16 |

Percobaan preflight paling awal terhambat window/compositor yang belum aktif.
Aktivasi window memperbaiki kondisi pengujian, **bukan optimasi renderer**.
`input-diagnostic` dan `input-xtest` memuat validation layer; profiler mencatat
2,388 dan 2,334 input polls. Fokus diverifikasi milik PID game sebelum injeksi.
Percobaan XSendEvent/XTEST serta F12/Return/F10 belum menghasilkan screenshot
CONTINUE/Settings/kota. Tidak ada pesan perubahan `CHEAT-PAD-TRACE` yang aktif.
Akar masalah belum ditetapkan; hitungan poll bukan bukti input sampai ke guest,
dan hasil ini bukan kesimpulan bahwa semua input game rusak.

## Perubahan kode ronde ini

| File | Perubahan terlokalisasi |
| --- | --- |
| `CMakeLists.txt` | Opsi compile-time `USM_ENABLE_PERF_PROFILE=OFF`; definisi target; Release Android `-O3`/`NDEBUG` |
| `app/build.gradle` | Varian release meminta native `CMAKE_BUILD_TYPE=Release` |
| `native/perf_profile.h`, `native/perf_profile.cpp` | Profiler fixed-capacity, atomic counters, exclusive nested timing, JSONL/distribusi |
| `native/main.cpp` | Init profiler, scope limiter, flush saat SDL quit |
| `native/input.cpp` | Counter input poll saja |
| `native/vulkan.cpp` | Scope/counter assemble, texture, shader/pipeline, draw, upload/descriptor, sync/present; algoritme tidak diubah |
| `native/vk_shader.cpp` | Scope compile/translation; counter SPIR-V cache hit dan compile |
| `src/d3d/d3d8.cpp` | Batas frame setelah pacing |
| `tests/perf_profile_test.cpp`, `tests/run_perf_tests.py` | Tes distribusi, ON/OFF, argument-elision, nested scope, atomic multithread, regresi wajib |
| `tests/run_perf_profile.py` | HOME terisolasi, salinan save, timeout wajib, input terjadwal, screenshot, hash, analisis JSONL/validation |
| `tests/perf_city_scenario.json`, `tests/perf_input_diagnostic.json` | Jadwal percobaan input; belum merupakan skenario kota yang lolos penerimaan |
| `docs/PERFORMANCE-PROFILE.md` | Audit, prosedur, hasil dan batas verifikasi |

Perubahan lokal yang sudah ada pada README, cheat/game info, menu, dan options
dipertahankan. `sdk/runtime/kernel/files.cpp` tidak diedit:
`863550ee9e390a45217120bed354a8182ca8de73da23c49546db138af7016b92`.

## Verifikasi

| Pemeriksaan | Hasil nyata | Batas |
| --- | --- | --- |
| `run_perf_tests.py` | PASS; C++20, `-Wall -Wextra -Werror` | Profiler ON/OFF; save 6 mode; HUD/UI/skinning/render-state/R45 shader |
| Savegame | mapping, capacity, flush, signature, overlapped 64 sektor, cycle PASS | Unit/regresi, bukan load kota visual |
| `run_camera_tests.py` | PASS | Production input, guest Xbox decoder, Android Java axes |
| `run_settings_tests.py` | PASS | Tidak menggantikan acceptance panel pada game hidup |
| Profiler TSan | PASS, tidak ada laporan race | Profiler unit multithread, bukan keseluruhan proses game |
| Settings/input TSan | PASS, tidak ada laporan race | Settings/concurrency/production-input unit, bukan renderer Vulkan penuh |
| Linux Release profiler OFF | Build PASS; 0 simbol `perf::`; tidak ada `frames.jsonl` pada run OFF | Compile-time OFF juga diuji tidak mengevaluasi argumen macro |
| `VK_LAYER_KHRONOS_validation`, profiler OFF | Layer dimuat; 0 `Validation Error`, 0 `VK_ERROR` | Intro/title saja pada RADV RENOIR; bukan acceptance kota atau Android |
| `draw_fail=0` | **Belum terverifikasi** | Runtime tidak mengeluarkan field `draw_fail`; tidak boleh dianggap nol |
| Screenshot HUD/karakter/kota | **Belum terverifikasi** | Capture terakhir masih `PRESS START` |
| Save asli | SHA-256 7 file tetap; salinan juga tetap | `display.bin` dikecualikan karena persistensi display, bukan slot save |
| APK | Build Release dual-ABI; verifikasi metadata/signature PASS | Belum diinstal atau diuji gameplay pada perangkat Android |

Run OFF berakhir dengan status timeout 124 setelah 55 detik; runtime mencatat
`Exit (0)` sesudah SIGINT. Ini penghentian sesuai batas uji, bukan exit 0 dari
perintah timeout. Detail: `validation-off/result.json` dan `runtime.log`.
Screenshot pemeriksaan: `validation-off/scene-after.png`.

GPU uji Linux: AMD Radeon Graphics, RADV RENOIR, vendor `1002`/device `164c`,
Vulkan device `1.4.354`; validation layer terpasang `1.4.363`.

## APK lokal

- Path: `/home/alikmakanmie/Projects/uspm-port/app/build/outputs/apk/release/app-release.apk`
- SHA-256: `db32ded70200f13b0525318b76a3466e1ead3a787a8a69dfe462087a4f8c482b`
- Package `com.racas.usm`, versionCode `48`, versionName `0.48-beta`, minSdk `29`, targetSdk `34`.
- Kedua `lib/arm64-v8a/libmain.so` dan `lib/x86_64/libmain.so` ada.
- Temurin JDK `21.0.13`; Gradle `BUILD SUCCESSFUL`, 51 tasks, 6m 2s.
- `apksigner verify --min-sdk-version 24 --verbose`: **v2=true, v3=true**.
  Verifikasi biasa mengikuti minSdk manifest 29 dan hanya memverifikasi v3
  untuk rentang itu (`v2=false`); bukan bukti blok v2 hilang. Kedua blok signing
  juga diperiksa langsung: v2 `0x7109871a`, v3 `0xf05368c0`. Tidak dilakukan
  re-signing untuk mengubah laporan verifikasi.

Binary Linux normal saat selesai:
`1a0ebec5a341edf7839b9b4e78d89d1c457464bb5ca9bd475a1d37c19951c017`.
Binary instrumented di arsip:
`117d323c2ff307195083115c41522d43ee759a5c09b11da6539b249b60f040d9`.

## Perintah reproduksi

Jalankan dari desktop uji dengan X11/Xwayland, `xdotool`, dan Python/Pillow.
Path output setiap run harus baru. Harness menyalin HDD biasa, menolak entri
symlink/protected, mempertahankan sumber, dan memakai timeout wajib; tidak
meluncurkan Waydroid atau HTTP server. Cache driver Mesa dimatikan secara sama
untuk run yang dibandingkan; `--warm-from` hanya menyalin cache milik aplikasi.

```bash
ROOT=/home/alikmakanmie/Projects/uspm-port
cmake -S "$ROOT" -B "$ROOT/build" -DCMAKE_BUILD_TYPE=Release -DUSM_ENABLE_PERF_PROFILE=ON
cmake --build "$ROOT/build" -j 4
python3 "$ROOT/tests/run_perf_profile.py" --output /tmp/usm-profile-cold-NEW \
  --scenario "$ROOT/tests/perf_city_scenario.json"
python3 "$ROOT/tests/run_perf_profile.py" --output /tmp/usm-profile-warm-NEW \
  --scenario "$ROOT/tests/perf_city_scenario.json" --warm-from /tmp/usm-profile-cold-NEW
```

**Dua perintah run di atas masih percobaan navigasi, bukan benchmark kota yang
terbukti.** Sebelum menyebut hasil Before/After, pastikan screenshot benar-benar
CONTINUE/kota, perbaiki jadwal input bila perlu, pilih window gameplay yang sama,
dan pisahkan startup/kompilasi dari interval stabil. Capture sendiri menambah
kerja readback; letakkan capture di luar window pengukuran final.

```bash
cmake -S "$ROOT" -B "$ROOT/build" -DCMAKE_BUILD_TYPE=Release -DUSM_ENABLE_PERF_PROFILE=OFF
cmake --build "$ROOT/build" -j 4
python3 "$ROOT/tests/run_perf_profile.py" --output /tmp/usm-validation-off-NEW \
  --profile-off --validation --scenario "$ROOT/tests/perf_input_diagnostic.json"
cd "$ROOT"
python3 tests/run_perf_tests.py
CXX=clang++ python3 tests/run_perf_tests.py --tsan
python3 tests/run_camera_tests.py
python3 tests/run_settings_tests.py
CXX=clang++ python3 tests/run_settings_tests.py --tsan
JAVA_HOME="$ROOT/jdk-21" PATH="$ROOT/jdk-21/bin:$PATH" ./gradlew :app:assembleRelease --max-workers=4
"$ROOT/android-sdk/build-tools/34.0.0/aapt2" dump badging \
  "$ROOT/app/build/outputs/apk/release/app-release.apk"
"$ROOT/android-sdk/build-tools/34.0.0/apksigner" verify --min-sdk-version 24 --verbose \
  "$ROOT/app/build/outputs/apk/release/app-release.apk"
sha256sum "$ROOT/app/build/outputs/apk/release/app-release.apk"
cd "$ROOT/build/perf-evidence-20261127"
sha256sum --check SHA256SUMS
```

## Yang masih diperlukan

1. Tetapkan jalur input/save yang benar-benar membawa game ke kota di HOME uji;
   jangan mengubah kode gameplay atau menganggap input terjadwal sebagai bukti.
2. Ambil Before kota; identifikasi 2–3 biaya terbesar; baru lakukan perubahan
   terlokalisasi dan ukur After/cold/warm yang identik.
3. Lengkapi acceptance visual kota/HUD/karakter, `draw_fail` yang benar-benar
   dilaporkan, cakupan TSan yang relevan, dan gameplay Android nyata.

Tidak ada commit, push, atau GitHub Release. Berhenti pada hasil lokal parsial;
tujuan optimasi belum dinyatakan selesai.
