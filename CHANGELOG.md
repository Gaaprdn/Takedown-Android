## 0.2.10 (Beta, belum dirilis)

Permintaan pengguna: overlay FPS dua versi yang tampilannya 100% mirip dua gambar referensi (kolom FPS, RES, SUHU, GPU, CPU dan judul
"Google Pixel 7 | Prdn."), fontnya wajib mirip. Belum dibuild dan belum diuji di HP.
- Dua versi, dipilih di FPS OVERLAY (nilai tersimpan tidak berubah: STREET2 = 0, SIMPLE = 1, OFF = 2). `src/common/menu.cpp` (`DrawSimpleOverlay`,
  `DrawStreetOverlay`) menggantikan panel lama (`perf_panel`, `perf_glyphs`) dan dua pil SIMPLE lama.
  - SIMPLE: bar kaca gelap, label abu-abu di atas angka berwarna, sekat tipis, di atasnya logo G Google + nama HP + sekat + "Prdn.".
  - STREET2: pelat logam bergrafiti (label dan sekat adalah piksel gambar), angka bercahaya di atasnya, judul grafiti di atas.
- Font (dibangun ke library, `native/perf_fonts.h`, subset ASCII dan derajat): Inter Bold (angka SIMPLE), Inter ExtraBold (angka STREET2), Inter Medium
  (label SIMPLE), Poppins Medium (nama HP SIMPLE) dan Comic Relief Bold (tulisan grafiti STREET2). Padanan terdekat font gambar (angka gambar = keluarga Inter; judul "Google Pixel 7" gambar 1
  mirip Google Sans, padanan Poppins). Dimuat di `native/ui.cpp` (`ui::PerfFont`).
- Aset (`tools/perf_panel_art.py`, sumber `tools/ref/perf_simple.jpg` dan `perf_street.jpg`): `perf_st_plate`, `perf_st_name`, `perf_st_brand`,
  `perf_sm_g`, `perf_sm_brand`. Angka asli gambar dihapus dari pelat; angka digambar kode dengan warna kolom seperti gambar.
- Nama HP (`native/stats.cpp` `DeviceName`): kini memakai nama pembuat juga untuk Google ("Google Pixel 7"). Judul grafiti STREET2 memakai gambar asli
  bila namanya persis "Google Pixel 7"; HP/merek lain digambar sebagai tulisan grafiti (Comic Relief Bold, huruf sedikit naik-turun, tepi hitam, huruf
  putih, bercak abu-abu, garis dan tetesan kuning). Logo G Google di SIMPLE dihapus (permintaan pengguna); aset `perf_sm_g.png` dan font Poppins Bold dibuang.
- Resolusi ditulis sebagai nama (4K, QHD, FHD, HD) dengan "+" bila layar lebih lebar dari 16:9 (2400x1080 = "FHD+").
- Warna angka kini tetap per kolom (seperti gambar), tidak lagi berubah menurut ambang FPS/CPU/GPU/suhu seperti SIMPLE 0.2.0.devbug18-23.

## 0.2.9 (Beta, belum dirilis)

Permintaan pengguna: ambil dari repo Street-Android (FIFA Street pertama) cara widescreen (termasuk perbaikan widescreen di menu) dan cara membaca
status tombol match. Belum dibuild dan belum diuji di HP.
- Widescreen HUD dan menu (`native/vulkan.cpp`, `native/touch.cpp`, `native/host.h`): pemampatan lapisan 2D ke bentuk aslinya (`touch::HudSqueeze`) kini
  berlaku di MENU dan match, tidak lagi hanya saat `InMatch()` (sebelumnya InMatch selalu false, jadi menu dan HUD selalu melebar). Bentuk HUD bawaan
  16:9 (`hud_aspect`, faktor 0,8 di layar 20:9); layout.toml lama yang menyimpan 1.3333 dibaca 16:9 sekali (`hud_aspect_v`); 1.3333 = cara lama, 2.5 = mati.
- Perbaikan menu melebar: di luar pertandingan semua draw 2D di target 4:3 dimampatkan (`ext.y = 2`; teks dan ikon menu menulis depth sehingga dulu hanya
  sebagian yang lolos); di pertandingan syaratnya tanpa depth WRITE (FIFA menggambar 2D dengan depth test menyala). Titik di tepi tetap penuh, jadi latar
  tetap memenuhi layar. Sentuhan menu dikoreksi untuk pemampatan (`FePointer`). Salt cache shader dinaikkan (shader berubah).
- Deteksi match (`src/game/match_state.cpp`): `InMatch()` kini menyala saat game membuka `data\hud\ingame.big` dan mati saat membuka `preloadz.big` atau
  `data\hud\feman.big` (cara game pertama, nama folder disesuaikan dengan disc FIFA Street 2). Akibat: kontrol sentuh memakai tampilan match, gamepad
  memakai binding match, ikon match tampil. Trik render turunan NBA (potong target, refleksi, HudPhase) dipisah ke `game::MatchRenderTweaks()` (false)
  supaya menyalakan `InMatch()` tidak mengubah gambar 3D.
- Kamera 3D widescreen (`src/game/camera_widen.cpp`, dari project lama pengguna): dua float pelebaran kamera di .rdata (1.33 di 0x2CC7B8 dan 0.7519 di 0x2CC7B4, alamat DIPERIKSA di XBE FIFA Street 2) kini mengikuti bentuk bingkai (`game::Aspect()`): sama seperti game di 16:9, sekitar 1.66 di 20:9, jadi adegan 3D tidak melebar. Tanpa hook/rekompilasi. Belum diuji di HP.
- Tidak dibawa: VIDEO FILL (video/FMV memenuhi layar), VIBRATION, deteksi jeda.

## 0.2.8 (Beta, belum dirilis)

Permintaan pengguna: ambil tombol (termasuk skin dan pengaturannya) serta splash screen (termasuk update dan notifikasi) dari game FIFA Street pertama.
Belum dibuild dan belum diuji di HP.
- Splash: `StreetScreen.java` jadi satu-satunya skin layar/dialog (layar awal dengan LANJUT, GITHUB, DONASI; impor; semua pesan). `GlassDialog` dan
  `StreetDialog` dihapus. Game kini menunggu tombol LANJUT (`nativeStartGame`, `WaitForStartButton` di native/main.cpp); pesan native lewat
  `host::Message` (native/update.cpp, host.h). Banner update di layar awal (isi dari catatan rilis GitHub), banner notifikasi dari `notice.json` di
  root repo GitHub (`NoticeChecker.java`; `aktif: false` bawaan). Update menang atas notifikasi. Cek update/notifikasi mati selama `defaultGithubRepo`
  di app/build.gradle kosong. Latar `assets/street/bg_start.jpg` SEMENTARA (turunan ilustrasi lama), ganti dengan artwork final.
- Tombol: 16 gambar A B X Y (m_, d_, wl_, wld_) diganti skin sepak bola (Passing, Shooting, Crossing, Show Off; Switch, Intercept, Tackle);
  `tools/fifa_art.py`, `tools/ref/fifa_skin_*.jpg`; `tools/nba_art.py` kini hanya turbo dan cincin stik.
- touch.cpp: label L2/R2/L/R, tata letak match dan menu baru (terukur dari screenshot FIFA Street 1, perlu dicek di FIFA Street 2), Y punya tempat sendiri
  (aturan Y/B khusus NBA dibuang), tombol menu tambahan L R L2 R2 L3 R3 dan stik (Edit Layout halaman D-PAD), A B X Y menu lebih rapat,
  B = Gamebreaker dan B berapi (mati: `game::GamebreakerReady()` sementara false di possession_log.cpp).
- Tidak dibawa: bentuk HUD 16:9 / HudSqueeze, VIBRATION, VIDEO FILL, opsi grafis, deteksi jeda (semuanya milik game pertama atau alamatnya belum terukur).

## 0.2.7 (Beta, belum dirilis)

versionCode: baseline 1.000.000.000 dipertahankan (APK baru harus bisa menimpa yang lama); bawaan build lokal 207, CI memakai nomor run lewat -PversionCode.
Package name diganti dari Recomp.PrdnID.Street2 ke Recomp.PrdnID.FifaStreet2 (applicationId, namespace, folder dan package Java, nama fungsi JNI
native/input.cpp, dokumentasi). Versi dinaikkan ke 0.2.7. Folder data PrdnID/Street2 di penyimpanan tidak berubah. Catatan: karena package
berbeda, APK ini terpasang sebagai aplikasi baru dan tidak menimpa versi lama.

## 0.1.3 (Beta, belum dirilis)

Tahap 0 selesai: daftar isi disc FIFA Street 2 diterima dari pengguna. Root disc hanya default.xbe dan folder data/. Deteksi data game
(native/game_files.cpp) kini hanya menerima folder DATA (tebakan AUDIO dibuang, folder itu tidak ada di root); teks "missing" di src/common/game_info.cpp dan
CLAUDE.md disesuaikan. Tidak ada perubahan lain.

## 0.1.2 (Beta, belum dirilis)

Tahap 3 (persiapan build): repo Street2 di GitHub ternyata belum lengkap (hanya file yang diubah sesi 1-4), sehingga build pertama gagal di
langkah Recompiler ("tools does not appear to contain CMakeLists.txt"). street2.zip kali ini berisi SELURUH repo: basis port NBA Street V3 (0.1.18)
ditimpa perubahan Street2 (identitas, netralisasi NBA, simbol 0.1.1, default.xbe.enc FIFA). Tidak ada perubahan kode game.
Workflow build.yml dipasang manual di .github/workflows (ekstrak.yml tidak boleh mengubah .github).

## 0.1.1 (Beta, belum dirilis)

Tahap 4 (sebagian): alamat simbol FIFA Street 2 diukur di default.xbe dan dimasukkan ke OVERRIDES di tools/ensure_symbols.py:
BeginPush 0x2932F0, EndPush 0x293310, SetPalette 0x28FE20, IsBusy 0x28FF40, Begin/End/GetVisibilityTestResult 0x28FF70/0x290010/0x28F0A0,
D3D_FvfShader 0x2A1000 (dugaan kuat), IDirectSoundBuffer_SetEG 0x285D8F, _Pause 0x285E43. D3D__pDevice = 0x29E968 (pembanding untuk game.toml hasil build).

## 0.1.0 (Beta, belum dirilis)

Basis port FIFA Street 2 (tahap 1 dan 2 roadmap), dari kerangka port NBA Street V3 (0.1.18).
- Package `Recomp.PrdnID.Street2`, activity `Street2Activity`, folder `PrdnID/Street2`, pengaturan `street2.toml`, nama app "Street2".
- Ikon app dari gambar pengguna (PRDN Studios, "Next Strikers Charged"): ikon biasa dan ikon adaptif.
- Identitas XBE: FIFA Street 2 (EA-133, USA), title 0x45410085, SHA-1 9c59ced6a2e361ba7130bb0dbfdb9106026574d5 (workflow, game.toml).
- Kode khusus NBA dinetralkan: possession_log.cpp dan match_state.cpp jadi fungsi kosong (InMatch() selalu false sementara);
  `OVERRIDES` di tools/ensure_symbols.py dikosongkan; hook 0x2239F0 di tools/game_hooks.toml dicabut.
- Deteksi data game: folder AUDIO atau DATA (DUGAAN) menggantikan folder NFS milik NBA.
- Catatan dan changelog NBA dipindah ke arsip/.
- Nama zip hasil kerja diganti jadi street2.zip (ATURAN_AI.md, ekstrak.yml).
