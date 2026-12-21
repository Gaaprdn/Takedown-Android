#pragma once
// 0.2.0.devbug (permintaan pengguna 2026-12-12): crash.log, SELALU aktif (tanpa saklar), untuk melacak force close.
// File: PrdnID/Burnout3/logs/crash.log (cadangan: folder app-specific external storage), ditambah di akhir, lebih dari
// 512 KB dipindah ke crash_old.log. Sisi Java: app/.../CrashLog.java (exception Java, alasan proses dimatikan Android,
// siklus hidup). Sisi native (file ini): sinyal fatal (SEGV, BUS, ILL, FPE, ABRT, SYS), macet tanpa frame 10 detik.
#include <cstdint>

namespace crashlog {

// sekali, di awal main() setelah SDL_Init. header: satu baris versi/perangkat; presents: penghitung frame (boleh null)
void Install(const char* header, uint32_t (*presents)());
// satu baris berstempel waktu (bukan dari penangan sinyal)
void Line(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
// tiap thread tamu: id dan kandidat alamat kembali di tumpukan tamu (alamat kode tamu: sub_XXXXXXXX memuatnya)
void GuestThreads();

}  // namespace crashlog
