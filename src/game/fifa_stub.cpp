// FIFA Street 2 (Xbox), tahap 1.
// Semua tambalan khusus game lain (hook di alamat game itu, menu OPTIONS, replay, mode sinematik,
// mod mobil, texture pack, cheat) dimatikan. Yang tersisa hanya antarmuka kosong supaya bagian umum port ini
// (renderer Vulkan, audio, kontrol sentuh, panel pengaturan) tetap bisa dikompilasi dan dijalankan.
// Hook khusus FIFA Street 2 ditambahkan di file lain di folder ini (lihat sdk/templates/game/src/game/hooks.cpp).
#include "common/fe_mouse.h"
#include "common/game_font.h"
#include "common/hud_layout.h"
#include "common/options.h"
#include "common/replay_audio.h"

namespace game {

// bahasa: game FIFA Street 2 (En,Es) mengikuti bahasa konsol, panel hanya Inggris dan Indonesia
bool LanguageAvailable(const std::string& code) { return code == "int" || code == "ind"; }

// tombol dan efek khusus game lain: semuanya mati
// WidenAspect: sekarang di src/game/camera_widen.cpp (devbug35)
// ApplyCheats: sekarang di src/game/unlock_all.cpp (0.2.7)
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

// font dan tata letak HUD milik game lain
void CaptureFont() {}
bool TakeFont(FontImage&) { return false; }
void ApplyHudLayout() {}

}  // namespace game
