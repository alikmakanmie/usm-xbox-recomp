# Profiling dan optimasi kota — 28 November 2026

## Ringkasan hasil

`PRESS START` berhasil dilewati dengan tombol SDL virtual gamepad, tanpa injeksi
keyboard. Spider-Man, healthbar, dan minimap terverifikasi pada screenshot internal
di dalam interval ukur. Dua optimasi renderer diterapkan setelah baseline kota:
sanitasi posisi dari sumber CPU dan penghilangan command Vulkan yang redundan.

| Frame-time, ms | Before cold | Before warm | After cold | After warm |
|---|---:|---:|---:|---:|
| Frame terukur | 180 | 178 | 205 | 205 |
| Average | 38.904 | 39.218 | 34.059 | 34.093 |
| P50 | 35.628 | 36.080 | 34.188 | 34.142 |
| P95 | 53.473 | 54.115 | 34.873 | 34.859 |
| P99 | 55.122 | 55.660 | 36.300 | 35.206 |
| Maximum | 59.695 | 67.855 | 43.198 | 42.765 |

Average turun **12.46% cold / 13.07% warm**; P95 turun **34.78% / 35.58%**.
Ini satu pasangan cold/warm per versi, bukan confidence interval atau jaminan FPS
pada Android. After masih sekitar 34.1 ms, bukan klaim tepat 33.33 ms setiap frame.

## Lingkungan dan metode

- Root: `/home/alikmakanmie/Projects/uspm-port`.
- Bukti: `/home/alikmakanmie/Projects/uspm-port/build/perf-city-20261128/`.
- Linux, AMD Radeon Graphics, **RADV RENOIR**, Vulkan 1.4.354, driver 06802006
  menurut runtime. Ini pengujian GPU desktop/integrated, bukan benchmark TBDR mobile.
- Renderer host Release `-O3 -DNDEBUG`; profiler compile/runtime ON untuk pengukuran.
- Xvfb privat 1280×720, SDL X11, audio dummy; `MESA_VK_WSI_DEBUG=sw` dan
  `MESA_SHADER_CACHE_DISABLE=true` sama pada kedua versi.
- Setiap proses: `timeout --signal=INT --kill-after=3s 55s`; exit timeout 124
  merupakan penghentian terjadwal. HOME dan seluruh XDG directory terisolasi.
- HDD disalin dari
  `/home/alikmakanmie/workspace/usm-native/city-save-snapshot/hdd`.
  Hash delapan file snapshot dan delapan file HDD aktif diperiksa sebelum/sesudah.
  Sumber tidak ditulisi; `backup-*` tidak dipakai.
- Skenario identik: `tests/perf_gamepad_city.json`; input Start/A melalui
  `tests/perf_gamepad.cpp`, lalu jalan, lompat, dan rotasi right-stick.
  Shim test-only memakai `LD_PRELOAD`, bukan perubahan input shipping.
- Window statistik **46–53 detik**, setelah boot/loading. Capture internal pada
  50 detik berada di window itu; overhead capture tidak dikeluarkan dari statistik.
- Cold mulai tanpa cache aplikasi. Warm menyalin `shadercache/` dari cold versi
  masing-masing, termasuk SPIR-V dan `pipelines.bin`. Cache Mesa dinonaktifkan
  keduanya; cache aplikasi tetap diuji.
- Tidak ada build/test berat bersamaan dengan window benchmark. Cold dan warm
  dijalankan berurutan, bukan paralel.
- Profiler memakai CPU steady-clock dan stage eksklusif, bukan GPU timestamps.
  `guest_other` adalah residu, termasuk pekerjaan/wait host yang belum diberi scope;
  bukan ukuran CPU guest murni. Penulisan batch profiler berada di luar frame-clock
  berikutnya, sehingga angka bukan keseluruhan latency input-ke-display.

Frame-rate berbeda menghasilkan jumlah frame dan lintasan kamera sedikit berbeda
walau input wall-clock sama. Draw/frame justru naik setelah optimasi. Screenshot
bergerak bukan perbandingan pixel-identical; unit sanitasi memeriksa kesetaraan byte.
Snapshot diam 45 detik juga disimpan untuk perbandingan visual tambahan, tetapi
tidak dipakai sebagai bukti bahwa capture itu berada di window 46–53 detik.

## Bukti visual di window ukur

- Before cold: `before-cold/captures/frame-1276.png`, permintaan 50 detik;
  record profiler frame 1276: 50.012456 s.
- After cold: `after-final-cold/captures/frame-1360.png`, permintaan 50 detik;
  record profiler frame 1360: 50.050827 s.
- Kedua gambar diperiksa manual: Spider-Man di bangunan kota, healthbar,
  minimap terlihat. Bukan title atau loading screen.
- `visual-verification.json` mencatat pemeriksaan; flag `scene=UNCONFIRMED` pada
  keluaran runner sengaja tidak dianggap oracle visual otomatis.

![Before dan After kota; baris atas 45 s, baris bawah 50 s dalam window ukur](/home/alikmakanmie/Projects/uspm-port/build/perf-city-20261128/comparison-city.png)

## Ranking bottleneck dan dua patch

### 1. Sanitasi vertex membaca ulang upload buffer yang dipetakan

Baseline menunjukkan `draw_geometry` **32.181 / 32.345 ms/frame**. Dua run diagnostik
tanpa optimasi kemudian memecah scope: `vertex_copy` 31.437 ms/frame, lalu
`vertex_sanitize` **33.721 ms/frame**, sedangkan copy mentah 0.112 ms dan skinning
0.165 ms. Run diagnostik lebih lambat dari baseline; angkanya tidak diganti menjadi
Before utama. Hasil ini mengidentifikasi loop, bukan sekadar dugaan dari title.

Kode lama melakukan memcpy ke mapped Vulkan upload memory, kemudian membaca
posisi float dari tujuan itu untuk setiap vertex. Patch `native/vertex_upload.h`
memeriksa sumber CPU yang masih tersedia, hanya menulis nol ke tujuan jika nilai
nonfinite atau absolutnya >20000. Bulk copy, stride, bytes, padding, bone weights,
skinning, dan ambang validasi tetap sama. Tidak mengubah pemilihan memory type
atau menambah cache tekstur yang berpotensi basi.

After: sanitizer **0.274 / 0.270 ms/frame**. Gabungan stage geometri ekuivalen turun
menjadi **1.552 / 1.625 ms/frame** dari sekitar 32 ms. Unit test membandingkan byte
dengan implementasi referensi, termasuk NaN/Inf, ±20000, signed zero, subnormal,
stride/offset tak sejajar, tail, guard bytes, input tidak berubah, dan alias in-place.

### 2. Command state Vulkan redundan dalam draw dispatch

Before `draw_dispatch` sekitar **0.588 / 0.604 ms/frame**, lebih besar daripada
texture upload dan pipeline creation steady-state. Setelah perbaikan vertex,
ablation tanpa command cache mencatat **0.810 ms/frame**, **0.993 µs/draw**.

Patch `native/draw_command_cache.h` mengingat pipeline, viewport, scissor, blend
constant, dan stencil reference. Command hanya dihilangkan jika nilainya sama.
Descriptor/dynamic offsets serta vertex/index buffers tetap dibind seperti semula.

- Reset pada setiap command-buffer `Begin()` dan setelah renderer ImGui.
- Antar pipeline guest, empat dynamic states tetap dinamis pada semua pipeline
  yang dibuat `EnsurePipeline`, sehingga nilai valid dapat dipertahankan.
- Bind helper/full-screen yang berganti pipeline menginvalidasi dynamic cache;
  tidak mewarisi blend/stencil statis helper secara keliru.
- Unit test mencakup perubahan state, pipeline kompatibel/tidak kompatibel,
  reset command buffer/UI, nilai awal nol, NaN, serta pengulangan state.

Final melewati **3543.60 / 3628.59 command/frame**, yaitu sekitar **87.38% / 87.44%**
dari lima jenis command yang dimonitor. Dispatch **0.677 / 0.742 ms/frame** atau
**0.835 / 0.895 µs/draw**. Ini lebih rendah daripada ablation opt1, tetapi nilai
absolutnya tidak lebih rendah dari Before awal karena draw/frame bertambah dan
run memiliki variasi frekuensi/scheduling. Tidak diklaim sebagai gain FPS terpisah.

### Kandidat yang tidak diubah

- **Present/wait:** Before `queue_present` 2.488 / 2.583 ms/frame, After
  4.112 / 3.258 ms/frame. Tidak diklaim membaik; jalur Xvfb/software WSI ikut
  berpengaruh. Pengujian ini tidak membenarkan perubahan sinkronisasi mobile.
- **Texture hash/upload:** hash sekitar 0.45 ms, upload sekitar 0.01 ms pada Before;
  bukan biaya utama. Fingerprint, MemSig, DirtyEpoch, unswizzle, dan upload tidak
  diubah. Tidak melakukan cache per-frame yang mengasumsikan semua guest writes
  sudah terlacak.
- **Depth STORE:** `BeginRender()` dan fallback `Pass()` memuat kembali depth/stencil
  menggunakan LOAD; terdapat juga jalur pembacaan depth sebagai texture. Tidak
  terbukti discard aman, sehingga STORE tidak diganti DONT_CARE.
- **Pacer:** cap default tetap 30. Limiter kota Before 1.442 / 0.565 ms; After
  0.196 / 0.212 ms. Ini durasi panggilan, bukan pengukuran overshoot deadline.
  Data tidak membuktikan kelebihan ~0.7 ms berasal dari `app::Pace`; After masih
  menyisakan `guest_other` 24.145 / 24.745 ms. Pacer dan guest delay tidak diubah;
  klaim bahwa pacing sudah tepat 33.33 ms tidak dibuat.
- **Pipeline cache:** cold/warm bekerja dan biaya steady-state kecil; tidak menambah
  hardening header yang tidak berkaitan dengan bottleneck terukur.

## Breakdown window kota

Waktu ms/frame, stage eksklusif kecuali baris agregat geometri yang dijelaskan di bawah.

| Stage | Before cold | Before warm | After cold | After warm |
|---|---:|---:|---:|---:|
| Vertex assembly | 0.3543 | 0.3621 | 0.4589 | 0.4810 |
| Texture bind/dirty-check residual | 0.2552 | 0.2616 | 0.3083 | 0.3179 |
| Fingerprint + MemSig hash | 0.4545 | 0.4584 | 0.5236 | 0.5623 |
| Unswizzle/decode/upload recording | 0.0104 | 0.0115 | 0.0091 | 0.0103 |
| Shader lookup/preparation/creation | 0.1223 | 0.1534 | 0.1868 | 0.2086 |
| Pipeline creation | 0.1124 | 0.1275 | 0.1220 | 0.1337 |
| Ring allocation bookkeeping | 0.2379 | 0.2391 | 0.1931 | 0.2117 |
| Descriptor updates | 0.1311 | 0.1320 | 0.1447 | 0.1478 |
| Render targets | 0.0624 | 0.0644 | 0.0951 | 0.0955 |
| Draw classify | 0.4563 | 0.4616 | 0.5821 | 0.5729 |
| Geometry equivalent aggregate | 32.1808 | 32.3452 | 1.5523 | 1.6246 |
| Draw dispatch | 0.5875 | 0.6044 | 0.6767 | 0.7421 |
| Draw-record residual | 0.3731 | 0.3712 | 0.4769 | 0.5153 |
| GPU fence/timeline wait, CPU | 0.0155 | 0.0166 | 0.0187 | 0.0128 |
| Acquire | 0.0096 | 0.0109 | 0.0114 | 0.0107 |
| Present residual | 0.2433 | 0.2409 | 0.2458 | 0.2316 |
| Queue present | 2.4881 | 2.5833 | 4.1120 | 3.2577 |
| Limiter | 1.4425 | 0.5646 | 0.1960 | 0.2118 |
| Vblank hook | 0 | 0 | 0 | 0 |
| Guest/untimed-host residual | 0.6442 | 0.6888 | 24.1451 | 24.7450 |

Geometri After menjumlahkan `draw_geometry`, `geometry_constants`, `vertex_copy`,
`index_audit`, `sampler`, `vertex_sanitize`, `vertex_skin`; child ring/descriptor
tetap berada pada baris masing-masing. Fingerprint dan MemSig masih satu kategori;
unswizzle/decode/staging belum dipisah per-loop, bukan timing transfer GPU.
Profiler tambahan hanya aktif pada build opt-in, tidak mengubah algoritme rendering.

| Counter | Before cold | Before warm | After cold | After warm |
|---|---:|---:|---:|---:|
| Draw/frame | 706.38 | 714.33 | 810.46 | 829.36 |
| Texture resident hit/frame | 1446.25 | 1460.07 | 1531.54 | 1570.82 |
| Texture resident miss, total window | 19 | 20 | 18 | 18 |
| Texture uploads/frame | 0.1056 | 0.1124 | 0.0878 | 0.0878 |
| Texture upload bytes/frame | 4358.56 | 4422.90 | 3061.31 | 3061.31 |
| Pipeline creates, total window | 39 | 39 | 38 | 40 |
| Shader compiles, total window | 1 | 0 | 3 | 0 |
| SPIR-V cache hits, total window | 0 | 1 | 0 | 3 |
| Descriptor updates/frame | 182.27 | 183.30 | 202.28 | 204.71 |
| All ring upload bytes/frame | 6431086.92 | 6491443.38 | 7159021.13 | 7310565.84 |
| Buffer creates, total window | 1 | 1 | 1 | 1 |
| Ring overflow flushes | 0 | 0 | 0 | 0 |

Resident hit/miss dihitung sebelum content fingerprint; bukan janji bahwa hit tidak
pernah reupload. Upload counter terpisah adalah bukti upload sesungguhnya.
Perbedaan texture/draw counts tidak diklaim sebagai optimasi hash atau geometry cache.
Ring 32 MiB × 3, descriptor cache, dan cache SPIR-V/pipeline yang sudah ada dipertahankan.

### Cold/warm: seluruh frame yang tercatat, termasuk boot/loading

Tabel ini **bukan statistik window kota**; hanya memperlihatkan perilaku cache.

| Cache metric | Before cold | Before warm | After cold | After warm |
|---|---:|---:|---:|---:|
| Shader compiles | 36 | 0 | 38 | 0 |
| SPIR-V cache hits | 0 | 36 | 0 | 38 |
| Shader stage total, ms | 153.55 | 118.25 | 190.22 | 137.09 |
| Pipeline creates | 143 | 143 | 142 | 144 |
| Pipeline creation total, ms | 176.20 | 24.73 | 178.34 | 29.07 |

Pipeline objects tetap dibuat per proses; native pipeline cache mengurangi kerja
driver saat creation, bukan membuat counter creation menjadi nol.

## Regresi native dan ThreadSanitizer

Enam suite selesai dengan exit 0; log tersimpan di direktori bukti:

| Suite | Hasil | Log |
|---|---|---|
| Performance + save/render | PASS | `tests-perf.log` |
| Performance + save/render, clang TSan | PASS | `tests-perf-tsan.log` |
| Camera native + Java | PASS | `tests-camera.log` |
| Camera native clang TSan + Java biasa | PASS | `tests-camera-tsan.log` |
| Settings | PASS | `tests-settings.log` |
| Settings clang TSan | PASS | `tests-settings-tsan.log` |

Savegame mencakup enam mode: mapping, capacity, flush, signature, overlapped, cycle.
Rendering mencakup HUD projection, UI layering, skinning, render state, R45 shader.
Test baru mencakup sanitizer, command cache, named profiler scopes/Stop idempotent,
serta compile/runtime OFF tanpa evaluasi argumen dan tanpa simbol `perf::`.
TSan juga dijalankan pada save/render, bukan hanya profiler. `TSAN_OPTIONS=halt_on_error=1`;
tidak ada suppression race baru. Cakupan **unit/native input paths**, bukan seluruh
game Vulkan berjalan atau perangkat Android. Tidak mengklaim full-game TSan bersih.

## Identitas artefak dan reproduksi

Artefak final pengukuran ialah `before-cold`, `before-warm`,
`after-final-cold`, `after-final-warm`. `after-cold`/`after-warm` tanpa `final`
adalah iterasi command-cache konservatif sebelumnya, bukan hasil final.
`navigation-*` hanya diagnostik input; run awal 1×1 dan run dengan build bersamaan
tidak dipakai sebagai Before. `geometry-diagnostic`, `vertex-diagnostic`,
`opt1-warm` hanya bukti isolasi bottleneck/ablation.

`comparison.json` menyimpan angka lengkap dan hash binary; `save-before.json`,
`save-after.json`, `captures.json`, `scenario.json`, `binary.sha256`, `frames.jsonl`,
`runtime.log` tersedia per run. Binary Before, diagnostik, opt1, dan After diarsipkan
agar baseline dapat diputar ulang tanpa mengubah atau me-reset working tree.

```bash
ROOT=/home/alikmakanmie/Projects/uspm-port
cd "$ROOT"
E=build/perf-city-20261128
xvfb-run -a -s '-screen 0 1280x720x24 -nolisten tcp' \
  python3 tests/run_perf_city.py --output "$E/replay-before-cold" \
  --binary "$E/usm_linux.before"
xvfb-run -a -s '-screen 0 1280x720x24 -nolisten tcp' \
  python3 tests/run_perf_city.py --output "$E/replay-before-warm" \
  --binary "$E/usm_linux.before" --warm-from "$E/replay-before-cold"
xvfb-run -a -s '-screen 0 1280x720x24 -nolisten tcp' \
  python3 tests/run_perf_city.py --output "$E/replay-after-cold" \
  --binary "$E/usm_linux.after-final"
xvfb-run -a -s '-screen 0 1280x720x24 -nolisten tcp' \
  python3 tests/run_perf_city.py --output "$E/replay-after-warm" \
  --binary "$E/usm_linux.after-final" --warm-from "$E/replay-after-cold"
python3 tests/run_perf_tests.py
CXX=clang++ TSAN_OPTIONS=halt_on_error=1 python3 tests/run_perf_tests.py --tsan
python3 tests/run_camera_tests.py
CXX=clang++ TSAN_OPTIONS=halt_on_error=1 python3 tests/run_camera_tests.py --tsan
python3 tests/run_settings_tests.py
CXX=clang++ TSAN_OPTIONS=halt_on_error=1 python3 tests/run_settings_tests.py --tsan
```

Tidak ada perubahan pada kualitas grafis default, cap 30 FPS, kode skinning,
semantik save, camera/settings/menu milik pengguna. `preserved-before.sha256`
memverifikasi README, game_info, menu, options, dan `sdk/runtime/kernel/files.cpp`
tetap identik dengan awal ronde ini. Laporan 27 November adalah hasil historis
sebelum jalur kota berhasil, bukan status pengukuran terbaru ini.

## Smoke kota dengan profiler OFF dan Vulkan validation

- Linux final dikonfigurasi ulang `USM_ENABLE_PERF_PROFILE=OFF`, lalu dibangun sukses.
- `nm -C`: tidak ada simbol `perf::`; runner memakai `USM_PERF_PROFILE=0`,
  dan tidak menghasilkan `frames.jsonl`.
- Layer `VK_LAYER_KHRONOS_validation` terbukti dimuat menurut loader log.
- **Validation errors 0, validation warnings 0, `VK_ERROR` 0**, timeout 124,
  tidak ada scenario error, gamepad terpasang.
- Screenshot `validation-off-city/captures/frame-1357.png` pada permintaan 50 detik
  diperiksa manual: Spider-Man, kota, healthbar, dan minimap terlihat.
- Delapan file snapshot dan delapan file HDD aktif tetap identik, termasuk pada
  pemeriksaan akhir setelah semua pengujian/build (`save-final.json`). Tidak ada
  pengecualian `display.bin` pada runner kota ini.
- Bukti: `validation-off-city/result.json`, `runtime.log`,
  `profile-off-symbols.log`, `configure-off-final.log`, `build-off-final.log`.
- Tidak ada oracle runtime `draw_fail` tersendiri; tidak mengarang angka nol untuk
  counter yang tidak diemit. Smoke ini juga bukan full-game TSan.

## APK Android lokal terbaru

- Path: `/home/alikmakanmie/Projects/uspm-port/app/build/outputs/apk/release/app-release.apk`.
- Ukuran: **22831361 byte**.
- SHA-256: `7646b67da4149672e8e72ec98112da25e397de339fe97c8c879ef3349a8712f8`.
- `:app:assembleRelease` sukses, JDK **Temurin 21.0.13+9-LTS**.
- `com.racas.usm`, versionCode **48**, versionName **0.48-beta**,
  minSdk **29**, targetSdk **34**, diverifikasi dengan `aapt2 dump badging`.
- Hanya **arm64-v8a + x86_64**; ZIP berisi `libmain.so`, `libSDL3.so`,
  `libc++_shared.so` untuk keduanya. ELF machine juga diperiksa: AArch64=183,
  x86-64=62.
- Compile command `native/vulkan.cpp` kedua ABI memuat **`-O3 -DNDEBUG`**,
  **`USM_ENABLE_PERF_PROFILE=0`**; kedua CMake cache OFF. Generated guest tetap
  memakai kebijakan `-O2` terakhir yang sudah ada, bukan penurunan optimasi renderer.
- `apksigner verify --min-sdk-version 24 --verbose`: **v2=true, v3=true**.
  `apksigner verify --verbose` pada manifest minSdk 29 juga sukses, memilih cakupan
  v3 (`v2=false, v3=true` dalam laporannya). Keduanya disimpan; tidak melakukan
  re-sign hanya untuk mengubah pemilihan SDK verifikator.
- APK Release beta memakai **local debug signing key**, karena release keystore
  tidak dikonfigurasi; bukan klaim signing produksi/store.
- Percobaan awal verifier gagal karena `java` tidak ada pada PATH setelah perintah
  Gradle. Build sudah sukses; hanya verifikasi diulang dengan JDK 21 diekspor.
  Log awal dipertahankan sebagai `apk-signature-env-failure.txt`.
- Bukti: `build-apk-final.log`, `apk-badging.txt`, `apk-signature.txt`,
  `apk-signature-manifest.txt`, `apk-verification.json`, `apk.sha256`, `jdk-version.txt`.
- **Belum diinstal atau diuji gameplay pada perangkat Android.** Tidak mengklaim
  gain FPS, suhu, baterai, atau bebas race pada perangkat dari hasil desktop ini.

```bash
ROOT=/home/alikmakanmie/Projects/uspm-port
cd "$ROOT"
export JAVA_HOME="$ROOT/jdk-21"
export PATH="$JAVA_HOME/bin:$PATH"
./gradlew :app:assembleRelease --max-workers=4
android-sdk/build-tools/34.0.0/aapt2 dump badging \
  app/build/outputs/apk/release/app-release.apk
android-sdk/build-tools/34.0.0/apksigner verify --verbose \
  app/build/outputs/apk/release/app-release.apk
android-sdk/build-tools/34.0.0/apksigner verify --min-sdk-version 24 --verbose \
  app/build/outputs/apk/release/app-release.apk
sha256sum app/build/outputs/apk/release/app-release.apk
```

## Integritas dan batas akhir

`SHA256SUMS` di direktori bukti mencakup artefak non-HOME, screenshot, log,
binary yang diarsipkan, dan salinan APK final. HDD salinan dicatat oleh JSON hash
per run; symlink ISO dan isi HOME tidak disapu ke manifest. Hash sumber/laporan
disimpan di `source-files.sha256`. Pemeriksaan dapat diulang:

```bash
ROOT=/home/alikmakanmie/Projects/uspm-port
cd "$ROOT/build/perf-city-20261128"
sha256sum --check SHA256SUMS
cd "$ROOT"
sha256sum --check build/perf-city-20261128/source-files.sha256
sha256sum --check build/perf-city-20261128/preserved-before.sha256
```

Tidak ada commit, staging, push, GitHub Release, Waydroid, HTTP server, atau
injeksi keyboard. Berhenti pada perubahan dan artefak lokal; publikasi menunggu
persetujuan pengguna. Langkah berikutnya yang belum dikerjakan: gameplay dan
pengukuran langsung pada perangkat Android yang dituju.
