# Audit dan implementasi Cheats — 27 November 2026

**Status: parsial. Infrastruktur sesi dan tab aman tersedia; belum ada cheat gameplay
yang terverifikasi sehingga tidak ada toggle cheat yang dirilis.** Ini bukan klaim
bahwa God Mode, kostum, unlock kota, atau Game Speed sudah bekerja. Target hook aktif,
Venom, keselamatan boss/misi, dan save/reload saat cheat aktif belum terpenuhi.

## Hasil audit

XBE lokal: SHA-1 `3095615560b3542baec55b226b497b4915ce8957`.
Audit baca-saja dapat diulang dengan `python3 tools/audit_usm_cheats.py`.
Hasil tabel/nama adalah bukti statis, bukan bukti efek saat gameplay.

| Kandidat | Temuan | Keputusan UI |
|---|---|---|
| `god_mode` lama | Hanya field `Options`, registrasi TOML, dan row template. Tidak ada pembaca/hook cheat USM. | Dihapus dari kontrol/config terdaftar. |
| God Mode asli USM | Nama `GOD_MODE` ditemukan melalui tabel integer `0x004C134C`; detail di bawah. | Disembunyikan; belum ada bukti Spider-Man + Venom + misi aman. |
| Kostum | Tabel enam kostum dan pemanggilan script terkonfirmasi; bukan bukti hot-swap aman. | Disembunyikan. |
| `unlock_levels` lama | Tidak memiliki hook USM. Developer flag unlockables berbeda dari progres kota/misi. | Disembunyikan. |
| `USM_UNLOCK_CITY_TEST` | Tidak ditemukan pada `src/`, `native/`, `sdk/`, `generated/game/`. Tidak dipasang kembali. | Tidak tersedia. |
| `game_speed` lama | Hanya field/config/row; tidak tersambung ke timer/tick USM. | Disembunyikan; FPS aman tetap 30. |
| One-Hit KO / Super Damage | Mode developer God Mode mempunyai beberapa flag tambahan; cakupan pemain/NPC belum tervalidasi. | Disembunyikan. |
| Freeze Mission Timer | Belum ada jalur timer misi yang terverifikasi. | Tidak diimplementasikan. |
| Ammo, recoil, aimbot, ESP, Black Ops, Give Weapon | Template Black; fungsi weapons USM masih stub. | Semua kontrol tersebut dihapus. |

### God Mode dan damage

- `generated/game/x86_recomp.41.cpp`, `sub_0017D620`: konstruktor developer options
  menyalin integer default dari `0x004C1408` ke objek `+0x17C`. Indeks `GOD_MODE`
  adalah `(0x004C134C - 0x004C12D8) / 4 = 29`, sehingga field runtime-nya `+0x1F0`.
- Jalur init di file yang sama, instruksi `0x0017D184..0x0017D190`, membaca
  `[0x0051812C]`, lalu `[objek+0x1F0]`, memanggil `sub_000BD560`.
- `generated/game/x86_recomp.19.cpp`, `sub_000BD560`: nilai **0..5**, bukan sekadar
  boolean. Mengatur byte `0x005073B0`, `0x005073B1`, `0x005073B2` dalam kombinasi berbeda.
- `sub_000BDE00`: jalur damage memeriksa predikat virtual pemilik pada slot `+0x4C`;
  damage positif memeriksa byte `0x005073B0` pada `0x000BDE51`. Jalur berikutnya
  mengurangi dan membatasi pasangan nilai `+0x200` / `+0x210` terhadap batasnya.
  Ini kandidat jalur health generik, belum identifikasi HP live Spider-Man/Venom.
- `generated/game/x86_recomp.58.cpp`, `sub_0020D6C0`, instruksi `0x0020D719..`:
  menyimpan, **mengosongkan sementara**, lalu mengembalikan byte `0x005073B0`.
  Mengisi ulang flag/HP tiap frame dapat mengalahkan pengecualian skrip ini.
- Byte `0x005073B2` juga dibaca pada `x86_recomp.9.cpp:0x0006E297` dan jalur damage
  lain. Itu tidak membuktikan bio-energy drain Venom sudah terlindungi.

Tidak ada alamat tersebut ditulis oleh implementasi ini. Tidak ada wrapper damage,
refill HP, pengubahan mode developer, atau bypass kematian skrip yang dirilis.

### Kostum dan unlockables

`generated/game/x86_recomp.56.cpp`, `sub_001F7FC0`:

- `0x001F805E` membaca `[this+0x114]`.
- `0x001F8064` membaca pointer `0x004C1B5C + index*4`.
- Jalur sebelumnya membentuk script `set_hero_costume(str)`; jalur berikutnya
  memasukkan pointer string ke argumen script. Ini bukan pertukaran mesh sederhana.

Tabel dibaca langsung dari section XBE dan dicocokkan oleh tool audit:

| Indeks | Nama resource |
|---|---|
| 0 | `arachno_man_costume` |
| 1 | `peter_parker_costume` |
| 2 | `peter_hooded_costume` |
| 3 | `ultimate_spiderman` |
| 4 | `usm_blacksuit_costume` |
| 5 | `usm_wrestling_costume` |

`sub_001F7890` mengambil `gv_unlockable_costumes`, membaca elemen float sesuai indeks,
dan mengembalikan apakah nilainya 1. Panggilan pada `0x001F6E40` mengisi status row.
Ini kandidat override **hasil query**, lebih terlokalisasi daripada mengubah progres,
tetapi belum diuji buka/tutup menu, pilih enam resource, disable, save/reload, atau Venom.

Developer boolean `UNLOCK_ALL_UNLOCKABLES` ada pada tabel `0x004C100C`. Konstruktor
menyalin boolean ke objek `+4`; indeks flag ini 149, sehingga dibaca sebagai `+0x99`.
Contoh pembaca: `0x001F6E2F`, `0x001F8A97`, `0x001F98E7`, `0x001FAA57`. Ini bypass
unlockables UI yang belum dibuktikan aman, bukan bukti bahwa kota/misi telah terbuka.
Tidak ada patch file save, offset `0x160`, atau perubahan checksum/signature save.

## Implementasi yang tersedia

- `cheat_state.h`: default semua false, speed 100%, indeks 0; clamp speed 50..150,
  indeks 0..5; snapshot satu `std::atomic<uint32_t>` lock-free pada dua ABI.
  Load/store relaxed cukup karena seluruh snapshot berada dalam satu word;
  tidak dipakai memublikasikan pointer/memori lain.
- Daftar publikasi `kRuntimeVerified` kosong. `Request()` menolak seluruh kandidat
  yang belum tersedia. Range validator dan raw store adalah infrastruktur teruji,
  **bukan implementasi efek gameplay**.
- Cold launch mereset state sebelum settings dimuat. Cheat tidak diserialisasi.
  Key template lama diabaikan; write settings biasa berikutnya tidak menyertakannya.
  Reset cheat sendiri tidak menulis config maupun save.
- Tab native ImGui mempertahankan Graphics / Camera / Controls, banner yang diminta,
  `Disable All Cheats`, dan pesan jujur bahwa belum ada cheat terverifikasi.
  Tombol Reset to Defaults pada kategori Cheats memakai reset sesi yang sama.
- Row template dan panel Give Weapon/Fill Ammunition dihapus. Field lama pada
  `Options` dipertahankan inert untuk kompatibilitas sumber, semuanya default OFF,
  `rapid_fire=0`, `game_speed=100`; bukan sumber state cheat lintas thread.
- Tidak ada hook cheat yang membaca/menulis memori guest, termasuk saat semua OFF.
  Graphics/camera, Vulkan, proyeksi HUD R46, skinning, dan `files.cpp` tidak diubah.

## Pengujian

Log lokal: `.test-cache/cheats-verification/`.

| Pengujian | Hasil |
|---|---|
| `python3 tests/run_cheat_tests.py` | PASS: default, clamp, reset, coherent snapshots, gate publikasi, config produksi, filter input, reset menu produksi |
| `CXX=clang++ python3 tests/run_cheat_tests.py --tsan` | PASS, 0 laporan race |
| `python3 tests/run_settings_tests.py` | PASS |
| `CXX=clang++ python3 tests/run_settings_tests.py --tsan` | PASS, 0 laporan race |
| `python3 tests/run_camera_tests.py` | PASS, termasuk kode touch Android, XInput guest, Java gamepad axes |
| `savegame_test`: mapping, capacity, flush, signature, overlapped, cycle | PASS keenam mode, termasuk payload 64 sektor |
| `hud_projection_test`, `ui_layering_test`, `skinning_test`, `render_state_test`, `r45_shader_test` | PASS |
| `nv2a_methods_test`, `nv2a_program_test`, `vk_capture_test`, `hud_render_test` | PASS |
| Build Linux dan Gradle dual-ABI, JDK 21.0.13 | PASS |
| `git diff --check` dan Python compile | PASS |

Tes C++ baru memakai `-std=c++20 -Wall -Wextra -Werror`. TSan menginstrumentasi state,
reset menu produksi, serta jalur settings/input yang dites; **bukan seluruh aplikasi
guest/Vulkan**. Raw state aktif dalam unit test hanyalah fixture, bukan bukti cheat.

### Smoke test Vulkan yang diterima

Reproduksi:

```sh
python3 tests/run_cheat_smoke.py \
  --output .test-cache/cheats-verification/final-smoke \
  --save-source "$HOME/.local/share/usm/hdd"
```

Script menyalin HDD ke HOME baru, membatasi input ke window milik PID game,
menjalankan `timeout --signal=INT --kill-after=3s 55s build/usm_linux`, dan tidak
memulai server. Semua peluncuran investigasi juga memakai timeout dan HOME terisolasi.

- HOME diterima: `/tmp/usm-cheats-smoke-nf7idq41`.
- Cold launch dengan TOML uji berisi key cheat lama bernilai aktif tetap menghasilkan
  state host seluruhnya OFF, speed 100, indeks 0. Dibaca melalui simbol ELF host,
  bukan offset memori guest/save yang ditebak.
- Interaksi SDL nyata: buka Graphics, pindah Cheats, tekan Disable All Cheats,
  tekan Reset to Defaults. Kedua checkpoint tetap OFF; config tidak ditulis reset.
- Tujuh file save/metadata identik SHA-256 sebelum/sesudah; `display.bin` dikecualikan
  karena file handover kernel yang memang dikonsumsi saat boot, bukan slot game.
  Hash smoke binary awal sebelum perubahan juga identik dengan smoke binary hasil
  perubahan. Hash HDD sumber asli diperiksa kembali dan tetap sama.
- Khronos validation instance **dan** device layer aktif; validation errors **0**,
  `VK_ERROR` **0**. Timeout **124** sesuai batas; aplikasi mencatat `Exit (0)`.
- Bukti: `final-smoke/acceptance.json`, `runtime.log`, `save-before.json`,
  `save-after.json`, `graphics.png`, `cheats.png`, `disable-all.png`, `category-reset.png`.
- Batas bukti: intro/panel, bukan combat atau bos; tidak membuktikan kesamaan save
  untuk setiap skenario gameplay dibanding build tanpa fitur.

Percobaan Xvfb awal gagal present RADV tanpa DRI3 dan menghasilkan error device;
**bukan** run yang lulus. Input sintetis X11 perlu `SDL_VIDEO_X11_XINPUT2=0` pada
lingkungan uji ini; flag tersebut hanya di script, tidak mengubah build produk.
Waydroid/perangkat Android tidak dijalankan. Tidak ada klaim pengujian hardware Android.

Investigasi tambahan memakai HOME kosong dan input konfirmasi berhasil mencapai
tutorial 3D, tetapi tidak memverifikasi efek cheat. Log `vanilla-empty-gameplay-runtime.log`
memakai ISO asli, mencatat draw 3D dan keluar pada timeout tanpa validation/VK error.
HOME kosong membuat metadata/progres baru melalui game secara normal; run ini **tidak**
dipakai sebagai bukti hash save tetap sama. Salinan HDD lama masih menampilkan loading
progres dalam batas 55 detik pada percobaan konfirmasi.

Satu fixture investigasi juga memakai clone ISO di `/tmp/usm-cheats-nomovies-test.iso`
dengan tambahan `NO_MOVIES=1` di `data/game.ini` untuk memperpendek startup. Lokasi file
dan panjangnya dibaca dari tabel XDVDFS; hanya clone sementara yang ditulis. Fixture ini
bukan APK, bukan patch save, bukan bukti cheat aktif, dan bukan run penerimaan di atas.
ISO asli tidak ditulis.

## APK lokal

```sh
JAVA_HOME="$PWD/jdk-21" ANDROID_HOME="$PWD/android-sdk" \
CMAKE_BUILD_PARALLEL_LEVEL=2 ./gradlew :app:assembleRelease \
  --max-workers=2 -Dorg.gradle.jvmargs=-Xmx2g
```

- `app/build/outputs/apk/release/app-release.apk` — **22,520,481 bytes**.
- Package `com.racas.usm`; versionCode **48**, versionName **0.48-beta** (tidak dinaikkan).
- ABI **arm64-v8a + x86_64**, masing-masing memuat `libmain.so`, SDL3, libc++.
- `apksigner verify --verbose --min-sdk-version 24`: **v2=true, v3=true**.
  Default verifier pada minSdk manifest 29 melaporkan v3 saja; blok v2 juga diperiksa
  eksplisit. Manifest tetap minSdk 29. Penanda tangan adalah key debug Android lokal,
  bukan key produksi.
- SHA-256: `98fe3e85293dead4c2eafb336279b8190dab927581f850e1df09fbad8b80fbd8`.
- Log build, AAPT2, signature, ABI, dan checksum ada di direktori verifikasi lokal.

## File task

Diubah: `native/main.cpp`, `src/common/game_info.cpp`, `src/common/menu.cpp`,
`src/common/options.h`, `README.md`.

Ditambahkan: `src/common/cheat_state.h`, `tests/cheat_state_test.cpp`,
`tests/cheat_config_test.cpp`, `tests/cheat_menu_test.cpp`, `tests/run_cheat_tests.py`,
`tests/run_cheat_smoke.py`, `tools/audit_usm_cheats.py`, dokumen ini.

Tidak ada commit, push, GitHub Release, server HTTP, Waydroid, atau modifikasi
`backup-*` / `city-save-snapshot/`. Aktifnya efek cheat masih memerlukan reverse
engineering dan bukti runtime; daftar UI tidak boleh dibuka hanya berdasarkan tabel ini.
