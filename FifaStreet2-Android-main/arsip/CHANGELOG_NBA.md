## 0.1.18 (Beta, belum dirilis)

- Perampingan: 11 gambar sentuh yang tidak dipakai (xc_back, xc_start, xc_logo, xc_lt, xc_rt, xc_black, xc_white, xc_ls_ring, xc_ls_knob, xc_rs_ring, xc_rs_knob) dibuang dari aset APK. Tidak ada perubahan perilaku.

## 0.1.17 (Beta, belum dirilis)

- Koreksi: ikon dan tombol tampilan match (stik, Turbo, Block, Steal, Switch, dll.) muncul di menu dan layar lain di luar pertandingan. Kini tampilan match hanya dipakai saat pertandingan benar-benar berjalan (status pertandingan di game terbaca), bukan hanya karena file pertandingan pernah dibuka.
- Pilihan MATCH LAYOUT ON dibuang (memaksa tampilan match di semua layar); hanya AUTO dan OFF. Pilihan tersimpan ON dibaca sebagai AUTO.
- hud_diag.log mencatat baris `match:` setiap InMatch() berubah (untuk diagnosis).

## 0.1.16 (Beta, belum dirilis)

- COLOR STYLE tinggal empat pilihan: ORIGINAL, REALISTIC, MODERN, VIVID. SMOOTH, FILM, dan COLORFUL dihapus. VIVID baru: MODERN dengan saturasi dan vibrance lebih tinggi. Pilihan lama SMOOTH, FILM, atau COLORFUL yang tersimpan dibaca sebagai ORIGINAL; REALISTIC dan MODERN tetap sama.

## 0.1.15 (Beta, belum dirilis)

- Baris BRIGHTNESS dihapus dari menu GRAPHICS (halaman biasa dan CUSTOM). COLOR STYLE tidak berubah. Nilai "brightness" lama di nbastreetv3.toml diabaikan.

## 0.1.14 (Beta, belum dirilis)

- Koreksi: menu pause masih menampilkan kontrol match (stik, Turbo, Block, Steal, Switch). Menu pause kini dikenali dari adegan menu game (Sub/Menu) sehingga memakai D-pad dan A B X Y menu.

## 0.1.13 (Beta, belum dirilis)

- Koreksi: di layar tanpa adegan khusus di luar match (mis. logo NBA) D-pad dan A B X Y muncul di tempat layout bawaan yang tidak bisa diatur di mana pun. Kini semua layar di luar match memakai tempat menu yang diatur di Edit Layout halaman D-PAD.

## 0.1.12 (Beta, belum dirilis)

- Koreksi 0.1.11: D-pad grafiti lama dan A B X Y berwarna masih tampil di layar logo dan layar lain di luar match. Kini D-pad dan A B X Y memakai gambar Xbox Classic di semua layar di luar match (logo, menu, submenu, pause, Edit Layout). Gerigi, START, SELECT tetap white line. Match tetap white line attack/defense.

## 0.1.11 (Beta, belum dirilis)

- Tema WHITE LINE kini punya 3 jenis gambar: match attack, match defense, dan menu. Gambar menu = Xbox Classic (D-pad utuh dan A B X Y) di menu, submenu, dan pause. Gerigi, START, SELECT tetap white line. CUSTOM tetap memakai gambar pengguna.

## 0.1.10 (Beta, belum dirilis)

- Tema XBOX CLASSIC dihapus. Pilihan tema tinggal WHITE LINE (yang dipakai sekarang) dan CUSTOM; START, BACK, dan gerigi memakai skin white line. Pilihan tersimpan lama "xbox_classic" dibaca sebagai WHITE LINE.
- Menu pause dan semua submenunya (Controller Layout, Options, dst.) kini memakai tampilan menu: D-pad dan A B X Y, bukan kontrol match.
- Edit Layout, halaman D-PAD: mengatur posisi dan ukuran D-pad serta A B X Y yang tampil di menu dan pause.

## 0.1.9 (Beta, belum dirilis)

- Koreksi 0.1.8: skin XBOX CLASSIC dan tombol bawaan (D-pad, A X Y B, START, BACK, logo Xbox) hanya berlaku di luar match: menu, pause, submenu, dll. Saat match, tata letak dan skin match yang lama dipakai lagi (stik kiri, stik SKILL, A B X Y busur, turbo, START, BACK, gerigi; tanpa D-pad).
- Tata letak match tersimpan di HP direset sekali ke bawaan lama yang dipulihkan.

## 0.1.8 (Beta, belum dirilis)

- Skin baru XBOX CLASSIC (dari gambar pengguna) jadi tema bawaan untuk semua tombol sentuh: A, B, X, Y, WHITE, BLACK, BACK, START, D-pad utuh, stik kiri dan kanan, LT, RT, dan logo Xbox sebagai tombol pengaturan (roda gigi). Baris THEME punya pilihan XBOX CLASSIC / WHITE LINE / CUSTOM; tata letak lama yang menyimpan WHITE LINE pindah ke XBOX CLASSIC sekali.
- Bawaan yang tampil hanya D-pad, A X Y B, START dan BACK (di match dan di menu), ditambah logo Xbox. LT, RT, BLACK, WHITE dan kedua stik tersembunyi; Edit Layout menampilkan semuanya (pilih tombol lalu HIDE/SHOW, seret, atau + / -). Tata letak match yang tersimpan sebelum ini diganti satu kali oleh bawaan baru.
- Turbo (LT) di match memakai garis LT yang berubah kuning lalu merah menurut tingkatnya.

## 0.1.7 (Beta, belum dirilis)

- Di luar match tombol sentuh disederhanakan: hanya D-pad dan A B X Y dengan skin white line yang sama dengan tombol match (plus roda gigi pengaturan). START, SELECT, dan tombol besar A Select tidak tampil di luar match.

## 0.1.6 (Beta, belum dirilis)

- Tombol serang/bertahan tidak lagi terbalik: penentu utama kini rumus game sendiri (tim pemegang bola != tabel[slot], 0x17BF10) dengan tabel kontroler 0x45DC20, bukan nomor pemain / 3.

## 0.1.5 (Beta, belum dirilis)

- Tombol serang/bertahan: pemain pengguna kini dibaca dari tabel penetapan kontroler yang dipakai game sendiri (singleton 0x45DC20), bukan daftar kontroler online yang kosong saat offline (penyebab `pemainku=-1`, `manusia=0/0`). Baris log `bola: v5` menambah `sumber=`, `hum=`, `kontroler=`, `sisitabel=`, `game2=`.

## 0.1.4 (Beta, belum dirilis)

- Scoreboard/HUD pertandingan tetap 4:3 saat gambar diregangkan ke layar penuh: pemampatan HUD (HudSqueeze) kini juga menjangkau HUD yang digambar dengan proyeksi ortografis fixed-function (sebelumnya hanya program vertex dan XYZRHW). Bentuk HUD bisa disetel lewat `hud_aspect` di layout.toml (bawaan 1.3333 = 4:3).
- Baris log `hudk:` menampilkan `hud=` (bentuk HUD yang dipakai).

## 0.1.3 (Beta, belum dirilis)

- Tim pengguna dipelajari otomatis dari tombol A (umpan ke rekan), tanpa mengedit layout.toml; `my_team` hanya cadangan sebelum cukup data.

## 0.1.2 (Beta)

- Tombol match berganti otomatis: tim pengguna memegang bola (Pass) = tombol menyerang, lawan memegang bola (Switch) = tombol bertahan. Dibaca dari pemegang bola (nomor 0-2 tim 0, 3-5 tim 1); tim pengguna dianggap tim 0, ubah `my_team = 1` di layout.toml bila terbalik.

## 0.1.1 (Beta)

- 0.1.0 (Beta): proyek awal NBA Street V3, turunan dari basis port FIFA Street 2. Belum dikompilasi dan belum diuji.
- Panel TOUCH CONTROLS: baris CONTROL TYPE dihapus (selalu MODERN); baris pertama diturunkan agar tidak menempel pada tab.
- Tema LIQUID ORANGE dihapus (sisa WHITE LINE dan CUSTOM).
- Menu: D-pad dan A, B, X, Y skin white line tampil di menu depan dan submenu.
- START selalu di samping gerigi (ikon menu Xbox di luar match, bola pause di match); tombol lingkaran SELECT baru di sampingnya.
- Chip versi di panel menampilkan "v0.1.0 (Beta)".
