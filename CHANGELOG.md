## 0.1.10 (Beta, belum dirilis): log tambahan untuk adegan 3D
- `quad: pp` (present parameters) dan `quad: c58/c59`. Belum ada perbaikan tampilan.

## 0.1.9 (Beta, belum dirilis): skip movie lewat pemutar game
- `src/game/movie_skip.cpp`: movie `ovid` dihentikan dengan fungsi penghenti XMV game. Belum diuji di HP.

## 0.1.8 (Beta, belum dirilis): batalkan skip movie
- Cara 0.1.7 membuat game macet di LOADING; dihapus. SKIP MOVIES belum berfungsi.

## 0.1.7 (Beta, belum dirilis): skip movie
- SKIP MOVIES berfungsi dan aktif secara bawaan: `ovid\\*.xmv` dilaporkan tidak ada. Belum diuji di HP.

## 0.1.6 (Beta, belum dirilis): log diagnosis adegan 3D
- hud_diag.log mencatat baris `quad:` (pass layar penuh). Belum ada perbaikan tampilan.

## 0.1.5 (Beta, belum dirilis): uji perbaikan tampilan balapan
- Squeeze widescreen warisan FIFA dimatikan (`HudSqueezeFactor` = 1).

## 0.1.4 (Beta, belum dirilis): crash saat masuk game
- Rekursi tak berujung `Walk` -> `EndPrimitive` -> `DrawUp` -> `SyncDeferred` -> `Walk`: `g_walk` kini dimajukan sebelum perintah dibaca.

## 0.1.3 (Beta, belum dirilis): ikon baru, log crash lebih lengkap
- Ikon diganti gambar dari pengguna.
- Log crash menambah `lib+offset` dan nama fungsi per frame. Crash saat masuk game BELUM diperbaiki.

## 0.1.2 (Beta, belum dirilis): ikon, nama, dan crash SetTile kedua
- Crash `crash_2026-12-22_05-07-54_21548.log` (SIGSEGV, fault_addr 0x100003214 lagi, 6 detik): setelah `sub_003568C5` lolos, game memanggil implementasi SetTile sebenarnya `sub_003566DA`
  (eax = indeks, 7 argumen stack, ret 0x1c). `src/game/gpu_tile.cpp` menggantinya dengan fungsi host yang mengembalikan 1.
- Ikon aplikasi diganti logo neon Burnout 3 Takedown (adaptive icon: latar logo diburamkan, depan logo 70% tengah; ikon lama pra-API 26 bersudut membulat).
- Nama aplikasi "Burnout 3" menjadi "B3 Takedown" (`app_name`, judul layar `GameScreen`, `title` dan `short_title` di `game_info.cpp`). `applicationId`, folder `PrdnID/Burnout3`, nama log dan file pengaturan tidak berubah.

## 0.1.1 (Beta, belum dirilis): Tahap 2, crash SIGSEGV di SetTile

Perbaikan crash boot `crash_2026-12-22_02-18-46_32018.log` (SIGSEGV, fault_addr 0x100003214 = alamat guest 0x3214, thread guest 14, sekitar 4 detik setelah mulai).
- `src/game/gpu_tile.cpp` (baru): `sub_003568C5` (SetTile internal library D3D, stdcall(miniport, indeks), ret 8) diganti fungsi host yang mengembalikan 1.
  Fungsi asli menulis register tile NV2A lewat `[miniport]` (basis register GPU) yang di host selalu 0, sehingga `test [esi+0x3214],0x10` di 0x356985 jatuh ke halaman PROT_NONE.

## 0.1.0 (Beta, belum dirilis): Tahap 0, salinan project dari FIFA Street 2

Project baru untuk Burnout 3: Takedown (USA), title 0x4541005B, XDK 5849, SHA-1 `2b25b18c759f72386917b711291cf2fb79da5d5c`.
Dasar kode: project FIFA Street 2 0.2.10 (riwayat di `arsip/CHANGELOG_FIFA_STREET2.md`). Belum dibuild dan belum diuji.
- Identitas: package `Recomp.PrdnID.Burnout3` (kelas `Burnout3Activity`, `GameScreen`, `GameImport`, nama JNI), folder `PrdnID/Burnout3`,
  pengaturan `burnout3.toml`, log `burnout3`, zip hasil kerja `burnout3.zip`, APK `Burnout3.apk`, nama app "Burnout 3".
- Workflow: `XBE_SHA1` baru, `default.xbe.enc` dibuat ulang dengan kunci baru (secret `XBE_KEY` harus diisi ulang di repo baru).
- `src/game/*`: `camera_widen.cpp` (alamat kamera FIFA) dihapus; `match_state.cpp` (deteksi lewat nama file disc FIFA) jadi stub; `fifa_stub.cpp` jadi `game_stub.cpp`.
- `tools/ensure_symbols.py`: OVERRIDES (alamat FIFA yang ditulis ke `game.toml` oleh build.bat) dikosongkan. `check_symbols.py`: daftar absen dikosongkan. `game_hooks.toml` kosong.
- Importer: xbe lepas dianggap game bila ada folder apa pun di sebelahnya (sebelumnya harus folder `DATA`, milik disc FIFA).
- Ikon dan latar layar awal/dialog diganti gambar buatan sendiri (placeholder); gambar FIFA dibuang. `dlg_access_id.jpg` (gambar referensi bertulisan) dihapus.
- Versi diturunkan ke 0.1.0 untuk project baru. Pilihan overlay FPS "STREET2" diganti nama "PLATE" (nilai tersimpan sama).
