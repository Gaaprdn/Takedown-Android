#pragma once
// 0.2.0.devbug (permintaan pengguna 2026-12-12): log diagnosis HUD pertandingan yang hilang (teks/angka tidak tergambar).
// Ini SATU-SATUNYA log yang aktif (log.h lain tetap mati sejak 0.6.47). File: PrdnID/Burnout3/logs/hud_diag.log,
// dibuat ulang tiap game dibuka, maksimal 8 MB, digabung per 2 detik supaya kecil. Lihat CATATAN_BUG.md, bug #19.
#include <cstdint>

namespace hudlog {

// GENERAL > HUD LOG (game::Opt().hud_log, default off). Off, every function below returns at once and no file is made;
// turned off mid-run, the file is closed and the next time it is turned on the log starts over.
bool On();

// [rev log-lengkap-13] On() and the game's REPLAY hud module is up (game::ReplayHudUp, DUGAAN: detection not yet tested on a phone;
// the log writes `replay -> ON/OFF at clock ...` so it can be checked). Replay-only detail (icons, text) is dumped while true.
bool Replay();

// satu baris langsung (jarang: kejadian)
void Line(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
// teks panjang apa adanya (source shader, dump tekstur)
void Block(const char* text);
// baris yang sama persis hanya ditulis sekali
void Once(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// tanda tangan sebuah draw (tekstur, blend, tes alpha, topologi...). Find: -1 bila belum pernah terlihat.
// Add menulis baris "S<id>: teks" sekali. Hit menghitung hasil draw itu (alasan dibuang, atau "ok").
int Find(uint64_t hash);
int Add(uint64_t hash, const char* text);
void Hit(int sig, const char* reason);
bool NeedSample(int sig);
bool Budget(uint64_t key, int max);  // true as long as key was asked for at most max times (batas baris per tekstur)  // 3 draw pertama tiap tanda tangan diberi contoh vertex dan viewport

// [rev log-lengkap-2] penghitung per jendela 2 detik, ditulis sebagai satu baris "sum:" (kunci paling banyak 15 huruf).
// Tanpa HUD LOG tidak melakukan apa-apa.
void Count(const char* key, uint32_t n = 1);

// dipanggil tiap present; menulis ringkasan tiap 2 detik dan mengosongkan buffer ke file
void Tick(uint64_t frame);

// [rev log-lengkap-11] draws the title issues (D3D layer, guest thread), numbered from 0. Used by the hooks around the
// text-queue drain to tell how many draws a layer produced. GuestDrawAt: prim and vertex/index count of draw #seq
// (valid only for the last 1024 draws).
uint64_t GuestDrawSeq();

// [rev log-lengkap-15] true between the game's HudLayerBegin (0x13A000) and HudLayerEnd (0x13A0B0) hooks (guest thread). The D3D layer
// (src/d3d/d3d8.cpp) logs the texture of every draw issued while it is true, once per distinct texture.
bool LayerActive();
void SetLayerActive(bool on);
void GuestDrawAt(uint64_t seq, uint32_t* prim, uint32_t* count);

}  // namespace hudlog
