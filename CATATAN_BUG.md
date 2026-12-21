# Catatan bug dan riwayat (Burnout 3: Takedown)

## Status
Versi 0.1.0 Beta, Tahap 0 selesai (konfigurasi/kode saja, BELUM dibuild, BELUM diuji di HP). Riwayat project dasar (FIFA Street 2) dan leluhurnya (NBA Street V3): `arsip/`.

## Riwayat
- 2026-12-21 (Tahap 0, 0.1.0):
  TERUKUR pada `default.xbe` yang diunggah: title 0x4541005B, nama sertifikat "Burnout 3", SHA-1 2b25b18c759f72386917b711291cf2fb79da5d5c,
  4.308.992 byte (SHA-1 sama dengan di ROADMAP). XDK 5849 mengikuti ROADMAP (tidak diperiksa ulang; parsing tabel library tidak dilanjutkan, Tahap 1 yang memakainya).
  Dikerjakan: lihat `CHANGELOG.md` 0.1.0. Diuji: `g++ -fsyntax-only` pada semua `src/game/*.cpp`; himpunan simbol `game::*` yang didefinisikan
  `src/game` sama dengan project FIFA (hanya `kernel::MatchFlag` dan `kernel::NoteFileOpen` hilang, tidak dipakai di tempat lain; SDK memakai NoteFileOpen sebagai weak);
  `default.xbe.enc` baru didekripsi balik dan SHA-1-nya cocok; XML manifest/strings valid; nama JNI di `native/*.cpp` cocok dengan paket `Recomp.PrdnID.Burnout3`.
  Belum diverifikasi: seluruh build (tidak ada NDK/Vulkan/Gradle/jaringan di sandbox), tampilan layar awal dengan latar baru.
  Dihapus: `app/src/main/assets/street/dlg_access_id.jpg` (gambar referensi bertulisan FIFA, tidak dipakai kode), `src/game/camera_widen.cpp`. Dipindah ke arsip: ROADMAP, CATATAN_BUG, CHANGELOG, HANDOFF lama FIFA.
  Ikon dan latar layar awal/dialog: gambar buatan sendiri (placeholder, bukan artwork game); `GameScreen` masih memakai kertas catatan dari dialog lama (netral).

  SISA dari project FIFA yang TIDAK dipakai sebagai alamat/identitas tetapi sengaja belum diubah (kerjakan di tahap yang tertulis):
  - Tahap 3 (widescreen): pemampatan 2D `touch::HudSqueeze` (`native/touch.cpp`, `native/vulkan.cpp`) menyala di menu dan HUD dengan bentuk bawaan 16:9
    (`hud_aspect`), disetel untuk FIFA Street 2. Bisa mengubah bentuk 2D Burnout 3; ukur ulang sebelum dipercaya.
  - Tahap 7 (kontrol): aset sentuh `assets/touch/m_*` (tombol skin FIFA) dan tata letak "match look"; `tools/fifa_art.py`, `tools/nba_art.py`, `tools/ref/fifa_skin_*`, `nba_skin_*`.
  - Tahap 8 (rilis): overlay FPS pelat "STREET 2" (`perf_st_*`, `tools/perf_panel_art.py`) bergambar judul grafiti Street 2; hanya tampil bila `InMatch()` true (sekarang selalu false, jadi tidak terlihat).
  - Komentar kode yang menyebut game lama (dokumentasi, tidak dipakai build).
  Butuh dari pengguna: lihat `HANDOFF_AI.md`.
