# Ultimate Spider-Man for Android — skeleton (Linux, no Windows)

Status 26 Nov 2026: **APK beta `0.46-beta` dibangun untuk arm64-v8a + x86_64; belum diuji pada perangkat Android fisik dan belum terbukti playable.**
Ini BUKAN port jadi. Ini titik awal yang jujur setelah audit XBE + uji Linux.

## Yang sudah terbukti (dengan bukti, di VM Linux)

- XBE USM Eropa: title 0x41560035, XDK 5849, entry 0x342518, 128 partisi,
  SHA1 3095615560b3542baec55b226b497b4915ce8957, 5.115.904 byte.
- `xbe_symbols` Linux: 99/243 fungsi, 6/12 data, 1 ambigu, 7 ABI — ABI sudah
  diverifikasi by hand, lihat `ABI-VERIFIED.md`.
- `xbe_recomp` Linux: 29.981 fungsi, 1.276.627 instruksi, 90,7% code byte,
  135 file, 167 MB di `generated/game/` (hasil uji, bukan di repo ini — jalankan
  `./build.sh` untuk menghasilkannya lagi).
- REA mentah pada XBE: gagal `unsupported binary format` (terbukti). REA per fungsi
  baru bisa lewat PE hasil build, yang masih tertunda (lihat di bawah).

## Isi kerangka ini

- `config/game.toml` — game.toml USM (bukan Black), dengan ABI terverifikasi.
- `tools/xdvdfs.py`, `tools/CMakeLists.txt` — dari Black-Android (ekstrak XBE + build recompiler).
- `build.sh` — setara Linux dari `build.bat`: cek tools → ekstrak XBE dari ISO →
  build recompiler (g++) → `xbe_symbols` (bila belum ada) → `xbe_recomp` →
  Gradle APK. Langkah Gradle akan berhenti dengan pesan jelas bila Android SDK
  belum terpasang (exit 2), bukan gagal samar.
- `src/game/hooks.cpp` — sengaja kosong (template + peringatan). Hook Black
  DILARANG disalin: alamatnya alamat Black.
- `src/game/game_info-draft.cpp` — draf `app::kGame` USM (judul, log `usm`,
  settings `usm.toml`, pesan file hilang). Belum compilable: tipe Options/Menu
  Black harus dipangkas ke opsi USM dulu.
- Yang TIDAK ada di sini (sengaja, harus diambil dari Black-Android sebagai
  kerangka, lalu disesuaikan): `native/*` (Vulkan/touch/gyro/input/audio),
  `src/d3d/*`, `src/sound/*`, `src/common/*` (menu/options), `app/*` (Gradle +
  BlackActivity — ganti folder `Black` → `UltimateSpiderMan` dan package id).

## Yang belum (jangan diklaim sudah)

1. Host USM lengkap: `game_info.cpp` final, menu, opsi, hooks, dan layout touch.
   Kontrol: layout FPS Black BUKAN layout USM. Pemetaan tombol Xbox USM
   (gerak, kamera, lompat/ayun, serang, jaring, ganti karakter bila ada)
   harus diverifikasi dari game-nya sendiri sebelum layout touch digambar.
2. Build APK: butuh Android SDK Platform 34 + NDK 28.2.13676358 + CMake 3.31.6
   + Java 17–21 versi Linux. VM ini belum punya itu; laptop CachyOS belum dicek.
3. Uji boot / gameplay / performa: belum ada sama sekali. Fungsi hilang
   (144/243, termasuk sejumlah D3D dan semua jaringan) masih berisiko trap
   bila dipanggil — sebagian kemungkinan di-inline LTCG, harus dicek by hand
   per fungsi saat debug boot.
4. REA per fungsi: tertunda sampai ada PE hasil build (via `xbe2pe.py`).

## Cara pakai

```bash
mkdir -p assets
# taruh ISO copy-mu sendiri di assets/ (atau iso/), JANGAN commit game files
./build.sh
# langkah 1-4 harus lolos; langkah 5 berhenti di exit 2 bila SDK belum ada,
# dengan instruksi pemasangan yang jelas.
```

## Aset game

Repo `usm-xbox-recomp` tidak menyertakan `default.xbe` maupun aset game berhak cipta.
Pengguna wajib menyediakan `default.xbe` dan aset game miliknya sendiri secara legal.
`assets/`, `iso/`, `generated/` adalah file pengguna dan wajib di-gitignore.
