// FIFA Street 2, tahap 1: log teks HUD (hook).
// Kode game lain dibuang; fungsi kosong supaya pemanggilnya tetap bisa dikompilasi.
#include <cstdint>
#include "cpu/x86_context.h"

void HudProbeName(X86Context&, uint8_t*) {}
void HudProbeScore(X86Context&, uint8_t*) {}
void HudProbeSetScore(X86Context&, uint8_t*) {}
void HudProbeAfterSetScore(X86Context&, uint8_t*) {}
void HudDrawEntry(X86Context&, uint8_t*) {}
void HudDrawCall(X86Context&, uint8_t*) {}
void HudRenderEntry(X86Context&, uint8_t*) {}
void HudQueueEntry(X86Context&, uint8_t*) {}
void HudBatchReset(X86Context&, uint8_t*) {}
void HudDrainEntry(X86Context&, uint8_t*) {}
void HudLayerBegin(X86Context&, uint8_t*) {}
void HudLayerEnd(X86Context&, uint8_t*) {}
void HudFontDraw(X86Context&, uint8_t*) {}
