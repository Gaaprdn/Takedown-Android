# Roadmap port FIFA Street 2 (Xbox, USA) ke Android

Basis kerja: repo `StreetV3-Android` (port NBA Street V3). Repo itu sendiri dulunya turunan port FIFA Street 2,
jadi kerangka (runtime D3D8 ke Vulkan, DirectSound, sentuh, panel pengaturan) sudah teruji dan dipakai ulang.
Yang TIDAK dipakai ulang: semua alamat dan heuristik khusus NBA.

Satu tahap per sesi. Tiap tahap punya "Selesai" (syarat) dan "Kirim" (yang dilampirkan).
Tanda: [ ] belum, [~] selesai di kode tapi belum dibuild/dikonfirmasi, [x] selesai (dikonfirmasi pengguna). Bedakan: TERUKUR, DUGAAN, BELUM DIVERIFIKASI.

## Fakta XBE (TERUKUR dari `default.xbe` yang diunggah)
- Judul "FIFA STREET 2", EA-133, region NA, title ID 0x45410085 (NBA: 0x45410058), bertanda tangan.
- SHA-1: `9c59ced6a2e361ba7130bb0dbfdb9106026574d5` (NBA: d7676ac8...). Ukuran 3.293.184 byte, base 0x10000.
- XDK 5849 untuk semua library (XAPILIB, XGRAPHC, DSOUND, XBOXKRNL, D3D8, LIBCMT), sama dengan NBA,
  jadi tanda tangan SDK dan HLE D3D/DSound yang ada berlaku. ALAMAT-nya berbeda.
- Entry point 0x24D8B8 (dari header, kunci retail). Seksi: .text 0x11000 (0x271AD8), XGRPH, DSOUND, D3D 0x28D6C0,
  XPP, .rdata 0x2A9020, .data 0x30B5E0, DOLBY, $$XTIMAGE, $$XSIMAGE, .XTLID.
- String data di XBE: `AUDIO/*.BIG`, `*.AST`, `FE*.loc`, `D:\data\*tunables.txt`. Struktur folder disc BELUM DIKETAHUI
  (butuh ISO atau daftar isi disc).

## Pelajaran dari port NBA (jangan diulang)
- Jangan percaya alamat dari hasil xbe_symbols untuk fungsi tanpa tanda tangan: cocokkan dengan xref pemanggil di game
  (BeginPush NBA sempat salah 0x357380, yang benar 0x356EB0).
- `sdk/kernel/objects.cpp` harus membangunkan SEMUA waiter di tiap signal (kalau tidak, loading macet).
- `kPhysicalSize` 128 MB; Lock2DSurface NOOVERWRITE harus MarkDirty (teks/font P8 tidak tampil).
- InMatch() lewat nama file (Enviro.ast, ldscreen.viv) tidak andal; pakai status di memori game.
- Build native pertama 30-90 menit (128 partisi). Jangan rekompilasi tanpa perlu.
- Satu sesi satu tahap; catat di CATATAN_BUG.md; naikkan versi tiap update.

## Tahap

- [x] **0. Data disc dan keputusan awal** (selesai 2026-12-18, 0.1.3)
      - [x] 0a. Daftar isi disc diterima dari pengguna (isi_disc.txt, dari dvdlist.py): root = default.xbe + folder data/, 130 entri, total sekitar 2,0 GB.
            data/: anims.big, datafile.big, initprgz.big, initstaz.big, loadart.big, locale.big, models.big, preloadz.big; aptanims/ (aptfnts.big, fe.viv, feart.big, ig.viv, splines.big);
            audio/ (AMBSTRM.ast, djdat_*.big dan djhdr_*.big untuk bo/en/fr/ge/it/rr/sp, GBREAK.ast, GBREAKLC.ast, HUD.ast, MiniHud.ast, REPLAY.ast, loadloop.big, pcpadat.big 601 MB, pcpahdr.big, tuna.big);
            database/db.big; hud/ (feman.big, fonts.big, ingame.big, widescrn.big); movies/ (11 file .vp6); stadium/ (11 file .big).
      - [x] 0b. Nama ditetapkan pengguna 2026-12-18: package `Recomp.PrdnID.FifaStreet2`, folder `PrdnID/Street2`, zip diganti jadi `street2.zip` (pengguna 2026-12-18).
      Selesai: daftar folder data disc tercatat (pengganti folder `NFS` NBA). Kirim: ISO/daftar isi.

- [~] **1. Fork basis dan ganti identitas** (selesai di kode 2026-12-18, 0.1.0; belum dibuild)
      - [x] 1a. Package, nama app, ikon, `app/build.gradle`, `NbaStreetV3Activity.java` ke nama baru, JNI cocok.
      - [x] 1b. `config/game.toml` header (title 0x45410085, SHA-1 baru); `XBE_SHA1` di `.github/workflows/build.yml`;
            `default.xbe.enc` NBA dibuang (HAPUS.txt); `ci/default.xbe.enc` BARU dari XBE FIFA (kunci XBE_KEY, jangan masuk repo) masih harus dibuat pengguna.
      - [x] 1c. Versi dimulai lagi 0.1.0 Beta (`src/common/version.h`, `CHANGELOG.md`).
      - [x] 1d. `ATURAN_AI.md` aturan 4 dibalik: "Alamat NBA Street V3 tidak berlaku; verifikasi di XBE FIFA Street 2".
            Perbarui `CLAUDE.md`, `HANDOFF_AI.md`, `README.md`, `CATATAN_BUG.md` (mulai bersih, arsipkan catatan NBA).
      - [x] 1e. Ikon app dari gambar pengguna (PRDN Studios). Aset skin sentuh NBA SENGAJA dipertahankan sebagai placeholder sampai tahap 10
            (touch.cpp memuatnya; menghapus sekarang berisiko crash).
      Selesai: tidak ada string "NBA" yang berjalan; repo bersih. Kirim: street2.zip.

- [~] **2. Netralkan kode khusus NBA** (selesai di kode 2026-12-18, 0.1.0; belum dibuild)
      - [x] 2a. `src/game/possession_log.cpp`: kosongkan (alamat NBA 0x46701C, 0x44CE50, 0x45DC20, 0x17BF10, dst).
      - [x] 2b. `src/game/match_state.cpp`: InMatch() sementara false (nama file Enviro.ast/ldscreen.viv milik NBA).
      - [x] 2c. `tools/ensure_symbols.py` OVERRIDES dikosongkan (semua alamat di dalamnya milik NBA);
            `tools/check_symbols.py` daftar WAJIB/DIKETAHUI_ABSEN diperiksa ulang.
      - [x] 2d. `native/game_files.cpp` dan `src/common/game_info.cpp`: deteksi folder `NFS` diganti folder data FIFA (tahap 0).
      - [x] 2e. Periksa `sdk/runtime/cpu/dispatch.cpp` dan `src/d3d/d3d8.cpp` dari alamat tetap NBA (hanya komentar yang tersisa).
      - [x] 2f. Hook 0x2239F0 (NbaProjAspect) di `tools/game_hooks.toml` dicabut: alamat NBA.
      Selesai: tidak ada akses alamat NBA yang berjalan; `g++ -fsyntax-only` lolos. Kirim: street2.zip.

- [~] **3. Build pertama (tanpa override)** (0.1.2: BUILD BERHASIL di GitHub Actions 2026-12-18, 7m28s untuk Gradle; APK belum dipasang/diuji di HP)
      - [x] 3a. (selesai 2026-12-18, recomp.log: 16425 fungsi) Jalankan workflow / `build.bat`; `xbe_symbols` menulis `[symbols]` ke game.toml.
      - [x] 3b. `tools/check_symbols.py` pada game.toml hasil build; catat semua yang 0. HASIL: 259 simbol, 116 bernilai 0; WAJIB KOSONG = DirectSoundCreateStream,
            CDirectSoundStream_Process/_Release/_GetStatus/_Flush (xbe_symbols tidak menemukannya di XBE FIFA; sebab BELUM DIKETAHUI, lihat tahap 4).
      - [~] 3c. APK jadi (artifact Street2-apk), belum dipasang di HP.
      Selesai: APK terpasang, log awal ada (baris pertama memuat versi). Kirim: game.toml hasil build, log build.

- [~] **4. Simbol (cari ulang di XBE FIFA)** (alamat terukur 2026-12-18, 0.1.1; belum dibuild/diuji. Daftar: ensure_symbols.py, CATATAN_BUG.md) (disassembly dengan `tools/xbe_tool.py`, cocokkan lewat xref pemanggil)
      Yang harus ditemukan (di NBA butuh override tangan):
      `D3D__pDevice`, `D3DDevice_SetPalette`, `D3DDevice_BeginPush`, `D3DDevice_EndPush`,
      `D3DDevice_BeginVisibilityTest`, `EndVisibilityTest`, `GetVisibilityTestResult`, `IsBusy`, `D3D_FvfShader`,
      `IDirectSoundBuffer_SetEG`, `IDirectSoundBuffer_Pause`.
      Catatan: cek apakah D3D8 FIFA bukan LTCG (NBA bukan); cek fungsi DSOUND yang tidak di-link (Lock, Unlock, dst).
      Selesai: `check_symbols.py` WAJIB KOSONG tidak ada; tiap alamat TERUKUR dengan xref, bukan dugaan.
      Kirim: game.toml hasil build, default.xbe (hanya untuk sesi, bukan masuk zip).

- [ ] **5. Boot**: lewat logo EA, memuat data dan save, sampai menu depan tanpa crash.
      Selesai: 60 detik tanpa crash (hud_diag.log, crash log). Bila crash: catat alamat guest, perbaiki satu per satu.

- [ ] **6. Video dan audio**: intro/video, musik menu, efek, komentator (`DJDAT_*.BIG`, `*.AST`), ADPCM.
      Selesai: konfirmasi pengguna suara dan video aman.

- [ ] **7. Menu dan kontrol gamepad**: pemetaan pad Xbox ke tombol FIFA Street 2 (pemetaan resmi DUGAAN sampai diuji;
      pengguna menyebut tombol aslinya). Menu depan dan Quick Match terbaca.
      Selesai: bisa memilih tim, mulai pertandingan, keluar ke menu lewat gamepad.

- [ ] **8. Render pertandingan**: lapangan, pemain, teks/font P8, HUD (skor, waktu, Gamebreaker), efek.
      - [ ] 8a. Teks dan HUD tampil benar (alpha/blend, palet P8, MarkDirty).
      - [~] 8b. Rasio 4:3 vs layar lebar: (0.2.9) HUD dan menu dimampatkan ke bentuk aslinya (`touch::HudSqueeze`, dari game pertama; belum diuji); kamera 3D: `camera_widen.cpp` menulis float 0x2CC7B8/0x2CC7B4 (alamat terukur di XBE, dari project lama; belum diuji di HP).
      Selesai: satu pertandingan penuh terlihat benar. Kirim: screenshot, hud_diag.log.

- [ ] **9. Status pertandingan dan jeda**: (0.2.9: `InMatch()` sementara dari nama file `data\hud\ingame.big`, permintaan pengguna, DUGAAN belum dicek di log FIFA Street 2) `InMatch()` dari status di memori game (BUKAN nama file), `MatchPaused()` benar.
      Cari alamat objek game/match FIFA Street 2 lewat disassembly (string "pause", tabel kontroler).
      Selesai: log `match:` cocok dengan layar (menu=0, main=1, jeda=0). Kirim: hud_diag.log.

- [~] **10. Kontrol sentuh FIFA Street 2** (0.2.8: skin, tata letak, tombol menu tambahan dari game pertama di kode; belum dibuild/diuji; Gamebreaker menunggu tahap 9): skin baru dari pengguna (jangan buat desain sendiri), tombol serang/bertahan,
      Gamebreaker, trik, pass/shoot. Tombol hanya saat pertandingan (setelah tahap 9). Tata letak bisa diedit.
      Selesai: tata letak disetujui pengguna di HP.

- [ ] **11. Save/load**: profil, Quick Match, mode Street Challenge; `PrdnID/FifaStreet2/hdd`.
      Selesai: simpan, tutup app, buka lagi, data ada.

- [ ] **12. Performa dan rilis**: fps stabil (PERFORMANCE LOG), cache shader, ikon/nama app, workflow rilis, README.
      Selesai: rilis 0.2.0.

## Risiko
- Tanpa ISO, game tidak bisa boot (XBE saja tidak cukup): tahap 0 wajib.
- Alamat lama dari port FIFA Street 2 sebelumnya (kalau pengguna masih punya) = DUGAAN sampai diverifikasi di XBE ini.
- Pemetaan kontrol dan fitur game (Gamebreaker, trik) belum diverifikasi; jangan dianggap sama dengan NBA.
