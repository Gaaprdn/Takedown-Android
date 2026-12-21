# Serah-terima (2026-12-21, 0.2.9)

Baca urut: `ATURAN_AI.md`, `ROADMAP.md`, `CATATAN_BUG.md`, lalu file ini. Balas pengguna dalam bahasa Indonesia.

## Keadaan sekarang
- 0.2.9 (kode saja, BELUM dibuild/diuji): widescreen HUD/menu dan `InMatch()` dari nama file `data\hud\ingame.big`, diambil dari repo FIFA Street pertama (CHANGELOG.md). Aspek kamera 3D: camera_widen.cpp menulis float 0x2CC7B8/0x2CC7B4 (dari project lama, alamat terukur di XBE; belum diuji di HP).
- 0.2.8 (kode saja, BELUM dibuild/diuji): tombol dan splash diambil dari game FIFA Street pertama (rincian di CHANGELOG.md).
- Layar awal: `StreetScreen` (satu-satunya skin dialog; jangan buat dialog dengan tampilan lain). LANJUT memulai game. Update/notifikasi tampil sebagai banner.
- Butuh dari pengguna: nama repo GitHub untuk `defaultGithubRepo` (app/build.gradle) agar update/notifikasi aktif; artwork final `assets/street/bg_start.jpg` (1493x672);
  konfirmasi fungsi tombol A/B/X/Y FIFA Street 2 (tulisan skin milik game pertama).
- `GamebreakerReady()` stub false; `InMatch()` masih false (tahap 9), jadi tampilan match belum dipakai.
- `default.xbe` tidak ada di repo; minta ke pengguna bila perlu disassembly (`tools/xbe_tool.py`).
