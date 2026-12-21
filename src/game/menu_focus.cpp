// FIFA Street 2, tahap 1: baca sorotan menu.
// Kode game lain dibuang; fungsi kosong supaya pemanggilnya tetap bisa dikompilasi.
#include "common/options.h"

namespace game {
bool MenuNavBegin(int, int) { return false; }
void MenuNavCancel() {}
NavStep MenuNavStep() { return NavStep::Fail; }
int MenuRowMeasured() { return -1; }
bool MenuScreenProbe(std::string&, int&, int&) { return false; }
}  // namespace game
