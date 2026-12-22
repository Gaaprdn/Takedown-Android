# Catatan bug dan riwayat (Burnout 3: Takedown)

## Status
Versi 0.1.1 Beta. Tahap 0 dan 1 selesai, Tahap 2 berjalan: 0.1.1 memperbaiki crash SetTile (belum diuji di HP, lihat riwayat 2026-12-22). Riwayat project dasar (FIFA Street 2) dan leluhurnya (NBA Street V3): `arsip/`.

## Riwayat
- 2026-12-22 (0.1.8): 0.1.7 macet di LOADING setelah `skip movie D:\ovid\englis30.xmv` (hud_diag_080c27). Jangan sembunyikan file movie. Cara berikutnya: hook pemutar movie di default.xbe (butuh XBE).
- 2026-12-22 (0.1.6): 0.1.5 sudah diuji: HUD benar, overlay hitam berkurang; adegan 3D masih terpotong diagonal dan tertarik. DUGAAN: pass layar penuh
  (baca render target 640x480) salah titik/UV. Ditambah log `quad:`; tunggu log dari HP.
- 2026-12-22 (0.1.5): tampilan balapan rusak (v0.1.4). TERUKUR (hud_diag): k=0.800 aktif, m selalu 0. DUGAAN: squeeze itu merusak adegan 3D dan pass layar penuh.
  Belum diuji. Bila adegan terbalik di atas masih ada, periksa render target (refleksi/env map). Referensi widescreen: NFSU2 `src/game/widescreen.cpp` (skala x matriks proyeksi; alamat harus diukur ulang).
- 2026-12-22 (0.1.4): stack overflow (`crash_..._8165.log`, `..._13764.log`). TERUKUR dari libmain.so: siklus Walk -> ApplyImmediateMethod -> EndPrimitive -> DrawUp
  -> SyncDeferred -> Walk. Walk baru menyetel `g_walk = end` setelah loop, sehingga Walk bersarang membaca ulang Begin..End yang sama. Perbaikan di `src/d3d/d3d8.cpp`. Belum diuji di HP.
- 2026-12-22 (0.1.3): BELUM diperbaiki: `crash_2026-12-22_05-57-10_8165.log` (v0.1.2, SIGSEGV code=2, fault_addr=sp+0x20, uptime 67 s, thread guest 14).
  Dugaan: stack overflow akibat rekursi 4 fungsi host (frame berulang +0x732d8c, +0x733fd4, +0x7338e4, +0x733518). Nama fungsi butuh APK/libmain.so build itu.
- 2026-12-22 (0.1.2): crash yang sama muncul lagi di jalur SetTile lain.
  Log: `crash_2026-12-22_05-07-54_21548.log`: SIGSEGV code=2, fault_addr=0x100003214, uptime 6 s, frames=2 (lebih jauh dari sebelumnya: 0.1.1 sudah lolos 0x3568C5).
  TERUKUR di `default.xbe`: alamat kembali 0x3566F3 di stack = `call 0x356982` (0x3566EE) di dalam `0x3566DA`; `0x3566DA` = implementasi SetTile asli
  (`push ebp; sub esp,0x20`, eax = indeks tile, [ebp+8] = miniport, `ret 0x1c`, mengembalikan eax=1, menulis `[esi+0x100200..]`, `[esi+0x400904..]`, `[esi+0x400750]`
  dan menunggu FIFO). Pemanggil tunggal: 0x34E159 di dalam `0x34E0E0` (D3DDevice_SetTile versi LTCG: eax = indeks, ecx = struktur tile; mencatat tabel bayangan di
  `[pDevice(0x35FB48) + indeks*24 + 0x1AC0]`, lalu memanggil 0x3566DA, atau 0x3568C5 bila penunjuk tile NULL). Game memanggil 0x34E0E0 di 0x3D608 (alamat kembali 0x3D60D di stack).
  Perbaikan: `sub_003566DA` ditambahkan di `src/game/gpu_tile.cpp` (eax=1, buang 7 argumen). Belum diuji di HP.
  Alamat 0x35F190, 0x35F2C8, 0x360AAE, 0x12C000 di stack: 0x35F190/0x35F2C8/0x360AAE ada di bss D3D atau XGRPH (data), bukan alamat kembali (tebakan; belum diukur satu per satu).
  Pola yang sama (fault_addr 0x1000032xx atau 0x10004xxxxx dari `[reg+offset]` GPU dengan basis NULL) masih mungkin muncul dari 0x3571B4 dan 0x356573 (belum terbukti terjangkau).
- 2026-12-22 (Tahap 2, 0.1.1): crash SIGSEGV di boot.
  Log: `crash_2026-12-22_02-18-46_32018.log` (Pixel 7a, Android 17, v0.1.0): signal 11 code=2, fault_addr=0x100003214, thread guest 14, uptime 4 s,
  `hud_diag.log` berhenti di `frame=0 draws:` (belum ada gambar). Basis memori guest 0x100000000 (`sdk/runtime/kernel/memory.cpp`), jadi alamat guest 0x3214,
  di bawah image base 0x10000 (PROT_NONE).
  TERUKUR di `default.xbe` (SHA-1 2b25b18c...): 0x3568DB di stack adalah alamat kembali dari `call 0x356982` di dalam `0x3568C5` (push ebp... ret 0x8).
  `0x3568C5` mengambil `edi = [ebp+8]` (miniport), `esi = [edi]` (basis register GPU), lalu menulis register tile (`[esi+0x400750]`, `[esi+0x100300+i*4]`,
  `[esi+0x400980+i*4]`) dan menunggu FIFO lewat `0x356982` yang menguji `[esi+0x3214]` bit 0x10. `esi` = 0 di host: `Direct3D_CreateDevice` mengosongkan CDevice
  dan tidak ada GPU. Pemanggil: 0x356560 (loop 8 tile di init device) dan 0x3d59a (fungsi 0x3d501: alokasi contiguous, `XGSetTextureHeader`-like 0x360A7F,
  SetTile; miniport = pDevice(0x35FB48) + 0x1C28). Alamat di stack 0x35D6D0 dan 0x35F2C8 ada di bss section D3D (data, bukan alamat kembali): daftar
  "code addresses" di crash log hanya penyaring rentang (`native/crashlog.cpp:293`), jangan dibaca sebagai call chain.
  Perbaikan: `src/game/gpu_tile.cpp` mengganti `sub_003568C5` dengan fungsi host (eax=1, buang 2 argumen). Tidak diuji (tidak ada NDK di sandbox); g++ -fsyntax-only lolos.
  DUGAAN/belum diverifikasi: ada pembaca register GPU langsung lain di library D3D yang bisa crash berikutnya dengan pola fault_addr 0x1000032xx/0x10004xxxxx
  (terlihat di 0x356573, 0x3571B4, 0x3571EA, 0x3571F3, 0x356985 dan 0x3570C0 dengan `[reg+0x3214]`, `[reg+0x400100]`, `[reg+0x100]`); belum ketahuan mana yang terjangkau.
  Bila ada crash baru dengan pola itu, ukur fungsinya dengan cara yang sama (alamat kembali di stack, lalu `objdump` section D3D).
  `t:\$u\contentmeta.xbx -> MISSING` di hud_diag: DUGAAN tidak berhubungan dengan crash ini.
  Belum ada: crash_*_28975.log (SIGABRT 02:02:39, diperkirakan CreateDevice yang sudah ditangani ensure_symbols di Tahap 2).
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
