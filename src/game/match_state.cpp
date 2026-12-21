// FIFA Street 2, 0.2.9: deteksi pertandingan lewat nama file yang dibuka game (cara FIFA Street pertama, tahap 7a versi file).
// Game pertama TERUKUR (hud_diag.log 0.1.38, satu sesi): mulai = D:\DATA\frontend\ingame.big dibuka (tidak dibaca sebelum itu),
// selesai = frontend dimuat ulang (preloadz.big, feman.big). Untuk FIFA Street 2 nama file yang sama ada di disc (isi_disc.txt):
// data/hud/ingame.big, data/hud/feman.big, data/preloadz.big, jadi dipakai folder baru (data/hud). Nama dicocokkan dari ekor jalur.
// DUGAAN/BELUM DIVERIFIKASI di FIFA Street 2: apakah ingame.big baru dibuka saat pertandingan dimuat (bukan di boot atau menu), dan
// apakah feman.big/preloadz.big dibuka saat kembali ke menu. Cek gpu_diag.log (kolom m=1 di pertandingan, m=0 di menu); hud_diag.log
// (baris "match:" beserta nama file) hanya ada bila HUD LOG menyala, yang bawaannya mati.
// Batasan sama dengan game pertama: flag menyala sejak LOADING pertandingan dan tetap menyala di menu jeda (jeda belum dideteksi).
// Pelajaran NBA (ROADMAP): nama file tidak selalu andal; bila log menunjukkan flag salah, ganti ke status di memori game (tahap 9).
#include <atomic>
#include <cctype>
#include <cstdint>
#include <string>

#include "common/hudlog.h"

namespace kernel {
namespace {
std::atomic<bool> g_in_match_file{false};

bool EndsWith(const std::string& s, const char* tail) {
    const size_t n = std::char_traits<char>::length(tail);
    return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
}
}  // namespace

bool MatchFlag() { return g_in_match_file.load(); }

// dipanggil SDK pada tiap file yang dibuka game (weak, sdk/runtime/kernel/files.cpp), thread mana pun
void NoteFileOpen(const std::string& raw) {
    std::string n = raw;
    for (char& c : n) c = c == '/' ? '\\' : char(std::toupper(static_cast<unsigned char>(c)));
    bool next = g_in_match_file.load();
    if (EndsWith(n, "\\HUD\\INGAME.BIG")) next = true;
    else if (EndsWith(n, "\\PRELOADZ.BIG") || EndsWith(n, "\\HUD\\FEMAN.BIG")) next = false;
    if (next != g_in_match_file.exchange(next)) hudlog::Line("match: %d (%s)", next ? 1 : 0, raw.c_str());
}
}  // namespace kernel

namespace kernel { bool MatchFlag(); }

namespace game {
void NoteMatchLive(bool) {}

bool InMatchFile() { return kernel::MatchFlag(); }

bool InMatch() { return kernel::MatchFlag(); }

// trik render turunan NBA (potong render target sekunder, refleksi kubus, tabel FX, HudPhase) belum diverifikasi untuk FIFA Street 2:
// tetap mati supaya menyalakan InMatch() tidak mengubah gambar 3D. Pemampatan HUD tidak lewat sini lagi (touch::HudSqueeze).
bool MatchRenderTweaks() { return false; }
}  // namespace game
