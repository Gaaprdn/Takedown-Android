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
