// Burnout 3, stub (Tahap 0): kode port game lain dibuang, fungsi kosong supaya pemanggilnya tetap bisa dikompilasi.
#include "common/options.h"

namespace game {
void FeProbeTick() {}
int FePromptTap(float, float) { return -1; }
bool FeBarHideMenu() { return false; }
float FeBarASlot() { return -1.0f; }
bool FeBarHasA() { return false; }
bool FeRowTapBegin(float, float) { return false; }
int FeRowTapBurst(int, int) { return 0; }
NavStep FeRowTapStep() { return NavStep::Fail; }
void FeRowTapAfter(int& dpad, int& count) { dpad = -1; count = 0; }
void FeMapAuto() {}
void FeTapNote(const char*) {}
void FeTapLog(float, float) {}
bool FeScreenTap(float, float, FeTapAct&) { return false; }
}  // namespace game
