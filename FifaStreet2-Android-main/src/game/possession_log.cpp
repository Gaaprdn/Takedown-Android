// FIFA Street 2, tahap 2a: log penguasaan bola dan status jeda.
// Semua pembacaan memori game NBA Street V3 (0x46701C, 0x44CE50, 0x45DC20, 0x17BF10, ...) dibuang: alamat itu tidak berlaku di
// XBE FIFA Street 2. Fungsinya kosong supaya pemanggilnya (native/input.cpp, native/touch.cpp, common/options.h) tetap bisa
// dikompilasi. Diisi lagi di tahap 9 setelah alamat objek pertandingan FIFA Street 2 TERUKUR.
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
bool GamebreakerReady() { return false; }  // 0.2.8: B berapi dan B = Gamebreaker (native/touch.cpp) mati sampai alamat meter FIFA Street 2 TERUKUR (tahap 9)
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
