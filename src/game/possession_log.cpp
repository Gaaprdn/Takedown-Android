// Burnout 3, stub (Tahap 0): kode port game lain dibuang, fungsi kosong supaya pemanggilnya tetap bisa dikompilasi.
// Semua pembacaan memori game lain dibuang (alamat game lain tidak berlaku di XBE Burnout 3). Fungsinya kosong supaya
// pemanggilnya (native/input.cpp, native/touch.cpp, common/options.h) tetap bisa dikompilasi.

#include <cstdint>

#include "cpu/x86_context.h"
#include "host.h"

namespace game {
bool ReplayHudUp() { return false; }
void SilentMeansAttack(int64_t) {}
bool PlayActive() { return true; }
bool HighlightUp(int64_t) { return false; }
void PauseOff(const char*) {}
bool MatchPaused() { return false; }  // tahap 9
bool GamebreakerReady() { return false; }  // 0.2.8: B berapi dan B = Gamebreaker (native/touch.cpp) mati (stub)
void PauseNoteStart() {}
void PauseObservePad(bool, bool, bool, bool) {}
int PauseDepth() { return 0; }
void ResetPossessionRole() {}
void PollPossession() {}              // tahap 9
void NotePadA(bool) {}
}  // namespace game

void PossMoveA(X86Context&, uint8_t*) {}
void PossJuggle(X86Context&, uint8_t*) {}
void PossHudUpdate(X86Context&, uint8_t*) {}
