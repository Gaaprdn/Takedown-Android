# Catatan bug dan riwayat (FIFA Street 2)

## Status
Versi 0.2.10 Beta (kode saja, BELUM dibuild, BELUM diuji di HP). Riwayat port NBA: `arsip/CATATAN_BUG_NBA.md`.

## Riwayat
- 2026-12-18 (tahap 1 dan 2, 0.1.0):
  Terukur (default.xbe yang diunggah): FIFA STREET 2, EA-133, NA, title 0x45410085, SHA-1 9c59ced6a2e361ba7130bb0dbfdb9106026574d5,
  3.293.184 byte, base 0x10000, XDK 5849 untuk XAPILIB/XGRAPHC/DSOUND/XBOXKRNL/D3D8/LIBCMT, entry 0x24D8B8 (kunci retail).
  Seksi: .text 0x11000 (0x271AD8), XGRPH, DSOUND, D3D 0x28D6C0, XPP, .rdata 0x2A9020, .data 0x30B5E0, DOLBY, $$XTIMAGE, $$XSIMAGE, .XTLID.
  Perubahan: package Recomp.PrdnID.Street2 (Java dipindah ke Recomp/PrdnID/Street2, Street2Activity, nama JNI, manifest, gradle,
  string, folder PrdnID/Street2, street2.toml); ikon dari gambar pengguna (mipmap 48-192 dan ikon adaptif 432); SHA-1 di
  workflow dan game.toml; possession_log.cpp dan match_state.cpp jadi fungsi kosong; OVERRIDES kosong; game_hooks.toml kosong
  (hook 0x2239F0 = alamat NBA, dicabut); deteksi data game AUDIO/DATA.
  Dihapus (HAPUS.txt): app/src/main/java/Recomp/PrdnID/NbaStreetV3, default.xbe.enc dan ci/default.xbe.enc (milik NBA).
  Dipindah: CATATAN_BUG.md dan CHANGELOG.md lama ke arsip/.
  Dampak yang diketahui: InMatch() selalu false, jadi gamepad memakai pemetaan menu (input.cpp) dan sentuh memakai tampilan menu
  sampai tahap 9. Aset sentuh dan perilaku touch.cpp masih NBA (placeholder, tahap 10).
  Belum diverifikasi: seluruh build (tidak ada NDK/Vulkan/glslang di sandbox); nama folder data disc (AUDIO/DATA hanya dugaan dari
  string XBE); terjemahan "PHOTO SAVED TO PICTURES/FIFASTREET2" tidak cocok dengan nama folder baru (peninggalan lama, kosmetik).

- 2026-12-21 (0.2.10, overlay FPS dua versi dari gambar referensi pengguna; BELUM dibuild/diuji di HP): lihat CHANGELOG.md. TERUKUR: kode gambar
  (blok 0.2.10 di `src/common/menu.cpp`) dikompilasi `g++ -std=c++17 -Wall -Wextra` terhadap stub ImGui (tanpa peringatan) dan dirender ulang dengan font
  yang sama pada layar 2400x1080: letak dan ukuran cocok dengan kedua gambar referensi (selisih sekitar 1-2 px gambar referensi). Tidak terukur: build
  Android penuh (tidak ada NDK/SDL/Vulkan di sandbox), ketebalan cahaya angka di layar HP, dan apakah ImGui v1.91.0 memuat TTF hasil konversi
  (Inter diubah dari OTF ke TTF dengan fontTools; subset ASCII + derajat; bila font tidak tampil, `ui::PerfFont` null dan overlay tidak digambar sama sekali).
  DUGAAN: letak overlay (tengah atas, tinggi bar 9% tinggi layar, mulai 0,8% dari atas) menutupi sebagian HUD tengah (skor/"HIGH PASS 100", yang mulai
  sekitar baris 8,1% tinggi layar); ukuran dan posisi ada di `DrawSimpleOverlay`/`DrawStreetOverlay` (faktor `k` dan `screen.y * 0.008f`), perlu disesuaikan
  dari screenshot HP. Font gambar asli tidak tersedia (gambar dibuat AI): angka = Inter (cocok), judul nama HP SIMPLE = Poppins (mendekati, lebih lebar
  dari Google Sans, jadi dirapatkan -0,8 px), judul grafiti STREET2 untuk HP selain "Google Pixel 7" = tulisan buatan kode (Comic Relief Bold bertepi hitam di atas bercak abu-abu, garis/tetesan kuning), mirip tetapi bukan huruf grafiti asli gambar. Logo G dihapus.
  Cara cek: FPS OVERLAY = SIMPLE dan STREET2 di dalam pertandingan; bandingkan dengan `tools/ref/perf_simple.jpg` dan `perf_street.jpg`.

- 2026-12-21 (0.2.9, aspek kamera 3D; BELUM dibuild/diuji di HP): project.zip lama pengguna (devbug35) sudah memuat caranya; alamatnya DIPERIKSA ulang di
  default.xbe FIFA Street 2 (SHA-1 9c59ced6...). TERUKUR: float 1.33 di 0x2CC7B8 (pembaca hanya 0xF5BA1 dan 0xF5BAF), float 0.7519 di 0x2CC7B4 (pembaca 0xF5BD3),
  float 0.3183 (1/pi) di 0x2CC7B0 (0xF5C05) dan 180.0 di 0x2C07A4; pembuat kamera 0xF5B00 membaca display[+0x28B]/[+0x28C] (flag widescreen), mengalikan dua nilai
  bingkai dengan 1.33 (atau 0.7519 untuk 4:3 saja) lalu memanggil pembuat frustum 0x199D40 di 0xF5C0E. `camera_widen.cpp` kini menulis kedua float mengikuti
  `game::Aspect()` (1.33 di 16:9 = nilai game, sekitar 1.66 di 20:9), tanpa hook dan tanpa rekompilasi. Koreksi catatan sebelumnya hari ini: pasangan float
  4:3/16:9 "bentuk game pertama" memang tidak ada, tetapi pasangan 1.33/0.7519 ini adalah padanannya (pencarian saya tadi mencari 1.7778 dan 1.3333 persis,
  bukan 1.33). DUGAAN: nilai itu sudut yang diskalakan linear; di layar sangat lebar mungkin perlu faktor lebih kecil. Ukur di HP: pertandingan di 16:9 (harus
  sama seperti sebelumnya) dan FULL SCREEN 20:9 (lebar lapangan tidak gepeng). Catatan lama: fungsi 0x199D40 = pembuat frustum, bukan tempat aspek.

- 2026-12-21 (0.2.9, widescreen dan deteksi match dari repo Street-Android; BELUM dibuild/diuji): lihat CHANGELOG.md. TERUKUR (di repo game pertama,
  bukan di FIFA Street 2): InMatch dari ingame.big (hud_diag.log 0.1.38), 2D game pertama sudah dimampatkan sendiri untuk layar lebar (screenshot 0.1.50),
  menu masih melebar tanpa `ext.y = 2` (screenshot 0.1.47). DUGAAN di FIFA Street 2: (1) ingame.big di data/hud baru dibuka saat pertandingan dimuat, dan
  feman.big/preloadz.big dibuka saat kembali ke menu (nama dari isi_disc.txt, pola belum dilihat di log FIFA Street 2); (2) bentuk HUD 16:9 pas
  (disc punya data/hud/widescrn.big); (3) game FIFA Street 2 menggambar 2D dengan depth test menyala seperti game pertama. BELUM DIVERIFIKASI: seluruh
  build (tidak ada SDL/Vulkan di sandbox; hanya match_state.cpp dan camera_widen.cpp lolos `g++ -fsyntax-only`), tampilan menu/HUD di HP.
  Cara cek: gpu_diag.log kolom m= (0 di menu, 1 di pertandingan; hud_diag.log mati), screenshot menu dan HUD di layar lebar. Bila isi menu/HUD terlalu
  sempit/lebar, ubah `hud_aspect` di layout.toml. Bila m= tidak cocok, tahap 9 (status memori game) harus menggantikan deteksi nama file.
  Batasan: m=1 sejak LOADING pertandingan dan tetap 1 di menu jeda (jeda belum terdeteksi). Aspek kamera 3D (camera_widen.cpp) butuh default.xbe FIFA Street 2
  untuk mencari dua float aspek 4:3/16:9 dan alamat-nya; sampai itu terukur, adegan 3D di layar lebih lebar dari bingkai game tampak melebar.

- 2026-12-21 (0.2.8, tombol dan splash dari FIFA Street pertama; BELUM dibuild/diuji): lihat CHANGELOG.md. DUGAAN/BELUM DIVERIFIKASI:
  tata letak match dan menu (terukur dari screenshot game pertama), tulisan skin tombol (Passing/Shooting/Crossing/Show Off dst. milik game pertama),
  latar bg_start.jpg sementara, cek update/notifikasi mati karena defaultGithubRepo kosong. GamebreakerReady() = stub false (alamat belum terukur).
  Aset lama tidak terpakai (bisa dihapus): bg_street.jpg, bg_import.jpg, bg_message.jpg, dlg_access_id.jpg, import_fill.png; skrip tools/street_art.py,
  message_art.py, import_art.py. BugReport.java game pertama masih menulis "NBA Street V3": TIDAK dibawa.

## Perlu diingat untuk tahap berikutnya
- Tahap 0: butuh ISO atau daftar isi disc untuk menetapkan folder data.
- Tahap 3: `default.xbe.enc` baru dari XBE FIFA dan secret XBE_KEY harus dibuat pengguna.
- Tahap 4: semua simbol tangan harus dicari ulang (lihat ROADMAP.md).

- 2026-12-18 (tahap 4, 0.1.1): simbol dicari di default.xbe FIFA Street 2 (tools/xbe_tool.py, objdump). TERUKUR:
  D3D__pDevice = [0x29E968] (124 xref). BeginPush 0x2932F0 (mov ecx,[pDevice]; push 0; call 0x299BC0; Count+1; jmp 0x2937C0),
  EndPush 0x293310 (mov [pDevice],pEnd; ret 4), SetPalette 0x28FE20 ([esi+edi*4+0xF98]), IsBusy 0x28FF40, BeginVisibilityTest 0x28FF70
  (tulis 0x817C8; dipanggil game 0x192E59), EndVisibilityTest 0x290010 (0x817CC; game 0x192E7E), GetVisibilityTestResult 0x28F0A0
  (0x88760828; game 0x192EAE). DSOUND lewat tabel .XTLID (pasangan id, alamat): SetEG id 0xB0067 = 0x285D8F, Pause id 0xB0057 = 0x285E43
  (thunk this -= 0x1C, ret 8; Pause dipanggil di 0x23C90A, 0x23CD33, 0x23CD90). Id Lock 0xB0056, Unlock 0xB007F, Buffer.SetVolume 0xB007C,
  Stream.SetEG 0xB008C, 0xB0090/95/96 TIDAK ada di tabel (sama seperti NBA).
  DUGAAN kuat: D3D_FvfShader = 0x2A1000 (disimpan ke [CDevice+0x794] di 0x29558B dalam fungsi 0x295190; jarak dari BeginPush sama dengan NBA).
  Belum diverifikasi: semuanya belum diuji di HP; cocokkan D3D__pDevice dan simbol lain dengan game.toml hasil build (tahap 3); nama di balik
  CDirectSoundStream_SetVolume/_Pause di XBE ini belum diperiksa.

- 2026-12-18 (XBE terenkripsi dan signing): default.xbe.enc FIFA Street 2 dibuat (AES-256-CBC, pbkdf2 200000; dekripsi terverifikasi SHA-1 9c59ced6...)
  dan ikut dikirim di street2.zip (root; workflow menyalinnya ke ci/). Baris HAPUS untuk default.xbe.enc dibuang dari HAPUS.txt.
  Keystore rilis baru (street2-release.jks, alias street2) dan nilai secret GitHub dikirim terpisah, TIDAK masuk repo.

- 2026-12-18 (tahap 3, 0.1.2): build pertama di GitHub Actions (windows-2022) GAGAL di [3/5] Recompiler: `cmake -S tools` tidak menemukan
  tools/CMakeLists.txt. TERUKUR dari log: cek secret, dekripsi XBE, SHA-1, keystore, setup Java, SDK/NDK/CMake semuanya LOLOS.
  Penyebab: repo main hanya berisi 78 file (perubahan sesi 1-4); sdk/ (kecuali kernel/files.cpp), tools/CMakeLists.txt dan sumber recompiler,
  xbe_tool.py, xdvdfs.py, host_symbols.txt, gradlew, gradle/, app/src/main/assets tidak pernah masuk karena street2.zip hanya memuat file yang berubah.
  Perbaikan: street2.zip penuh = repo NBA 0.1.18 (tanpa .github, ci, default.xbe.enc NBA) ditimpa file Street2, folder Java NBA dihapus.
  Juga: ekstrak.yml gagal exit 11 karena street2.zip lama hanya berisi .github/* (dilewati unzip); build.yml dipasang manual.
  Belum diverifikasi: build penuh (belum dijalankan di mesin ini; tidak ada NDK/Vulkan).

- 2026-12-18 (tahap 3, build kedua, 0.1.2): BUILD BERHASIL (Gradle 7m28s, 51 task). TERUKUR dari log-dan-simbol: recomp.log: title 45410085, entry 0024D8BE
  (header 0x24D8B8 sebelum kunci retail; sama setelah dekode), 16425 fungsi, 930634 instruksi; tidak ada opcode tak terimplementasi yang berbahaya (aam/aas/bound/das/into/outsd
  dan beberapa MMX, tiap satu sampai tiga kali). check_symbols.py: 259 simbol, 116 bernilai 0.
  Cocok dengan pengukuran tahap 4: D3D_pDevice = 0x29E968 dari xbe_symbols SENDIRI (bukan override) sama dengan hasil disassembly tangan;
  DirectSoundCreate/Buffer/DoWork/Play/Stop/SetBufferData/SetFrequency/Release/GetStatus/SetCurrentPosition ditemukan otomatis dengan tanda tangan XDK 5849.
  Catatan: BeginPush, EndPush, SetPalette, visibility test, SetEG, Pause, D3D_FvfShader berasal dari OVERRIDES (ensure_symbols.py), bukan temuan xbe_symbols; D3D_FvfShader tetap DUGAAN kuat.
  MASALAH TERBUKA: WAJIB KOSONG = DirectSoundCreateStream, CDirectSoundStream_Process/_Release/_GetStatus/_Flush bernilai 0 (di NBA ditemukan otomatis).
  Sebab BELUM DIKETAHUI (DUGAAN: FIFA Street 2 tidak memakai DirectSoundStream, atau kodenya beda dari tanda tangan). Perlu default.xbe untuk memeriksa
  (cari pemanggil lewat tabel .XTLID dan string AST/BIG). Dampak jika dipakai game: suara streaming (musik/komentator) bisa diam; baru terlihat di tahap 5/6.
  Belum diverifikasi: APK belum dipasang di HP; tidak ada ISO.

- 2026-12-18 (tahap 0, 0.1.3): daftar isi disc FIFA Street 2 diterima (isi_disc.txt, dari dvdlist.py di Termux). TERUKUR: root disc hanya `default.xbe` (3.293.184 byte,
  sama dengan ukuran XBE yang diukur) dan folder `data/`; 130 entri, total sekitar 2,0 GB. Folder data/: aptanims, audio, database, hud, movies, stadium. Video di data/movies
  berformat .vp6 (11 file; DUGAAN: VP6 milik EA, perlu dekoder di tahap 6; format dalamnya BELUM DIPERIKSA). Audio: .ast (AMBSTRM 230 MB, GBREAK, HUD, MiniHud, REPLAY) dan .big
  (djdat/djhdr per bahasa bo/en/fr/ge/it/rr/sp, pcpadat/pcpahdr, loadloop, tuna); arti sebutan bahasa "bo" dan "rr" BELUM DIKETAHUI.
  Perubahan kode: native/game_files.cpp HasGameData() hanya menerima folder DATA (AUDIO dibuang, tidak ada di root); game_info.cpp dan CLAUDE.md disesuaikan.
  Belum diverifikasi: APK belum dipasang di HP, jadi deteksi folder di HP belum teruji; lima simbol DirectSoundStream bernilai 0 masih terbuka (lihat catatan tahap 3).
