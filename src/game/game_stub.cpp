// Burnout 3, Tahap 0.
// Semua tambalan khusus game lain (hook di alamat game itu, menu OPTIONS, replay, mode sinematik,
// mod mobil, texture pack, cheat, pelebaran kamera) dibuang. Yang tersisa hanya antarmuka kosong supaya bagian umum port ini
// (renderer Vulkan, audio, kontrol sentuh, panel pengaturan) tetap bisa dikompilasi dan dijalankan.
// Hook khusus Burnout 3 ditambahkan di file lain di folder ini, hanya dengan alamat yang TERUKUR di XBE Burnout 3
// (lihat sdk/templates/game/src/game/hooks.cpp).
#include "common/fe_mouse.h"
#include "common/game_font.h"
#include "common/hud_layout.h"
#include "common/options.h"
#include "common/replay_audio.h"

namespace game {

// bahasa: game mengikuti bahasa konsol (bahasa yang didukung Burnout 3 belum diukur, Tahap 2), panel hanya Inggris dan Indonesia
bool LanguageAvailable(const std::string& code) { return code == "int" || code == "ind"; }

// tombol dan efek khusus game lain: semuanya mati
// ApplyCheats: src/game/unlock_all.cpp (stub)
// WidenAspect: stub di bawah; versi Burnout 3 (kamera Hor+) dikerjakan di Tahap 5 dengan alamat terukur
bool Racing() { return false; }
void ResetCarFrame(X86Context&) {}
void DragShiftFrame(X86Context&) {}
void MusicFrame(X86Context&) {}
void ModCarsFrame(X86Context&) {}
uint32_t ModCarTexture(X86Context&, uint32_t) { return 0; }

// mode sinematik dan replay game lain
void CinematicRequest(bool) {}
bool CinematicActive() { return false; }
bool CinematicClean() { return false; }
bool CinematicPad(int, const input::Pad&) { return false; }
void DrawCinematicHud() {}
bool CinematicMenuHit(float, float) { return false; }
void ReplayRequest(bool) {}
bool ReplayActive() { return false; }
void ReplayFrame(X86Context&) {}
bool ReplayPad(int, const input::Pad&) { return false; }
void DrawReplayHud() {}
bool ReplayMenuHit(float, float) { return false; }
bool ReplayStreaming() { return false; }
void ReplayRaceRestarted() {}
void ReplayAudio(float*, uint32_t) {}

// menu depan game lain (FEng) lewat sentuhan, dan menu OPTIONS-nya
bool OptionsMenuPad(int, const input::Pad&) { return false; }
void OptionsBindingFrame(X86Context&) {}
void FeFrame() {}
bool FeMenuShown() { return false; }
bool FeMouseDown() { return false; }
bool FeFinger(float&, float&) { return false; }
FePrompts CurrentFePrompts() { return {}; }
void FeTouch(bool, float, float) {}
bool FeTakeAccept() { return false; }

void WidenAspect() {}

// font dan tata letak HUD milik game lain
void CaptureFont() {}
bool TakeFont(FontImage&) { return false; }
void ApplyHudLayout() {}

}  // namespace game
