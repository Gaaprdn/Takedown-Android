# Catatan bug dan riwayat

## Status
Versi 0.1.18 Beta. Tahap 1 selesai. APK jadi dan berjalan di HP (lihat riwayat). Scoreboard 4:3 (0.1.4) belum diuji di HP.

## Riwayat
- 2026-12-17 (tahap 0): basis dari FIFA Street 2; ganti nama ke NbaStreetV3; kosongkan hook dan override;
  repo cek pembaruan dikosongkan; XBE terenkripsi FIFA dan dokumen lama dibuang.

- 2026-12-17 (tahap 1): 12 file src/game diganti fungsi kosong; tambalan 0x000AB3B4 di dispatch.cpp dibuang;
  DumpGuest (touch.cpp, F9) tidak lagi membaca rentang image FIFA. d3d8.cpp: tidak ditemukan alamat FIFA literal.
  Terukur: src/game dan dispatch.cpp terkompilasi (g++ x86-64, image_symbols.h kosong); 106 simbol sama dengan
  sebelumnya. Belum: touch.cpp tidak dikompilasi (butuh SDL3), APK belum dibuat.

- 2026-12-17 (tahap 2a): workflow baru (hanya manual, tanpa rilis); build.bat tidak lagi menyembunyikan error,
  output rekompilasi ke recomp.log. Terukur: YAML terbaca; nama JNI cocok dengan package. Belum: workflow dan
  build.bat belum pernah dijalankan.

- 2026-12-17 (tahap 2b): ci/default.xbe.enc dibuat. Terukur: hasil dekripsi SHA-1 d7676ac8... (cocok). Kunci hanya
  diberikan ke pengguna (secret XBE_KEY), tidak disimpan di repo.

- 2026-12-17: zip diganti nama jadi StreetV3.zip; default.xbe.enc dan keystore di luar zip. Workflow mengekstrak zip\n  dan jalan otomatis saat zip diunggah. Belum pernah dijalankan.

- 2026-12-18 (0.1.1 Beta): panel TOUCH CONTROLS tanpa CONTROL TYPE, baris pertama diturunkan, tema LIQUID ORANGE dihapus; menu depan
  memakai D-pad + ABXY skin white line; START selalu di samping gerigi (ikon Xbox di luar match), SELECT lingkaran baru.
  Aturan 8-10 ditambah di ATURAN_AI.md.

- 2026-12-18 (0.1.2 Beta): hud_diag.log (0.1.1) terukur: pemegang bola terbaca (0-5, tim 0/1) tetapi pemainku=-1 dan manusia=0/0
  (daftar kontroler di list+0xDA0 tidak terbaca), jadi pegang=-1 terus dan tombol menyerang/bertahan tidak pernah berganti.
  Perbaikan: tim pengguna cadangan = my_team (layout.toml, bawaan 0). DUGAAN: pengguna ada di tim 0; kalau terbalik set my_team = 1.
  Belum diuji di HP. Langkah berikutnya: cari alamat daftar kontroler (offset 0x21C / 0x290) di XBE NBA agar tim pengguna terbaca.

- 2026-12-18 (0.1.3 Beta): tim pengguna dipelajari otomatis (possession_log.cpp: LearnTick, NotePadA): A ditekan lalu pemegang bola berganti
  ke rekan satu tim dalam 0,8 dtk = satu suara; >= 3 suara dan unggul 2 = tim pengguna. Log baris bola: kolom suara=t0/t1 dan timku_dipakai.
  DUGAAN, belum diuji di HP. Sebelum cukup suara dipakai my_team (bawaan 0).

- 2026-12-18 (0.1.4 Beta, scoreboard masih lebar, permintaan pengguna): pengguna melapor scoreboard belum berubah. Semua perubahan 0.1.1-0.1.3
  (StreetV3.zip) digabung dengan repo yang memuat HUD squeeze; native/vulkan.cpp diubah di atas repo itu.
  Terukur (default.xbe SHA-1 d7676ac8...): game mengisi struktur mode layarnya 640x480 (0x21B158: [+0x40]=0x280, [+0x44]=0x1E0), jadi
  uji target 4:3 di HudSqueeze benar. Terukur: 0x212183 dipanggil di 0xDC2FA, 0x12EF06, 0x13B524, 0x1DDC2F, 0x21A6A3 dan hasilnya dites bit 0;
  string "widescreen" 0x3CC4B4 dipakai 0x12EF1F. DUGAAN (belum dibuktikan): 0x212183 = pembaca bendera video (bit 0 = widescreen);
  0x122320 memanggil virtual [+0x40] tiap objek di daftar dengan argumen (3, bendera, 0), mungkin mengabari tiap paket FNG;
  isi skrip FNG tidak bisa dibaca dari XBE. Game memakai FVF XYZRHW di beberapa tempat
  (0x211028 FVF 0x144, 0x4E55A, 0x15EC3F, ...), jalur mana yang menggambar scoreboard BELUM terukur.
  Terukur dari kode: HudSqueeze hanya menyentuh program vertex (w == 0, atau w == 1 tanpa depth) dan XYZRHW; HUD fixed-function ortografis
  (tanpa XYZRHW) tidak pernah dipampatkan. Perubahan: HudSqueezeClip (native/vulkan.cpp) memampatkan x klip untuk jalur itu
  (tanpa depth, w = 1, target 4:3, bukan di tepi); kHudSqueezeSalt dinaikkan agar cache shader lama dibuang. Baru: `hud_aspect` di
  layout.toml (native/touch.cpp, touch::HudAspect; bawaan 1.3333, batas 1.0-2.5): faktor = hud_aspect / aspek bingkai. Baris `hudk:` memuat hud=.
  DUGAAN, belum dikompilasi (tanpa NDK/Vulkan/glslang) dan belum diuji di HP: apakah scoreboard NBA memakai salah satu jalur itu.
  Bila masih lebar: kirim hud_diag.log (baris `hudk:` saat bertanding: k harus < 1, tanpa_depth > 0; k = 1.000 berarti InMatch() atau aspek
  yang salah). Bila HUD justru terlalu sempit (game sudah menyesuaikan HUD untuk widescreen 16:9 lewat skrip FNG), naikkan hud_aspect
  di layout.toml (coba 1.7778).

- 2026-12-18 (0.1.4, build GitHub gagal, dari log pengguna): `possession_log.cpp:240: use of undeclared identifier 'InMatch'`. Penyebab terukur:
  NotePadA (0.1.3, belum pernah dikompilasi) memanggil InMatch() di namespace game, tetapi file itu tidak meng-include common/options.h.
  Perbaikan: deklarasi `bool InMatch();` di namespace game dalam possession_log.cpp. Terukur: g++ -std=c++20 -fsyntax-only src/game/possession_log.cpp
  lolos. Log hanya memuat error itu; build berhenti di sana, jadi file yang dikompilasi sesudahnya belum tentu bersih. Nomor versi tetap 0.1.4
  (build 0.1.4 pertama tidak menghasilkan APK).

## Perlu diingat untuk tahap berikutnya
- Tahap 4: native/game_files.cpp mencari folder `NFS` di samping default.xbe (warisan basis). Ganti dengan folder
  data asli disc NBA Street V3, kalau tidak game hasil ekstrak tidak terdeteksi.
- Kontrol sentuh: deteksi adegan/pertandingan mati, jadi yang tampil tata letak pad biasa.
- WidenAspect kosong: di layar lebar gambar bisa melebar (tahap 7).

## Terukur
- XBE: title 0x45410058, XDK 5849 (sama dengan FIFA Street 2), D3D8 bukan LTCG, SHA-1 d7676ac8...

## Belum diverifikasi
- Dialog, ikon, gambar tombol, terjemahan, `GameImporter`, dan `UpdateChecker` masih warisan FIFA.

- 2026-12-17 (perbaikan dari hud_diag.log): log menunjukkan m=0 sepanjang 73 detik padahal draw naik ke 30-57 ribu/frame.
  Penyebab terukur: InMatch() stub selalu false (src/game/match_state.cpp). Akibatnya input.cpp:557 memakai pemetaan menu
  saat bermain, kontrol sentuh tidak masuk tampilan pertandingan, overlay FPS mati.
  Perbaikan (DUGAAN, belum dikompilasi penuh/diuji di HP): InMatch() true saat D:\sfx\Enviro.ast dibuka, false saat
  D:\fe\ldscreen.viv dibuka. Hanya match_state.cpp dikompilasi (g++ -fsyntax-only). Kalau m= di log baru tidak cocok
  dengan layar, ganti dua nama file itu.
  Font/teks tidak muncul: Lock2DSurface dengan D3DLOCK_NOOVERWRITE tidak memanggil MarkDirty (hanya BlockOnResource yang
  memanggil), jadi strip teks P8 yang ditulis CPU tidak diunggah ulang tepat waktu. Sekarang MarkDirty dipanggil di sana
  (src/d3d/d3d8.cpp). DUGAAN, belum diuji. Penyebab lain yang belum dicek: tes alpha/blend teks, palet P8.
  Belum diperbaiki: hook HUD dan fe_probe masih stub kosong (butuh alamat XBE NBA, tahap 7); MatchPaused() selalu false.

- 2026-12-17 (tahap 3, simbol): game.toml yang dikirim hanya placeholder (tanpa [symbols]) dan xbe_symbols tidak bisa
  dibangun di sandbox (tanpa Zydis/toml++/jaringan), jadi daftar [symbols] hasil build BELUM diperiksa.
  Terukur (default.xbe SHA-1 d7676ac8... cocok), dicari dengan disassembly (tools/xbe_tool.py):
  - D3D_pDevice = 0x362518.
  - D3DDevice_SetPalette 0x353A60: menyimpan palet ke [pDevice + stage*4 + 0xF98] (cocok dengan layout CDevice_Palettes).
  - D3DDevice_EndPush 0x356ED0: `mov eax,[esp+4]; mov ecx,[pDevice]; mov [ecx],eax; ret 4`.
  - D3DDevice_BeginPush 0x356EB0: `mov ecx,[pDevice]; push 0; call 0x35D780` (flush state), Count+1, `jmp 0x357380`
    (cadangkan dword, MakeSpace 0x357230 bila penuh, kembalikan [pDevice+0]); ret 4. Dipanggil dari kode game (xref 0x21BC51,
    0x22616C, 0x22633D, 0x22644C).
  - Visibility test: SALAH, lihat koreksi di bawah. (Dulu dicatat tidak ada di image; pencarian saya memakai header 0x417C8
    padahal header aslinya 0x817C8.)
  Perubahan: tools/ensure_symbols.py (dua override baru), tools/check_symbols.py (baru), ROADMAP.md.
  DUGAAN, belum diuji di HP: dengan BeginPush/EndPush aktif, HLE `D3DDevice_BeginPush/EndPush` (src/d3d/d3d8.cpp) mulai
  berjalan; sebelumnya primitif inline dari EndPush tidak digambar. Host memberi ScratchPush(a[0]*4), sedangkan aslinya
  mencadangkan Count+1 dword; bila ada tulisan melewati batas, ubah ke (a[0]+1)*4.
  Belum dicek: simbol DSOUND dan sisanya dari xbe_symbols (butuh game.toml hasil build).

- 2026-12-17 (tahap 3c, DSOUND): dicari lewat disassembly default.xbe (tabel .XTLID, vtable stream, thunk this-adjust).
  Terukur:
  - IDirectSoundBuffer_SetEG 0x366049 (id 0xB0067, pemanggil 0x2CC99F) dan IDirectSoundBuffer_Pause 0x3660FD (id 0xB0057,
    pemanggil 0x2CD7E0 dan 0x2CD83D): thunk 0x1C byte, this -= 0x1C, lalu call 0x365E4A / 0x365631. Cocok dengan override
    di tools/ensure_symbols.py.
  - Tidak di-link game: IDirectSoundBuffer_Lock (0xB0056), IDirectSoundBuffer_Unlock (0xB007F),
    IDirectSoundBuffer_SetVolume (0xB007C), IDirectSoundStream_SetEG (0xB008C), CDirectSoundStream_SetVolume dan
    CDirectSoundStream_Pause. Tidak ada id-nya di .XTLID. Dari 263 entri .XTLID, 70 terpetakan ke nama signatures.toml.
  - Vtable stream mulai 0x3ED7A8, 8 slot: AddRef 0x36583C, Release 0x365883, GetInfo 0x3658D1, GetStatus 0x3659D0,
    Process 0x365A21, Discontinuity 0x365938, Flush 0x365985, destruktor 0x36729A. Tanpa slot Pause/SetVolume.
  - Wrapper 0x52 byte hanya 0x365F34, 0x365F86, 0x3665C0 (callee 0x23, 0x1D, 0x1D); CDirectSoundStream_SetVolume
    butuh callee 0x1C (dengan callee 0x98 di bawahnya), tidak ada.
  Perubahan: tools/check_symbols.py (Lock, Unlock, SetVolume, CDirectSoundStream_SetVolume dan _Pause pindah dari WAJIB
  ke DIKETAHUI_ABSEN), ROADMAP.md 3c, CATATAN_BUG.md.
  Batasan / belum diverifikasi: pembagian fungsi memakai linear-sweep, ukuran bisa meleset 1-2 byte (0x1D vs 0x1C),
  jadi cocokkan juga lewat hash signature. Nama di balik stub 0xB0090, 0xB0095, 0xB0096 belum dipetakan. Skrip belum
  dijalankan terhadap game.toml hasil build.

- 2026-12-17 (KOREKSI tahap 3, dari game.toml hasil build + xref di default.xbe):
  Terukur:
  - Visibility test ADA di image. D3DDevice_BeginVisibilityTest 0x353BB0 (menulis header 0x817C8, dua dword bernilai 1),
    EndVisibilityTest 0x353C50, GetVisibilityTestResult 0x352CE0. Dipanggil game di 0x21A179, 0x21A19E, 0x21A1CE.
    Catatan 3b sebelumnya salah: saya mencari header 0x417C8 (count 1), yang benar 0x817C8 (count 2).
  - Build run 50101076053: BUILD SUCCESSFUL, game.toml berisi nilai tak nol untuk ketiganya, dan check_symbols.py pada
    game.toml itu: WAJIB KOSONG tidak ada (259 simbol terbaca, 67 bernilai 0).
  - Lima fungsi DSOUND yang dipindah ke DIKETAHUI_ABSEN memang 0 di game.toml, termasuk CDirectSoundStream_Pause/SetVolume
    dan IDirectSoundStream_SetEG.
  Masalah: game.toml hasil build berisi D3DDevice_BeginPush = 0x357380, sedangkan override di repo ini 0x356EB0 dan
  keempat pemanggil game (0x21BC51, 0x22616C, 0x22633D, 0x22644C) memanggil 0x356EB0. 0x357380 hanya tujuan jmp dari
  0x356EC6 (pembantu cadangan dword), tanpa flush state. Berarti tools/ensure_symbols.py di repo berbeda dari yang saya
  kirim. Perbaikan: ubah ke 0x356EB0 di tools/ensure_symbols.py. Dampak nilai 0x357380 terhadap HLE BeginPush: DUGAAN,
  belum diuji.
  Belum diverifikasi: host stub visibility test kini aktif (sebelumnya 0 = nonaktif), perilakunya belum diuji di HP.
  Perubahan: tools/check_symbols.py (visibility masuk WAJIB, DIKETAHUI_ABSEN hanya DSOUND), CATATAN_BUG.md, ROADMAP.md.

- 2026-12-17 (3c-2): override D3DDevice_BeginPush di tools/ensure_symbols.py diubah 0x357380 -> 0x356EB0.
  Terukur (xref default.xbe): 0x356EB0 dipanggil 4 kali oleh game; 0x357380 dipakai internal D3D (6 call, 1 jmp).
  Belum diverifikasi: build ulang dan uji di HP.

- 2026-12-18 (tahap 5, diagnosis audio): native/audio.cpp menulis `audio: puncak game=.. keluar=..` ke hud_diag.log tiap
  2 detik (perlu HUD LOG aktif). game = campuran dari game sebelum musik aplikasi; keluar = yang diserahkan ke SDL.
  0.000 terus = mixer sunyi; > 0 tapi tidak terdengar = masalah di keluaran/volume HP. Belum dikompilasi, belum diuji di HP.
  Tahap 5 belum dicentang.

- 2026-12-18 (tahap 5 selesai): konfirmasi pengguna: suara sudah keluar dan video aman. ROADMAP.md tahap 5 dicentang.

- 2026-12-18 (tahap 6a, gamepad): pemetaan default warisan FIFA (L1/R1 = LT/RT, L2/R2 = White/Black) diganti mengikuti
  pad Xbox: L2/R2 = LT/RT, L1/R1 = White/Black. Turbo di Xbox ada di trigger (ulasan GameRevolution, bukan diukur di XBE).
  native/input.cpp: Read, LooseKey, MergeLoose, OutputCode, label halaman CONTROLLER, binding trigger tersimpan
  (id lama tetap dipakai). Tambah log `pad:` ke hud_diag.log (perlu HUD LOG aktif).
  Terukur: native/input.cpp lolos g++ -fsyntax-only (header SDL tiruan, bukan SDL asli). Belum diverifikasi: build APK dan uji di HP.

- 2026-12-18 (tahap 6a selesai): pengguna mengonfirmasi gamepad normal dan baik di HP. ROADMAP.md 6a dicentang.
  File terbaru tadinya berada di subfolder StreetV3/; disalin ke root (native/input.cpp, native/audio.cpp).
  Subfolder StreetV3/ boleh dihapus setelah zip ini ditimpakan.
- 2026-12-18 (tahap 6b, analisis hud_diag.log, belum ada kode): pembacaan D:\fe\ovl.viv pos=8889088 muncul sekitar
  50 ms setelah Start di 184.64, 197.97, 221.24 s. DUGAAN itu membuka menu jeda, tetapi tidak muncul pada Start
  lain, jadi tidak cukup andal untuk MatchPaused(). Perlu default.xbe untuk mencari alamat status jeda.

- 2026-12-18 (tahap 6b, analisis statis default.xbe SHA-1 d7676ac8..., belum ada kode):
  Kandidat status jeda: g = u32[0x46701C]; m = u32[g+8]; P = m+0x168; dijeda = u8[P+1] != 0.
  Bila g atau m nol, anggap tidak dijeda.
  Terbaca dari disassembly:
  - 0x12CB5C mengirim u8[P+1] ke menu sebagai "isLocallyPaused".
  - 0x183830 (fungsi 0x1837E0) menulis 1 ke P+1 dan indeks pemain ke P+0xC.
  - P+1 dinolkan di 0x180E6A, 0x180EA6, 0x1815C8, 0x181635, 0x18168E, 0x18378B.
  - 0xFB9C1 membaca u8[m+0x169] (= P+1).
  - u32[0x46701C] diisi di 0x18D8FD dan dinolkan di 0x18D972; u32[g+8] dinolkan di 0x18D94F.
  Belum diverifikasi: nilai saat berjalan di HP, jeda offline lewat 0x1837E0, perilaku saat hitung mundur lanjut.
  Dibutuhkan untuk kode: src/game/possession_log.cpp (tempat MatchPaused) dan cara host membaca memori game.

- 2026-12-18 (tahap 6b, kode): MatchPaused() di src/game/possession_log.cpp membaca u8[[[0x46701C]+8]+0x169]; log
  `jeda: 0/1` ke hud_diag.log tiap berubah. native/input.cpp dan native/audio.cpp disertakan lagi karena versi root repo
  masih lama (yang terbaru ada di subfolder StreetV3/, boleh dihapus).
  Terukur: possession_log.cpp lolos g++ -fsyntax-only. Belum diverifikasi: build APK dan uji di HP.

- 2026-12-18 (tahap 6b, hasil hud_diag.log): pertandingan, Start ditekan berulang (70.6-90.1 s). Terukur: tidak ada satu pun
  baris `jeda:`, dan `menu=0` juga pada baris pad saat Start dilepas. ovl.viv pos=8889088 terbaca ~50 ms setelah sebagian
  Start (DUGAAN: menu jeda terbuka). Belum diketahui apakah APK yang diuji sudah memuat kode 6b.
  Dicek ulang di default.xbe: penulis u8[P+1]=1 (0x1837E0) dipanggil dengan P sebagai this; P = m+0x168.
  Perubahan: src/game/possession_log.cpp menulis `jeda: v2 paused= owner= g= m=` (baris pertama dan tiap perubahan).
  Belum diverifikasi: build APK dan uji di HP. 6b belum dicentang.

- 2026-12-18 (tahap 6c, kontrol sentuh NBA): gambar sepak bola diganti (tools/nba_art.py): A PASS/SWITCH, B SHOOT/BLOCK,
  X TRICK/STEAL, Y PICK/REBOUND, lencana stik kanan TRICK, pil TURBO LT/RT. native/touch.cpp: LT/RT tampil di pertandingan;
  gestur geser Y (kombo FIFA) dan turbo otomatis stik kiri dimatikan. menu.cpp: overlay "FIFA STREET" jadi "NBA STREET".
  Sumber pemetaan tombol: panduan PS2/GameCube di web dipadankan ke pad Xbox (DUGAAN, bukan diukur di XBE).
  Belum dikompilasi (header SDL tidak ada), belum diuji di HP.
- 2026-12-18 (tahap 6b, dugaan): P+1 kemungkinan hanya jeda online (pesan di sekitarnya "You have no pauses left",
  "You must have the ball to pause"). Bila log v2 tetap paused=0, cari jalur jeda offline (CGamePauseTask, 0x6C842).

- 2026-12-18 (tahap 6c, skin pengguna): tombol pertandingan dan cincin stik dipotong dari tools/ref/nba_skin_*.jpg
  (tools/nba_art.py); Y tidak ada di skin, dibuat dengan gaya sama (Pick/Rebound). Tiga tombol turbo di native/touch.cpp:
  hijau = LT (tempat lt), kuning = LT+RT (tempat rt), merah = LT+RT+L3 (tempat l3). kMatchVersion 9 (tata letak
  pertandingan kembali ke bawaan). Gambar bertahan (d_*) hanya tampil bila MATCH BUTTONS = DEFENSE, karena deteksi
  penguasaan bola belum ada. Belum dikompilasi, belum diuji di HP.
- 2026-12-18: skin bertahan baru: Block di Y (d_y), tombol B disembunyikan saat DEFENSE. Belum dikompilasi/diuji.
- 2026-12-18: ROADMAP.md (6d-6h) dan HANDOFF_AI.md dibuat untuk sesi berikutnya. Tidak ada perubahan kode.
- 2026-12-18 (tahap 6g, permintaan pengguna): turbo jadi satu tombol; geser atas = kuning, geser kanan = merah, gambar
  berganti warna. Tombol rt dan l3 disembunyikan di pertandingan. Latch 1,5 detik (dari usulan, belum diuji).
  kMatchVersion 10. Belum dikompilasi, belum diuji di HP.
- 2026-12-18 (6g): panah geser di tombol turbo (atas kuning, kanan merah). Belum dikompilasi/diuji.
- 2026-12-18: APK dengan turbo 1 tombol berhasil dibuild dan tampil di HP (screenshot pengguna, Pixel 7a). Gestur belum
  dikonfirmasi. Tata letak bawaan diambil dari screenshot; Y disembunyikan saat menyerang dan menggantikan B saat
  bertahan; kMatchVersion 11 (belum dibuild). Pergantian otomatis (6h) belum: butuh default.xbe untuk alamat
  penguasaan bola.
- 2026-12-18 (tahap 6h, analisis default.xbe SHA-1 d7676ac8..., DUGAAN): pergantian serang/bertahan otomatis di
  src/game/possession_log.cpp. Terbaca: 0x18FA0 mengembalikan objek [[0x44CE50]+0x15C]+0x104[+0x18C]; pemain +0x284
  nomor, +0x28C (kemungkinan tim; diisi 0x284A0/0x4D368); 0x17BCB0 membaca entri kontroler (+0x288 tim, +0x290 jumlah).
  Belum diverifikasi: apakah objek itu pemegang bola, arti +0x28C, hasil di HP. Kirim hud_diag.log (baris "bola:").
  Kalau terbalik atau salah, pilih ATTACK/DEFENSE di MATCH BUTTONS.

- 2026-12-18 (tahap 6h v2, permintaan pengguna: "tim memegang bola atau tidak", bukan serang/bertahan): ikon tombol tidak berubah
  karena deteksi lama (a) hanya dipanggil lewat MatchPaused(), yang tidak jalan bila InMatch() salah (tebakan nama file), dan
  (b) membandingkan tim pemegang bola dengan +0x288 entri kontroler (arti belum pasti).
  Perubahan: src/game/possession_log.cpp (ReadBall/UpdateBall, PollPossession), native/input.cpp (Poll port 0 memanggil
  PollPossession tanpa InMatch), src/common/options.h, native/touch.cpp dan translations.cpp (label HAS BALL / NO BALL).
  Dasar (terbaca dari default.xbe SHA-1 d7676ac8...): game memeriksa "You must have the ball to pause" di 0x17BF10; pemegang bola =
  objek [[0x44CE50]+0x15C]+0x104[slot=+0x18C], +0x284 nomor pemain, +0x28C tim (ditulis 0x284A0). Tim pengguna diambil dari objek
  pemain bernomor sama dengan pemain pengguna ([G+4]+i*0x21C+0x294). Tim sama = pegang bola. Perubahan dipakai setelah 4 bacaan
  sama. Terukur: possession_log.cpp lolos g++ -fsyntax-only. DUGAAN, belum diuji di HP: arti +0x28C (tim). Kirim hud_diag.log
  (baris "bola: v2 pegang= pemegang= timpemegang= pemainku= timku=") bila ikon masih salah/terbalik.

- 2026-12-18 (ikon turbo, permintaan pengguna): turbo bawaan (tidak disentuh/level 0) harus PUTIH, bukan hijau; geser atas tetap
  kuning, geser kanan merah. Tambah aset app/src/main/assets/touch/t_white.png (t_green.png dengan warna dinetralkan, alfa sama),
  terdaftar di g_art dan dipakai di ArtOf (native/touch.cpp). t_green.png tidak lagi dipakai. Belum dikompilasi/diuji di HP.

- 2026-12-18 (tahap 7, layar penuh gepeng, permintaan pengguna): bingkai game 4:3 diregangkan host ke bentuk layar (FULL SCREEN),
  sedangkan kamera game tetap beraspek 4:3 sehingga lapangan terlihat gepeng. WidenAspect() kosong sejak tahap 1.
  Terukur (default.xbe SHA-1 d7676ac8...): kamera = kelas dengan fov [+8] (45.0), aspek [+0xC] (4:3), flag widescreen [+0x64];
  0x1CE1A0/0x1CE450/0x1CE4E0 memanggil 0x2239F0(fov, aspek, near, far) dengan aspek 0x3FAAAAAB (4:3), atau 0x3FE38E39 (16:9) bila
  flag menyala. Perbaikan: [[hook]] at 0x2239F0 call NbaProjAspect (tools/game_hooks.toml, ditambahkan ke game.toml oleh
  tools/ensure_symbols.py di build.bat) mengganti aspek 4:3/16:9 itu dengan game::Aspect() (src/game/camera_widen.cpp). Aspek lain
  tidak disentuh; HUD 2D tetap meregang. WAJIB rekompilasi penuh (hook baru), bukan hanya gradlew. Belum dikompilasi/diuji di HP.
  Bila lapangan terlalu lebar/sempit atau ada kamera yang tetap gepeng: kirim screenshot dan sebutkan layar/menu-nya (pemanggil
  0x109e59, 0x1E757A, 0x1E7741, 0x22427C belum diperiksa).

- 2026-12-18 (warna, permintaan pengguna): warna bawaan game kekuningan dan gelap. Tambah COLOR STYLE "MODERN" (5) dan baris
  BRIGHTNESS (50-150%, langkah 5, bawaan 100; `Options::brightness`, disimpan `brightness` di nbastreetv3.toml).
  native/vulkan.cpp: shader present (kPresentHlsl) -> Style() kasus 5 (kurangi kuning, angkat bayangan, "definition" dari selisih
  tetangga, kurva S, vibrance) dan gamma lift post.x untuk brightness; post aktif juga bila brightness != 100.
  Juga: src/common/menu.cpp (baris di dua halaman GRAPHICS), options.h, game_info.cpp, translations.cpp, d3d8.cpp (baris log).
  Nilai look-nya perkiraan (DUGAAN selera), mudah disetel di Style() kasus 5. Belum dikompilasi (tanpa NDK/glslang), belum diuji di HP.

- 2026-12-18 (tahap 6h v3, tombol tidak berganti serang/bertahan): analisis disassembly default.xbe SHA-1 d7676ac8...
  Terukur: 0x17BF10 ("You must have the ball to pause"; true = boleh jeda = pegang bola), dipanggil 0x1837F4 dengan arg kontroler
  lokal ci = u32[list+0xD9C] (list = [[0x46701C]+4]). Rumus: mode u32[list+0xDA8]==1 -> ci == u32[mgr+0x44] (mgr = [0x44CE50]);
  selain itu h0/h1 = jumlah pemain manusia di sisi 0/1 (0x17BCB0, sisi = [kontroler+0x288], jumlah = +0x290); slot = [list+ci*0x21C+0x294];
  tabel = u32[0x45DC20+0x14+slot*4] (singleton 0xEC880, bendera dibuat = bit0 u8[0x45DD9C]); pemegang = 0x18FA0(-1).
  Satu manusia di satu sisi (h0==1 atau h1==1): pegang bola = u32[pemegang+0x28C] != tabel. Dua manusia sesisi: slot == u32[pemegang+0x284].
  Terukur: (v2 membandingkan +0x28C dengan +0x28C pemain bernomor sama, tebakan yang bisa salah bila +0x284 bukan nomor global.)
  Perubahan: src/game/possession_log.cpp memakai rumus game itu sebagai penentu utama; perbandingan tim v2 jadi cadangan. Log baru
  `bola: v3 pegang= game= tim= ... ci= mode= manusia=h0/h1 tabel=` (perlu HUD LOG). Lolos g++ -fsyntax-only.
  DUGAAN, belum diuji di HP: nilai saat berjalan (apakah singleton sudah dibuat sebelum jeda pertama; bila `tabel=-99` terus, bendera
  0x45DD9C belum menyala dan yang dipakai cadangan v2). Kirim hud_diag.log (baris "bola: v3") bila ikon masih tidak berganti.

- 2026-12-18 (tahap 6h v4, tombol tidak berganti, permintaan pengguna): v3 (rumus game + tabel 0x45DC20) tidak terbukti benar, jadi
  penentu utama diganti. Terukur (default.xbe SHA-1 d7676ac8..., disassembly 0x284A0-0x284EF): game menyimpan nomor pemain
  (hasil 0x14530) ke +0x284 lalu `idiv 3`; sisa disimpan ke +0x288 (urutan di dalam tim, BUKAN sisi), jadi tim = nomor / 3.
  Terukur (0x17BF10): slot pemain pengguna = u32[list + ci*0x21C + 0x294], dibandingkan dengan u32[pemegang+0x284], jadi slot itu
  juga nomor pemain 0..5. Perubahan: src/game/possession_log.cpp: pegang bola = (nomor pemegang / 3) == (slot pengguna / 3);
  rumus game (v3) dan perbandingan tim (v2) hanya cadangan bila nomor di luar 0..5. Log: `bola: v4 pegang= (dipakai=) nomor= game= ...`.
  Lolos g++ -fsyntax-only. Belum diverifikasi: build APK dan uji di HP. Bila ikon masih tidak berganti, kirim hud_diag.log (baris "bola: v4")
  dan pastikan MATCH BUTTONS = AUTO (bukan ATTACK/DEFENSE).

- 2026-12-18 (HUD tetap 4:3 di layar penuh, permintaan pengguna): game menggambar HUD ke bingkai 640x480 yang diregangkan host ke
  bentuk layar, jadi scoreboard melebar. native/vulkan.cpp: HudSqueeze() menyisipkan ke shader vertex (program vertex game dan
  XYZRHW) baris `q.x *= ext.x` untuk gambar layar-2D (oPos.w == 0, atau XYZRHW) pada target 4:3. ext.x = (4/3) / Aspect()
  (HudSqueezeFactor, hanya saat InMatch() dan aspek > 4:3; selain itu 1 = mati). Titik x dalam 0,4% dari tepi target dibiarkan,
  supaya fade, lapisan layar penuh dan latar tetap menutupi bingkai. kHudSqueezeSalt di VertexKey membuang cache shader lama.
  Akibat yang diketahui (DUGAAN, belum diuji di HP): seluruh HUD pertandingan (bukan hanya scoreboard) memampat ke tengah, menu
  jeda ikut; elemen yang menempel tepat di tepi kiri/kanan tidak ikut memampat (tetap menempel ke tepi). Bergantung pada
  InMatch() (tebakan nama file, lihat match_state.cpp): kalau tidak ada efek, cek `m=` di hud_diag.log.
  Tidak dikompilasi penuh (tanpa NDK/Vulkan/glslang di sandbox): HLSL yang disisipkan belum dikompilasi glslang.

- 2026-12-18 (permintaan pengguna): setelan MATCH BUTTONS dihilangkan dari menu (src/common/menu.cpp: baris enum kMatchRole dan
  case-nya dibuang). Mode peran selalu AUTO (g_role_mode = 0 di native/touch.cpp, tidak ada lagi yang mengubahnya), jadi tombol
  hanya mengikuti deteksi bola v4. Belum dikompilasi, belum diuji di HP.

- 2026-12-18 (ikon, permintaan pengguna): ikon aplikasi diganti gambar "STREETBALL V3" dari pengguna (dipotong ke kotak membulat).
  Ikon adaptif: latar = gambar yang diburamkan, depan = kotak membulat 288 px di tengah kanvas 432 px; ikon lama (mipmap-*) = kotak
  membulat. File: app/src/main/res/drawable-nodpi/ic_launcher_art.png, ic_launcher_fg.png, mipmap-*/ic_launcher.png.
  Belum dibuild, belum dilihat di HP.

- 2026-12-18 (tema pengaturan, permintaan pengguna): panel pengaturan memakai tema gelap seperti screenshot pengguna, digambar lewat kode
  (src/common/menu.cpp), bukan gambar set_bg/set_parts (file itu tidak dipakai lagi tetapi masih ada): panel abu gelap membulat,
  tab dalam pil putih dengan tab terbuka merah, garis tipis antar baris, label abu dan nilai putih, panah kotak membulat, ACCEPT berbingkai,
  DEFAULTS merah, "Port by PrdnID" dengan chip versi merah tua. Baris INSPIRATION dihapus dari CREDITS (nama "Rangga Casper" masih
  ada di kCreditNames tetapi tidak tampil). Belum dikompilasi (tanpa header ImGui di sandbox) dan belum dilihat di HP; ukuran dan
  posisi memakai koordinat gambar lama (1344x756), jadi mungkin perlu penyesuaian halus dari screenshot hasilnya.

- 2026-12-18 (hud_diag.log pengguna: scoreboard dan tombol tidak berubah): Terukur dari log: m=1 benar saat bertanding (22753 baris),
  tetapi TIDAK ada satu pun baris `bola:` atau `jeda:`. Penyebab: hudlog::On() selalu false di build resmi (src/common/hudlog.cpp:140),
  dan kode 6b/6h mengecek On() sebelum menulis, jadi lognya tidak pernah muncul (hudlog::Line sendiri tetap menulis, seperti baris
  `pad:`). Deteksinya sendiri mungkin sudah jalan; tidak bisa diketahui dari log itu. Perbaikan: possession_log.cpp menulis baris
  `bola: v4` dan `jeda:` tanpa cek On(). Belum diketahui apakah APK yang diuji sudah memuat HUD squeeze/v4 (log tidak mencatat versi build).
  HUD squeeze: scr2d sekarang juga true untuk program vertex dengan oPos.w == 1 bila draw tanpa depth test/write (ext.y), karena belum
  terbukti HUD NBA memakai w=0. Baris baru `hudk:` tiap 2 s saat bertanding: k, aspek, jumlah draw, draw di target 4:3, xrhw, tanpa_depth,
  ukuran surf. Kirim log baru: `hudk:` menunjukkan apakah squeeze aktif (k < 1) dan menyentuh draw; `bola:` menunjukkan deteksi bola.

- 2026-12-18 (0.1.5, tahap 6h v5, default.xbe SHA-1 d7676ac8... dari pengguna, disassembly objdump): PENYEBAB pemainku=-1 dan manusia=0/0.
  Terukur: daftar kontroler [[0x46701C]+4] (field +0xD9C/+0xDA0/+0xDA8, entri +0x288/+0x290/+0x294) diisi dari file config oleh
  0x1892A4/0x190202 (jumlah kontroler dari config, +0xD9C = indeks kontroler yang namanya cocok [x+0x1040]+0x310), dan rumus
  0x17BF10 ("You must have the ball to pause") serta 0x17BCB0 hanya memakainya untuk permainan online. Offline daftar itu kosong,
  jadi v3 dan v4 tidak pernah mendapat pemain pengguna dari sana.
  Terukur: penetapan kontroler offline ada di singleton 0x45DC20 (0xEC880, alamat tetap): u8[S+0x54+slot] = slot dipegang manusia
  (ditulis 0xD97C0 dari 0x12CFF4/0x12D029), u32[S+0x14C+slot*4] = indeks kontroler (dibaca 0x14DA90 untuk pad; -1 bila bukan manusia),
  u32[S+0x14+slot*4] = sisi (ditulis 0xDCF20). slot 0..5 = nomor pemain (0x14530: nomor = indeks + 3*tim; 0x284A0 menyimpan nomor ke
  +0x284, sisa bagi 3 ke +0x288, tim ke +0x28C), jadi tim = slot / 3.
  Terukur (0x1837F4-0x183874): 0x17BF10 true = jeda diizinkan (pegang bola); false menampilkan pesan di 0x18388C. Jadi rumus v3
  `tim pemegang != tabel[slot]` = pegang bola memang benar menurut game (tidak terbalik).
  Perubahan: src/game/possession_log.cpp memilih slot dengan u8[S+0x54+i] != 0 dan kontroler 0 (cadangan: slot manusia pertama), lalu
  pegang bola = (nomor pemegang / 3) == (slot / 3). Perbandingan rumus game memakai tabel dicatat sebagai `game2=` (pembanding saja).
  Lolos g++ -fsyntax-only. DUGAAN, belum diuji di HP: u8[S+0x54+slot] sudah terisi saat bertanding offline (diisi dari menu depan lewat
  callback Flash 0x12CF50). Kirim hud_diag.log (baris "bola: v5"): `sumber=1` dan `hum` bukan 00 berarti tabelnya terbaca benar;
  `sumber=0` berarti tabel kosong dan yang dipakai tetap cadangan (tim 0 / belajar dari tombol A).
- 2026-12-18 (scoreboard 4:3, TIDAK diubah di 0.1.5): bukan karena tidak dicoba, tetapi hook yang akurat belum ditemukan secara statis.
  Terukur: HUD pertandingan adalah film Flash (fe/hud.viv 0x143F04 dan fe/chyron.viv 0x1463F9, dimuat lewat 0x2076D0; objek film di
  [[0x45F1A0]+0x5B4]), bukan quad yang digambar game langsung. Game punya mode widescreen sendiri: bendera video EEPROM
  (ExQueryNonVolatileSetting 8, bit 0x10000, dibaca 0x212183) dikirim ke Flash sebagai variabel "widescreen" (0x12EF00) dan ke bendera
  kamera [cam+0x64] (0x1CE2DF). Host sudah melaporkan bendera itu saat Aspect() >= 1.5 (native/main.cpp Widescreen()), jadi tata letak
  widescreen milik HUD sudah aktif; pelebaran yang masih terlihat berasal dari peregangan bingkai 640x480 oleh host, yang hanya bisa
  diperbaiki di pembuatan matriks proyeksi Flash (belum ditemukan, kandidat: objek tampilan [0x44C8D4] dengan lebar [+0x20]=640.0 dan
  tinggi [+0x24]=480.0, ditulis 0x13DAB) atau di HudSqueeze (vulkan.cpp) yang sudah ada. Kirim baris `hudk:` dari hud_diag.log agar
  HudSqueeze bisa dinilai dengan data.

- 2026-12-18 (0.1.6, tombol masih terbalik, hud_diag.log 0.1.5 + screenshot pengguna): Terukur dari log: tabel 0x45DC20 terbaca benar
  (sumber=1 hum=01 kontroler=0 sisitabel=0, slot pemain 0). Terukur: saat pemegang=3..5 (timpemegang=1) numhas=0 tetapi game2=1,
  saat pemegang=0..2 (timpemegang=0) numhas=1 tetapi game2=0; screenshot (lawan memegang bola, tombol serang tampil) cocok dengan
  game2 sebagai kebenaran dan numhas terbalik. Kesimpulan: tim pemain pengguna menurut game = +0x28C pemain yang BERBEDA dari
  tabel[slot] (tabel[slot] menyimpan sisi lawan), jadi nomor/3 tidak bisa dipakai langsung. Perubahan: possession_log.cpp memakai
  game2 sebagai penentu utama; cadangan numhas dibalik bila sumber=1. DUGAAN, belum diuji di HP: berlaku di semua mode offline.
- 2026-12-18 (scoreboard, hud_diag.log 0.1.5): hudk: k=0.600 aspek=2.222 hud=1.333 draw~30000 di4:3=draw tanpa_depth~340 surf=640x480.
  Terukur: HudSqueeze aktif (k<1) tetapi di screenshot scoreboard masih melebar (kiri dan kanan terpisah jauh), jadi pemampatan tidak
  menyentuh draw HUD. di4:3 = draw berarti semua draw (3D juga) menuju target 640x480, jadi penghitung itu tidak membedakan HUD.

- 2026-12-18 (0.1.7, permintaan pengguna: di luar match hanya D-pad + A B X Y, skin white line sama dengan match): native/touch.cpp:
  ButtonShown: START dan SELECT (TopPill) hanya tampil saat g_look_match (di editor tetap lewat cabang editor); MenuStripsShown() selalu false
  (tombol besar A Select dan kodenya di DrawStrip/BigAHit tidak lagi aktif; tidak dihapus). Terukur dari kode: D-pad menu sudah memakai
  wl_dpad lewat SkinArt("md_dpad") dan A B X Y menu memakai wl_a/wl_b/wl_x/wl_y lewat SkinArt (MenuFace), yaitu gambar white line yang sama
  dengan tombol serang di match. Roda gigi pengaturan sengaja dipertahankan (satu-satunya jalan ke pengaturan). Belum dikompilasi
  (tanpa header ImGui/SDL di sandbox), belum dilihat di HP. Bila masih ada tombol lain di luar match, kirim screenshot dan nama layarnya.

- 2026-12-18 (0.1.8, permintaan pengguna: pakai skin Xbox Classic, semua tombolnya, bawaan hanya D-pad + A X Y B + START + BACK, sisanya di Edit Layout):
  Gambar: tools/xbox_classic_art.py memotong tools/ref/xbox_classic_set.jpg (garis putih, 1344x756) menjadi assets/touch/xc_*.png
  (xc_a/b/x/y/white/black, xc_back/start pil, xc_lt/rt pedal tegak, xc_logo, xc_dpad utuh, xc_ls/rs_ring + xc_ls/rs_knob). Terukur: tiap kotak
  tombol di gambar asli 88 px (bulat), 81x51 (pil), 89x132 (trigger), 148 (D-pad), 153 (stik), 243 (logo); lengan D-pad berjarak 0.56 jari-jari
  cakram dari tengah, tepi gambar 1.04 jari-jari (DrawClassicDpad: setengah ukuran gambar = 1.86 langkah).
  Kode (native/touch.cpp): tema kThemeXboxClassic (bawaan, simpan "skin_version"), SkinArt/ClassicArt/ArtOf memetakan semua kontrol ke xc_*;
  D-pad digambar satu cakram di bawah empat bantalan (menu: g_menu, match: tengah empat tempat layout); stik memakai cincin + bola (bola 0.56 dari
  cincin, geser 0.40); LT memberi warna kuning/merah menurut tingkat turbo. kMatch: bawaan D-pad, A, B(Y), X, START, BACK, logo Xbox tampil; LT, RT,
  L3, R3, BLACK, WHITE, kedua stik tersembunyi (kMatchVersion/kOldestMatch 13: tata letak match tersimpan diganti sekali; kXboxVersion 2).
  ButtonShown: START/BACK tampil di match dan di menu (membalik 0.1.7), BLACK/WHITE/RT boleh tampil bila tema XBOX CLASSIC, Edit Layout menampilkan semua
  kontrol skin (kecuali Y, yang berdiri di tempat B, dan L3/R3 yang tidak ada di gambar).
  DAMPAK yang perlu diketahui: stik kiri tersembunyi bawaan, jadi gerak di match lewat D-pad sampai stik dimunculkan di Edit Layout; LT (turbo) juga tersembunyi
  bawaan. RT yang disentuh menekan RT (turbo NBA memakai LT + RT + L3, jadi RT sendirian bisa ikut menyalakan sebagian turbo).
  Belum dikompilasi (tanpa header SDL3/ImGui/toml++ di sandbox; hanya tanda kurung dicek seimbang), belum dilihat di HP. Bila tampilan D-pad/pil meleset, kirim screenshot.
  File folder StreetV3/ dalam zip unggahan adalah salinan lama (0.1.0) dan tidak dipakai.


- 2026-12-18 (0.1.9, koreksi permintaan pengguna: match tidak boleh memakai D-pad/skin Xbox Classic; itu hanya untuk menu, pause, dan selain match): kMatch
  dipulihkan dari tabel float di libmain.so APK lama (05:49, sebelum 0.1.8): A B X Y, LT (0.1392,0.2148), RT, START, BACK, gerigi, L3 (turbo), stik kiri
  dan stik SKILL tampil; D-pad dan R3 tersembunyi; BLACK/WHITE (baru) tersembunyi. Classic() sekarang false saat g_look_match, jadi match memakai
  skin match/white line seperti sebelum 0.1.8 dan Edit Layout match kembali ke daftar lamanya. kMatchVersion/kOldestMatch 14: layout match tersimpan
  (termasuk bawaan 0.1.8 yang salah) diganti sekali. Nilai hidden LT/RT dari tabel lama diambil apa adanya. Belum dikompilasi, belum diuji di HP.

- 2026-12-18 (0.1.10, permintaan pengguna: hapus tema XBOX CLASSIC, sisa WHITE LINE + CUSTOM; menu pause pakai D-pad; Edit Layout D-pad mengatur tombol menu): native/touch.cpp:
  semua kode xc_* (SkinArt, ClassicArt, DrawClassicDpad, stik, tint turbo, kSkinVersion) dihapus; kThemeCount 2. WantMatch() sekarang juga false bila
  game::PauseDepth() > 0 atau game::FeMenuShown() (screenshot Controller Layout dari menu pause masih menampilkan stik dan Turbo karena MatchPaused()
  tidak melihat submenu pause). DUGAAN: FeMenuShown()/PauseDepth() benar untuk layar itu; belum diuji. MenuGroup/ButtonShown halaman D-PAD memuat A B X Y menu
  (kMenuDiamond) selain D-pad. File xc_*.png, tools/xbox_classic_art.py, tools/ref/xbox_classic_set.jpg tidak dipakai lagi dan boleh dihapus. Belum dikompilasi.

- 2026-12-18 (CATATAN pengguna, struktur skin): tema kontrol WHITE LINE punya 3 jenis gambar: (1) MATCH ATTACK (wl_*), (2) MATCH DEFENSE (wld_*),
  (3) MENU (gambar yang dikirim pengguna). BELUM JELAS: apakah "gambar menu" = gambar Xbox Classic (tools/ref/xbox_classic_set.jpg, xc_*.png) atau screenshot
  Controller Layout; sampai dikonfirmasi, JANGAN hapus xc_*.png dan tools/xbox_classic_art.py (HAPUS.txt 0.1.10 ditunda). Kode saat ini: menu memakai md_dpad dan d_*
  (wl_dpad, wld_*); belum ada set gambar menu terpisah.

- 2026-12-18 (0.1.11, konfirmasi pengguna: gambar MENU = gambar Xbox Classic): ArtOf: MenuFace memakai xc_a/b/x/y, D-pad menu satu gambar xc_dpad (setengah lebar 619*u = 0.157
  tinggi layar x skala; dugaan, lengan salib sejajar bantalan, belum dilihat di HP). Hanya xc_a, xc_b, xc_x, xc_y, xc_dpad dipakai; xc_back/start/logo/lt/rt/black/white/ls_*/rs_* boleh dihapus.
  Rencana skin: WHITE LINE = match attack (wl_*), match defense (wld_*), menu (xc_*). Belum dikompilasi.

- 2026-12-18 (0.1.12, screenshot layar NBA logo: D-pad grafiti FIFA Street 2 dan A B X Y kaca berwarna masih tampil; permintaan: ubah semua kecuali gerigi, START, SELECT):
  MenuSkin() = (bukan match, atau halaman D-PAD editor) dan tema bukan CUSTOM. ArtOf: A B X Y -> xc_*, dpad_* -> xc_dpad (FeIcon juga boleh pakai gambar); digambar satu cakram
  tengah empat bantalan, setengah lebar 3.3 x jari-jari bantalan (dugaan; belum dilihat di HP). Belum dikompilasi. Gambar graffiti dp_* dan a/b/x/y.png lama tidak dipakai lagi di luar CUSTOM.

- 2026-12-18 (0.1.12, screenshot halaman D-PAD di Edit Layout: A B X Y masih lingkaran polos berwarna dengan keterangan X/Y/ENTER/CLOSE): halaman itu mengatur tombol MENU (D-pad
  dan berlian A B X Y, g_menu[kMenuDpad]/[kMenuDiamond]), bukan tombol match; tombol ANALOG kembali ke halaman match. Gambar A B X Y di halaman itu Xbox Classic sejak 0.1.12 (ArtOf FeIcon +
  MenuSkin); screenshot kemungkinan dari build 0.1.11. Teks petunjuk diganti: "MENU BUTTONS: DRAG D-PAD OR A B X Y ...". Belum dikompilasi.

- 2026-12-18 (0.1.13, screenshot layar logo NBA: D-pad grafiti dan A B X Y di tempat kRacing (0.079,0.39) dan (0.917,0.507), padahal Edit Layout halaman D-PAD mengatur g_menu): SceneNow()==Off di luar match
  memakai tempat g_layout (kRacing), tidak bisa diedit. FeDpad dan MenuFace sekarang juga benar bila SceneNow()==Off dan !g_look_match, jadi PlaceOf memakai g_menu. DUGAAN: layar logo itu
  Scene::Off (bukan Clean/Skip); bila tombol masih di tempat lama, FrontScene() memberi adegan lain. Belum dikompilasi.

- 2026-12-18 (0.1.14, screenshot menu PAUSE (Resume Game, Trick Book, Options...) masih memakai stik, Turbo, Block, Steal, Switch): MatchPaused(), PauseDepth() dan FeMenuShown() tidak true untuk
  layar pause utama. Komentar di touch.cpp (bar bawah) mencatat menu pause = Scene::Sub, jadi WantMatch() sekarang false bila SceneNow() adalah Menu atau Sub (mode AUTO). DUGAAN: FrontScene()
  memberi Sub untuk layar pause; bila stik/Turbo masih tampil, log scene perlu dilihat (LOGR "scene:"). Belum dikompilasi.

- 2026-12-18 (warna, permintaan pengguna "hilangkan brightness"): baris BRIGHTNESS dan semua kodenya dibuang (versi 0.1.15). native/vulkan.cpp: gamma lift post.x dan
  `bright` di host dihapus, post aktif hanya bila FXAA atau COLOR STYLE. src/common/menu.cpp: kBrightnessLevels, enum, dua baris halaman GRAPHICS, case. options.h: `brightness`.
  game_info.cpp: kunci `brightness` di toml. translations.cpp: "BRIGHTNESS". d3d8.cpp: baris log. COLOR STYLE (0-5, termasuk MODERN) tidak diubah.
  Belum dikompilasi (tanpa NDK), belum diuji di HP. Perilaku kunci `brightness` lama di toml belum diverifikasi (dugaan: diabaikan).

- 2026-12-18 (warna, permintaan pengguna "sisakan Original, Realistis, Modern, Vivid"): versi 0.1.16. Nilai tersimpan `color_style` tetap 0, 4, 5, 6 (1 sampai 3 = SMOOTH/FILM/COLORFUL dibuang) supaya REALISTIC dan MODERN lama tidak bergeser.
  native/vulkan.cpp: Style() kasus 1-3 dibuang, kasus 6 VIVID = MODERN + saturasi/vibrance dan kontras sedikit lebih tinggi; nilai selain 0/4/5/6 dianggap 0. menu.cpp: kColorStyles {0,4,5,6}, nama 4 pilihan, nilai lama dinormalkan ke 0.
  translations.cpp: SMOOTH/COLORFUL dibuang, VIVID "Cerah" ditambah (REALISTIC tetap). options.h: komentar. Nilai VIVID perkiraan (DUGAAN selera), mudah disetel di Style() kasus 6.
  Belum dikompilasi (tanpa NDK), belum diuji di HP. Terjemahan FILM tidak ada di translations.cpp (tidak perlu dibuang).

- 2026-12-18 (konfirmasi pengguna, tanpa perubahan kode): semua item roadmap selesai: 2b-2 (secrets GitHub), 3 dan 3d, tahap 6 (6b-6h), tahap 7 (7c, 7d), 9, 10.
  Tahap 8 (save/load) tidak dipakai (dibatalkan). 7e (scoreboard 4:3) dibuang dari roadmap. Kode `hud_aspect`/HudSqueezeClip (0.1.4) tidak diubah; bila ingin dibuang juga, minta sesi terpisah.
  Terukur: hanya ROADMAP.md dan CATATAN_BUG.md yang berubah; versi tetap 0.1.16. Status hasil uji berasal dari pengguna, belum diperiksa log.

- 2026-12-18 (0.1.17, permintaan pengguna WAJIB: ikon match hanya muncul saat pertandingan; sebelumnya muncul di berbagai tempat kecuali match):
  AKAR MASALAH (terukur dari kode): InMatch() (src/game/match_state.cpp) hanya bendera dari nama file: true saat D:\sfx\Enviro.ast dibuka, false
  HANYA saat D:\fe\ldscreen.viv dibuka. Tidak ada jalur lain yang menurunkannya, dan FrontScene() (scene_state.cpp), PauseDepth() dan FeMenuShown() adalah stub
  (selalu Off/0/false), jadi touch.cpp WantMatch() tidak punya penyeimbang. Bila bendera tetap true di luar pertandingan (keluar dari match tanpa membuka
  ldscreen.viv, atau Enviro.ast dibuka adegan 3D non-match; log boot 73 dtk menunjukkan adegan 3D tanpa pertandingan), SyncLook() memakai tampilan match
  di menu. Penyebab kedua: layout.toml `match_look = "on"` (MATCH LAYOUT ON) memaksa tampilan match di semua layar.
  Perbaikan: (1) InMatch() = bendera file DAN status pertandingan hidup: possession_log.cpp UpdateBall (tiap bacaan pad port 0) memanggil
  game::NoteMatchLive(slot >= 0, pemegang 0..5, tim 0/1 terbaca); bila tak terbaca > 4000 ms InMatch() = false. Enviro.ast mengosongkan bukti hidup
  (match baru harus terbaca hidup dulu), ldscreen.viv tetap mematikan. (2) MATCH LAYOUT: ON dibuang (tinggal AUTO dan OFF); nilai tersimpan "on" dibaca AUTO
  (native/touch.cpp: muat layout dan StepMatchLook). (3) Baris `match: InMatch=.. file=.. umur_bacaan_ms=.. sebab_file=..` di hud_diag.log tiap
  InMatch() berubah (sebab_file 1 = Enviro.ast, 2 = ldscreen.viv).
  Terukur: g++ -std=c++20 -fsyntax-only lolos untuk match_state.cpp dan possession_log.cpp. touch.cpp TIDAK bisa dikompilasi di sini (tanpa SDL3/imgui/toml++);
  perubahannya dua blok kecil. DUGAAN, belum diuji di HP: (a) bacaan pemegang bola ([0x44CE50]) benar-benar tidak valid/nol di menu dan setelah match
  (bila memori lama tetap terbaca, ikon masih bisa bertahan <= sampai ldscreen.viv); (b) pemegang bola valid sepanjang match sehingga tampilan match tidak
  putus (toleransi 4 dtk). Bila ikon match masih muncul di menu: kirim hud_diag.log, lihat baris `match:` (InMatch=1 saat di menu dan umur_bacaan_ms kecil = memori
  lama masih terbaca, perlu bukti hidup lain). Bila ikon match TIDAK muncul saat bertanding: lihat `match:` (file=1 tetapi InMatch=0 = bacaan pemegang bola gagal).

- 2026-12-18 (0.1.18, permintaan pengguna: rampingkan proyek): terukur dari zip repo yang diunggah. (1) Folder `StreetV3-Android-main/` di dalam repo = salinan lama versi 0.1.0 (322 file, 25 MB);
  tidak ada satu pun file yang hanya ada di sana, 15 file yang beda semuanya versi lebih lama dari root. Penyebab: zip repo diekstrak ke folder induk (ekstrak.yml hanya `unzip -o`, tidak menghapus).
  (2) Folder `StreetV3/` = salinan lama CATATAN_BUG, ROADMAP, native/input.cpp (lebih lama dari root), native/audio.cpp (sama dengan root). (3) 11 gambar `xc_*.png` tidak disebut di kode
  mana pun (daftar seni touch.cpp hanya memuat xc_a, xc_b, xc_x, xc_y, xc_dpad); total 137 KB. Daftar hapus lengkap ada di HAPUS.txt; penghapusan harus manual di GitHub karena workflow tidak menghapus.
  Tidak diubah (sengaja): aset lain (semua ada di daftar seni touch.cpp atau dipakai menu.cpp), `tools/ref` (6,6 MB, bahan skrip pembuat gambar, bukan bagian APK), `default.xbe.enc` (wajib),
  stub src/game (masih dipanggil), `.github/`. Belum dikompilasi/diuji; perubahan kode: tidak ada (hanya aset dan dokumen).

- 2026-12-18 (permintaan pengguna: penghapusan otomatis): `.github/workflows/ekstrak.yml` baru (diberikan terpisah, TIDAK ada di StreetV3.zip karena token workflow tidak boleh mengubah workflow; pengguna menempelkannya manual
  lewat GitHub: .github/workflows/ekstrak.yml, ikon pensil). Setelah `unzip` ia membaca HAPUS.txt dan menghapus baris berformat `HAPUS: <path>`; path dilindungi/tidak valid dilewati (kosong, `.`, `/...`, memuat `..`, `.git*`, .github,
  src, native, app, sdk, tools, config, gradle*, build.gradle, settings.gradle, CMakeLists.txt, default.xbe.enc). Terukur di sandbox (git repo tiruan): 13 path terhapus, isi 37,0 MB menjadi 11,8 MB; path terlarang dilewati; YAML terbaca.
  Belum pernah dijalankan di GitHub Actions. Format HAPUS.txt berubah: hanya baris `HAPUS: ` yang diproses; tulis ulang HAPUS.txt tiap perampingan berikutnya.
