// Burnout 3, stub (Tahap 0): deteksi balapan belum ada.
// Port sebelumnya mendeteksi pertandingan lewat nama file disc game lain (hook NoteFileOpen); itu dibuang karena nama file
// Burnout 3 belum diukur. Tanpa NoteFileOpen, SDK (weak) tidak memanggil apa pun. Diisi lagi di Tahap 3/4 bila perlu
// (cara yang dipakai harus TERUKUR di disc/XBE Burnout 3, jangan disalin dari game lain).
#include "common/options.h"

namespace game {
void NoteMatchLive(bool) {}

bool InMatchFile() { return false; }

bool InMatch() { return false; }

// trik render turunan game lain (potong render target sekunder, refleksi kubus, tabel FX, HudPhase): mati sampai diukur di Burnout 3.
bool MatchRenderTweaks() { return false; }
}  // namespace game
