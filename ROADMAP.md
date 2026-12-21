# Roadmap: port Burnout 3 ke Android (dari basis project FIFA Street 2)

XBE: title 0x4541005B, XDK 5849, SHA-1 `2b25b18c759f72386917b711291cf2fb79da5d5c`
Aturan: kerjakan satu tahap per sesi. Alamat FIFA/NBA tidak berlaku; setiap alamat diukur ulang di XBE Burnout 3.

## Tahap 0: Salinan project (dikerjakan 2026-12-21, versi 0.1.0)
- [x] Salin project ke repo baru (FIFA tetap utuh)
- [x] Ganti nama app, package (`Recomp.PrdnID.Burnout3`), ikon, nama log, nama zip (`burnout3.zip`). Ikon dan latar layar awal/dialog adalah PLACEHOLDER buatan sendiri (bukan artwork game); ganti dengan gambar pengguna bila ada
- [~] Ganti SHA-1 XBE di workflow, buat ulang `default.xbe.enc` dan secret `XBE_KEY`: SHA-1 dan `.enc` baru selesai (dekripsi diuji, SHA-1 cocok); secret `XBE_KEY` harus diisi pengguna di repo baru (nilainya di `XBE_KEY.txt`, tidak ikut zip)
- [x] Kosongkan `tools/game_hooks.toml`, keluarkan `src/game/*` khusus FIFA dari build (`camera_widen.cpp` dihapus, `match_state.cpp` dan `fifa_stub.cpp` ditulis ulang netral; `ensure_symbols.py` OVERRIDES dikosongkan)
- [~] Sesuaikan importer ISO untuk disc Burnout 3: pemeriksaan "xbe lepas + folder DATA" diganti "xbe lepas + folder apa pun"; importer `.iso` sendiri sudah generik. Tata letak disc Burnout 3 BELUM terukur (belum ada ISO), diperketat di Tahap 1/2

Selesai jika: tidak ada lagi alamat atau identitas FIFA yang dipakai build. Hasil: lihat `CATATAN_BUG.md` (daftar sisa yang sengaja ditunda ke Tahap 3/7/8).

## Tahap 1: Simbol dan rekompilasi
- [x] Jalankan `xbe_symbols`, catat fungsi yang tidak ketemu (21 Des 2026, CI; daftar `missing` ada di log, dicek di Tahap 2)
- [~] Isi `[abi]` 7 fungsi D3D (`tools/set_abi.py`, urutan argumen dibuktikan dari disassembly; lolos rekompilasi dan kompilasi di CI)
- [x] Jalankan `xbe_recomp` sampai tanpa error (21 Des 2026, CI)
- [x] APK berhasil dibuat di GitHub Actions (22 Des 2026)

Selesai jika: APK jadi.

## Tahap 2: Boot
- [~] Perbaiki crash awal dari `crash.log`: abort di `CreateDevice` karena alamat data D3D tidak ketemu; diisi lewat `ensure_symbols.py` (belum diuji di HP)
- [~] Crash SIGSEGV 0x3214 di SetTile internal (0x3568C5) diganti fungsi host di `src/game/gpu_tile.cpp` (0.1.1, belum diuji di HP)
- [ ] Baca file disc, buat dan muat save

Selesai jika: sampai ke menu utama.

## Tahap 3: Widescreen 16:9 bawaan game
Burnout 3 mendukung 16:9 di Xbox asli, jadi mulai dari mode itu.
- [ ] Pastikan game membaca flag widescreen dari sistem (SDK sudah melaporkannya untuk layar 3:2 atau lebih lebar)
- [ ] Tampilkan 16:9 dengan bar hitam di kiri-kanan, tanpa gambar gepeng

Selesai jika: lingkaran di HUD tetap bulat, di menu maupun balapan.

## Tahap 4: Grafis dan balapan
- [ ] Mobil, jalan, langit, bayangan, partikel, motion blur
- [ ] Kamera crash dan Takedown
- [ ] Tidak crash selama satu balapan penuh

## Tahap 5: Fix widescreen layar penuh (18:9, 20:9)
Layar 20:9 yang diisi gambar 16:9 melebar 1,25x. Perbaikannya menambah sudut pandang samping (Hor+), bukan menarik gambar.
- [ ] Cari fungsi pengatur kamera RenderWare (`RwCameraSetViewWindow`) di XBE
- [ ] Lebar pandangan dikali (aspek layar / (16/9)), tinggi tetap
- [ ] Cek objek yang hilang/muncul mendadak di tepi layar (culling)
- [ ] HUD: ukuran tetap proporsional, elemen menempel ke tepi aman (hindari notch)
- [ ] Efek layar penuh (blur, fade, flash) menutup seluruh layar
- [ ] Menu dan video tetap 16:9 di tengah
- [ ] Cek kaca spion dan split screen
- [ ] Opsi di pengaturan: 4:3, 16:9, 18:9, penuh

Selesai jika: di 20:9 mobil tidak gepeng, HUD tidak terpotong, tepi layar tidak kosong.

## Tahap 6: Audio dan video
- [ ] Musik, efek suara, suara DJ
- [ ] Video XMV (belum ada penanganan khusus; jika gagal, buat bisa dilewati)

## Tahap 7: Kontrol
- [ ] Tata letak sentuh balapan: setir, gas, rem, boost, kamera belakang
- [ ] Gamepad, gyro, getar

## Tahap 8: Performa dan rilis
- [ ] Ukur FPS dan panas, perbaiki bagian terberat
- [ ] Uji di beberapa HP, tulis CHANGELOG

Di luar cakupan: main online (Xbox Live).
