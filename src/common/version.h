#pragma once
// Satu-satunya sumber nomor versi (dibaca juga oleh app/build.gradle dan workflow lewat baris APP_VERSION di bawah).
// Aturan: mulai 0.1.0 (Beta); SETIAP update berikutnya menaikkan versi (0.1.1, 0.1.2, ...); update besar naik minor (0.2.0).
// Setiap kenaikan ditulis di CHANGELOG.md. Riwayat versi project FIFA Street 2 (basis project ini) ada di arsip/CHANGELOG_FIFA_STREET2.md.
#define APP_VERSION "0.1.10"
// Label tahap di chip versi panel pengaturan ("v0.1.0 (Beta)"); kosongkan ("") saat rilis stabil.
#define APP_VERSION_STAGE "Beta"
// Nama di bawah dipakai UI (menu.cpp, main.cpp) dan baris pertama semua log; isinya sama dengan nomor versi di atas.
#define APP_VERSION_FULL APP_VERSION
