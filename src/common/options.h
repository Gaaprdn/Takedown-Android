#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <iterator>
#include <map>
#include <string>

struct X86Context;
namespace input {
struct Pad;
}

// the game's own settings, in the settings file through app::kGame.options
namespace game {

// the languages, saved by these codes: English, French, German, Italian, Spanish, Indonesian. Indonesian is the
// recomp's own text only: the game files have none, so the game itself stays in English
inline constexpr const char* kLanguages[] = {"int", "fra", "deu", "ita", "esp", "ind"};
inline bool KnownLanguage(const std::string& code) {
    return std::find(std::begin(kLanguages), std::end(kLanguages), code) != std::end(kLanguages);
}

// GRAPHICS QUALITY: what the renderer leaves out or adds. LOW: the glow (bloom) and the shadows dropped, the nearest
// textures' two sharpest sizes skipped, no anisotropic filtering. MEDIUM: one size skipped, anisotropic filtering at
// most 4x. FULL: the game as it draws itself (the Xbox's look, the default). HIGH: FULL plus anisotropic filtering of at
// least 8x. ULTRA: HIGH at 16x plus FXAA. None of them touches the resolution (RESOLUTION alone does).
// The numbers are what the settings file saves: FULL stays 2, so older files keep their meaning; the menu's order is
// LOW, MEDIUM, FULL, HIGH, ULTRA
// 0.2.6: MAX (5, after ULTRA so saved numbers keep their meaning) = ULTRA plus the game's non-frame-shaped targets (shadow maps and
// reflections, if the shadows are such targets) drawn at the full RESOLUTION. Every other level draws them two RESOLUTION steps lower
// (SecondaryLines): 4K -> 1080, 1440 -> 720, 1080 -> 540, 720 -> 480
// 0.2.9: CUSTOM (6, after MAX) takes every effect from the gfx_* fields of Options (the menu shows them under GRAPHICS QUALITY); the
// menu lists the levels LOW, MEDIUM, HIGH, ULTRA, MAX, ORIGINAL, CUSTOM (the numbers saved are as before)
inline constexpr uint32_t kQualityLow = 0, kQualityMedium = 1, kQualityFull = 2, kQualityHigh = 3, kQualityUltra = 4, kQualityMax = 5, kQualityCustom = 6;

struct Options {
    // FPS OVERLAY (settings, GRAPHICS; 0.2.0.devbug18, OFF added in devbug20): 0 STREET2 plate (the picture panel, the old FPS COUNTER),
    // 1 SIMPLE (one line at top centre: *60 - Cpu 70% - Gpu 70% - 47deg, the numbers coloured), 2 OFF (the default, as the old counter was)
    uint32_t fps_overlay = 2;
    uint32_t aspect_ratio = 133;  // the frame's shape in hundredths (133 is 4:3), 0 the whole screen; common/aspect.h
    // RESOLUTION: one level (kResOriginal ... kResNative), the 3D is drawn at the level's lines (no upscale pass)
    uint32_t res_level = 3;  // kRes720
    uint32_t color_style = 0;  // the picture's colour grading, common/menu.cpp's kColorStyleNames: 0 original, 4 realistic, 5 modern, 6 vivid (1 to 3 dropped)
    uint32_t graphics_quality = kQualityFull;  // kQualityLow ... kQualityUltra; the helpers below
    // 0.2.9: GRAPHICS QUALITY = CUSTOM, each effect on its own (the defaults are ORIGINAL's, the game as it draws itself; stepping
    // into CUSTOM copies the level it came from, SeedCustom)
    bool gfx_bloom = true;           // the glow
    bool gfx_shadows = true;         // the match's shadows (the road's multiply pass and cShadowRender, src/game/fx_cut.cpp)
    bool gfx_reflections = true;     // the car's and the ground's reflections (the secondary targets drawn into, native/vulkan.cpp)
    bool gfx_waterdrops = true;      // the water drops on the screen (cWaterDropManager, src/game/fx_cut.cpp)
    bool gfx_fxaa = false;           // the edge smoothing over the finished frame
    bool gfx_secondary_full = false; // shadow maps and reflections at the frame's scale (false: two RESOLUTION steps lower)
    bool gfx_tex_full = false;       // DXT1 textures kept at 32 bit (false: packed to 16 bit on a GPU without DXT)
    uint32_t gfx_tex_detail = 0;     // textures' sharpest sizes left out: 0 none, 1 one, 2 two
    uint32_t gfx_aniso = 2;          // 0 off, 1 at most 4x, 2 as the game asks, 3 at least 8x, 4 at least 16x
    bool music_restored = false;  // once: the music switches an earlier build saved at 0 given back, src/game/game.cpp
    // cheats, src/game/game.cpp's ApplyCheats
    bool cheat_nos = false;           // the nitrous never runs out
    bool cheat_speedbreaker = false;  // the speedbreaker never runs out
    bool cheat_cash = false;          // the career's cash kept at kCheatCash
    bool cheat_no_police = false;     // no new cops or pursuits
    bool cheat_unlock_all = false;    // 0.2.7: developer mode only: every venue, kit, player and trick unlocked (src/game/unlock_all.cpp)
    bool cheat_no_traffic = false;    // no traffic cars, src/game/game.cpp
    bool cheat_drag_shift = false;    // the gears shift by themselves in drag races, from the next race
    bool skip_movies = true;          // movie di ovid\ dilaporkan tidak ada (kernel::SkipFile, hudlog.cpp)
    bool gpu_log = false;             // GENERAL > GPU LOG (developer mode only), logs/gpu_diag.log (src/common/gpulog.h)
    bool perf_log = false;            // GENERAL > PERFORMANCE LOG (developer mode only): the perf:/perf2: lines in the log (src/d3d/d3d8.cpp)
    bool hud_skip = false;            // 0.2.6 developer test (not saved): the draws of the HUD layer are not sent to the GPU, to measure what the HUD costs
    bool dev_mode = false;            // 0.2.6: developer mode, switched by 10 taps on "N Yoga P" in CREDITS; shows the DEVELOPER rows in GENERAL
    bool hud_log = true;              // 0.2.0.devbug: GENERAL > HUD LOG, the HUD diagnosis log (src/common/hudlog.h); off, it does nothing
    uint32_t audio_output = 0;  // audio::kOutputAuto, kOutputStereo, kOutputSurround or kOutputMono
    std::string language = "int";  // one of kLanguages
    std::map<std::string, std::string> keys;  // action id to key names, absent is the default
    std::map<std::string, std::string> pad;   // action id to a controller's input, absent is SDL's mapping
};
Options& Opt();
// the developer logs run only while developer mode is on, so a saved flag does nothing once the mode is switched off
inline bool GpuLogOn() { return Opt().dev_mode && Opt().gpu_log; }
inline bool PerfLogOn() { return Opt().dev_mode && Opt().perf_log; }
inline bool HudSkipOn() { return Opt().dev_mode && Opt().hud_skip; }
// each effect as the quality leaves it; native/vulkan.cpp and src/game/fx_cut.cpp ask. 0.2.9: CUSTOM reads the gfx_* fields, a
// preset is as before (the Preset* functions say what a level means; ORIGINAL = 2 is the game as it draws itself)
inline bool CustomQuality() { return Opt().graphics_quality >= kQualityCustom; }
inline bool PresetEffects(uint32_t q) { return q >= kQualityMedium; }  // LOW: no bloom, shadows, reflections or water drops
inline uint32_t PresetTexDetail(uint32_t q) { return q == kQualityLow ? 2 : q == kQualityMedium ? 1 : 0; }
// anisotropic filtering as gfx_aniso numbers it: 0 off (1x), 1 at most 4x, 2 as the game asks, 3 at least 8x, 4 at least 16x
inline uint32_t PresetAniso(uint32_t q) { return q == kQualityLow ? 0 : q == kQualityMedium ? 1 : q == kQualityHigh ? 3 : q >= kQualityUltra ? 4 : 2; }
inline bool PresetFxaa(uint32_t q) { return q >= kQualityUltra; }
inline bool PresetFull(uint32_t q) { return q >= kQualityMax; }  // MAX: secondary targets at the frame's scale, 32 bit textures
inline bool BloomOn() { return CustomQuality() ? Opt().gfx_bloom : PresetEffects(Opt().graphics_quality); }
inline bool ShadowsOn() { return CustomQuality() ? Opt().gfx_shadows : PresetEffects(Opt().graphics_quality); }
inline bool ReflectionsOn() { return CustomQuality() ? Opt().gfx_reflections : PresetEffects(Opt().graphics_quality); }
inline bool WaterDropsOn() { return CustomQuality() ? Opt().gfx_waterdrops : PresetEffects(Opt().graphics_quality); }
// how many of a mipmapped texture's sharpest sizes are never sampled (the sampler's lowest level)
inline uint32_t TextureDetailSkip() { return std::min<uint32_t>(2, CustomQuality() ? Opt().gfx_tex_detail : PresetTexDetail(Opt().graphics_quality)); }
inline uint32_t AnisoMode() { return CustomQuality() ? std::min<uint32_t>(Opt().gfx_aniso, 4) : PresetAniso(Opt().graphics_quality); }
// the most anisotropic filtering a texture gets, 0 as the game asks
inline uint32_t AnisoCap() { const uint32_t m = AnisoMode(); return m == 0 ? 1 : m == 1 ? 4 : 0; }
// the least anisotropic filtering a mipmapped texture gets, 0 for none. 0.2.6: scaled down when the 3D is drawn far above the
// screen's own lines (see SupersampleFactor), where the extra pixels already smooth what 16x would; screen_lines 0 = unknown, no scaling
inline uint32_t SupersampleLines(uint32_t screen_lines);  // defined below TargetLines
inline uint32_t AnisoFloor(uint32_t screen_lines = 0) {
    const uint32_t mode = AnisoMode();
    uint32_t base = mode == 4 ? 16 : mode == 3 ? 8 : 0;
    if (!base || !screen_lines) return base;
    uint32_t ss = SupersampleLines(screen_lines);  // render lines / screen lines in hundredths
    uint32_t cap = ss >= 175 ? 4 : ss >= 130 ? 8 : 16;
    return std::min(base, cap);
}
// the shadow maps and reflections at the frame's scale, and the textures kept at 32 bit (MAX, or CUSTOM's own two switches)
inline bool SecondaryFull() { return CustomQuality() ? Opt().gfx_secondary_full : PresetFull(Opt().graphics_quality); }
inline bool TextureFull() { return CustomQuality() ? Opt().gfx_tex_full : PresetFull(Opt().graphics_quality); }
// stepping into CUSTOM from a level: the fields take that level's values, so CUSTOM starts as the picture was
inline void SeedCustom(uint32_t q) {
    if (q >= kQualityCustom) return;
    Options& o = Opt();
    o.gfx_bloom = o.gfx_shadows = o.gfx_reflections = o.gfx_waterdrops = PresetEffects(q);
    o.gfx_tex_detail = PresetTexDetail(q);
    o.gfx_aniso = PresetAniso(q);
    o.gfx_fxaa = PresetFxaa(q);
    o.gfx_secondary_full = o.gfx_tex_full = PresetFull(q);
}
// RESOLUTION levels, saved by these numbers; the menu lists them by their lines. ORIGINAL is the Xbox's own 480p
// (the same lines as 480p), NATIVE the screen's own height
// 0.2.0.devbug21 (player's request): kRes2160 (4K) added AFTER kResNative so the saved numbers stay as they were
enum ResLevel : uint32_t { kResOriginal, kRes480, kRes540, kRes720, kRes1080, kRes1440, kResNative, kRes2160, kResCount };
// the lines of a level; native_lines is the screen's height
inline uint32_t LevelLines(uint32_t level, uint32_t native_lines) {
    switch (level) {
        case kResOriginal:
        case kRes480: return 480;
        case kRes540: return 540;
        case kRes720: return 720;
        case kRes1080: return 1080;
        case kRes1440: return 1440;
        case kRes2160: return 2160;
        default: return native_lines ? native_lines : 1080;
    }
}
inline uint32_t ResLevelNow() { return Opt().res_level < kResCount ? Opt().res_level : uint32_t(kRes720); }
// the lines the 3D is drawn at and the picture ends up at: the RESOLUTION level's
inline uint32_t TargetLines(uint32_t native_lines) { return LevelLines(ResLevelNow(), native_lines); }
// the 3D's lines over the screen's lines, in hundredths (200 = drawn at twice the screen's height). 0.2.6
inline uint32_t SupersampleLines(uint32_t screen_lines) {
    return screen_lines ? uint32_t(uint64_t(TargetLines(screen_lines)) * 100 / screen_lines) : 100;
}
// MAX (or CUSTOM's EFFECT DETAIL = FULL, SecondaryFull): the secondary targets (not the frame's shape: shadow maps, reflections) keep the frame's scale; below MAX they are drawn
// SecondaryLines(lines) lines high. The ladder is the RESOLUTION levels' lines; two steps down, 480 at the lowest
inline uint32_t SecondaryLines(uint32_t lines) {
    static constexpr uint32_t kLadder[] = {480, 540, 720, 1080, 1440, 2160};
    int at = 0;
    for (int i = 0; i < 6; i++)
        if (kLadder[i] <= lines) at = i;
    return kLadder[std::max(at - 2, 0)];
}
// ULTRA's FXAA, over the finished frame (the frame's size is untouched). 0.2.6: skipped when the 3D is drawn at 1.75x the
// screen's lines or more (4K on a 1080-line phone): the downscale already smooths the edges and the pass reads the whole
// 4K frame for nothing. screen_lines 0 = unknown, FXAA as before
inline bool QualityFxaa(uint32_t screen_lines = 0) {
    return (CustomQuality() ? Opt().gfx_fxaa : PresetFxaa(Opt().graphics_quality)) && SupersampleLines(screen_lines) < 175;
}
// the language setting as this run started, the language the game boots in
const std::string& BootLanguage();
bool LanguageAvailable(const std::string& code);  // src/game/game.cpp: the LANGUAGE row offers it
inline std::atomic<bool> g_focus_paused{false};  // the game thread waits while the app is in the background
inline std::atomic<uint32_t> g_focus_pauses{0};  // focus pauses ended so far
void WaitWhileUnfocused();  // native/game_host.cpp: game thread, before the present
void WidenAspect();         // src/game/game.cpp: game thread, at each present
void ApplyCheats();            // src/game/game.cpp: game thread, at each present
bool InMatch();   // src/game/match_state.cpp, any thread: a match is loaded (the touch controls' match look)
bool InMatchFile();  // src/game/match_state.cpp (0.2.9): the match file flag alone
bool MatchRenderTweaks();  // src/game/match_state.cpp (0.2.9): the NBA-derived render tweaks (cut targets, reflections, HUD phase); false for Burnout 3 until measured
bool ReplayHudUp();  // src/game/possession_log.cpp, any thread: the REPLAY hud (rewind X, return A) is up
void PollPossession();  // src/game/possession_log.cpp, any thread: baca siapa pegang bola (MATCH BUTTONS AUTO)
bool GamebreakerReady();  // src/game/possession_log.cpp, any thread (0.2.8): meter Gamebreaker tim pengguna penuh; sementara false (belum ada alamat Burnout 3)
bool MatchPaused();  // src/game/possession_log.cpp, any thread (0.6.23): the pause menu is taken to be up (Start in play, movement state silent since)
void PauseObservePad(bool a_down, bool b_down, bool up_down, bool down_down);  // src/game/possession_log.cpp (0.6.29)
int PauseDepth();  // src/game/possession_log.cpp (0.6.30)
void PauseNoteStart();  // src/game/scene_state.cpp: a Start edge in a match
bool PlayActive();  // src/game/possession_log.cpp, any thread: the player's movement state ran a moment ago (play, not a trick scene or a replay)
// the front end's scene (src/game/scene_state.cpp), what the touch controls fit: Off = none of them (a match, where MATCH
// BUTTONS rules); Clean = EA logo, licence screen, boot (the gear alone); Skip = a film plays (A); Start = PRESS START
// (Start); Menu = the main menu (dpad only since 0.6.20); Sub = a submenu (dpad only since 0.6.20)
enum class Scene : uint8_t { Off, Clean, Skip, Start, Menu, Sub };
bool TitleMaybeStuck();  // src/game/scene_state.cpp (0.6.31)
bool TitleTouchReady();  // src/game/scene_state.cpp (0.6.41): false while the title's TAP TO PLAY is not yet up (touch is ignored)
int SceneDepth();  // src/game/scene_state.cpp (0.6.43): menus entered by A and not yet left by B (the port's own count, a guess)
int SubEntryRow();                                   // any thread (0.6.20): the main menu row that was highlighted when A went into the current submenu; -1 unknown
int MenuRow();                                       // any thread: the main menu's highlighted row (0 = Play Now), counted from the dpad; a guess
// src/game/menu_focus.cpp (0.6.7): tap-to-row without hooks or the log. It reads the highlighted clip from the game's memory, calibrates
// itself with its own dpad presses, and walks press by press until the highlight is on the row, then Accept (A).
// 0.2.2 (devbug-less): Arrive = sampai di baris tujuan TANPA menekan A (My Rules: A = Continue, jangan ditekan); lihat FeRowTapAfter
enum class NavStep : uint8_t { Wait, Down, Up, Accept, Fail, Arrive };
bool MenuNavBegin(int target_row, int rows);  // any thread: false = highlight unreadable, use the old counting
NavStep MenuNavStep();                        // call when the last press is done and the highlight had time to move
void MenuNavCancel();                         // any thread
int MenuRowMeasured();                        // any thread: highlighted row from the game's memory, -1 when unknown
int FePromptTap(float u, float v);  // src/game/fe_probe.cpp: the button prompt under the finger: 0 A, 1 B, 2 X, 3 Y, 4 Start, 5 L, 6 R, -1 none, -2 unknown prompt
bool FeBarHideMenu();   // bar Creation Zone, dipakai log pitch-tex
float FeBarASlot();  // src/game/fe_probe.cpp (0.2.5): left edge of the free slot for A Select in the hint bar (share of the picture's width), -1 = bar full
bool FeBarHasA();  // src/game/fe_probe.cpp (0.2.4): the game's bottom hint bar shows an A prompt now (cached 150 ms); false when unreadable
bool FeRowTapBegin(float u, float v);  // src/game/fe_probe.cpp: true = a menu row is under the finger (shares of the picture)
NavStep FeRowTapStep();               // like MenuNavStep; Fail = give up, press nothing
// .devbug46 (src/game/fe_probe.cpp): ketuk NATIVE untuk panah (kiri/kanan), kertas Pick Sides, dan baris Starting Four, posisinya dibaca dari
// pohon klip game. dpad: 0 atas, 1 bawah, 2 kiri, 3 kanan, 4 = A. Tekanan pertama (dpad x count) dikirim dulu, lalu yang kedua (then_*).
struct FeTapAct {
    // 0.2.2: sampai empat tahap tekanan berurutan (keyboard Name Player: vertikal, horizontal, A; kadang lewat kolom lain)
    int dpad = -1, count = 0, then_dpad = -1, then_count = 0, third_dpad = -1, third_count = 0, fourth_dpad = -1, fourth_count = 0;
};
// 0.2.2: tekanan sesudah FeRowTapStep mengembalikan Arrive (My Rules: kiri/kanan untuk nilai atau bola). dpad: 2 kiri, 3 kanan, -1 tidak ada.
void FeRowTapAfter(int& dpad, int& count);
void FeTapNote(const char* via);  // 0.2.2: src/game/fe_probe.cpp: siapa yang menangani ketukan itu (baris "fe:   -> ..." di menu_map.log)
void FeTapLog(float u, float v);  // 0.2.2: src/game/fe_probe.cpp: tiap ketukan di menu ke log; pohon klip layar baru dicatat sekali
bool FeScreenTap(float u, float v, FeTapAct& act);  // true = ketukan milik layar ini (act bisa kosong); false = teruskan ke logika lama
int FeRowTapBurst(int press_ms, int gap_ms);  // .devbug39: signed number of dpad presses to the tapped row (+ down, - up, 0 none); call once after FeRowTapBegin
bool MenuScreenProbe(std::string& screen, int& a, int& b);  // any thread (0.6.16): the highlighted clip's name without its two grid numbers, and the numbers; false when unreadable
Scene FrontScene();                                  // any thread
bool TitleTextPatched();                             // any thread: src/game/text_patch.cpp changed the title's PRESS START text (0.6.9)
void SceneObservePad(int port, const input::Pad& pad);  // game thread, native/input.cpp: the pad the game was given
void SceneNoteFile(const std::string& lower_name);     // src/game/match_state.cpp: a file the title opens (lowercase, '/')
void SceneNoteFilmFrame();                           // src/game/movie_debug.cpp: the film player's update ran
bool Racing();    // src/game/game.cpp, any thread: the game flow is in a race (free roam too), not loading or the front end
inline std::atomic<bool> g_reset_car{false};  // native/touch.cpp's RESET, taken by ResetCarFrame
void ResetCarFrame(X86Context& ctx);          // src/game/game.cpp: game thread, at each present
void DragShiftFrame(X86Context& ctx);   // src/game/game.cpp: game thread, at each present
void MusicFrame(X86Context& ctx);                 // src/game/game.cpp: game thread, at each present
void ModCarsFrame(X86Context& ctx);     // src/game/car_mods.cpp: game thread, at each present
uint32_t ModCarTexture(X86Context& ctx, uint32_t hash);  // src/game/car_mods.cpp: an add-on's name texture, or 0
// cinematic mode (src/game/cinematic.cpp): the pause menu's icon asks for it, the next frame enters
void CinematicRequest(bool from_pause_menu = false);  // from the menu: leaving opens the pause menu again
bool CinematicActive();
bool CinematicClean();  // on, its menu hidden or its path playing: the picture alone, the touch controls out of it
bool CinematicPad(int port, const input::Pad& pad);  // the pad filter: true while the camera has the pad
void DrawCinematicHud();                             // inside the ImGui frame: its menu, Start shows and hides it
bool CinematicMenuHit(float x, float y);             // screen pixels on its menu: the touch controls leave them
// the replay (src/game/replay.cpp): the race recorded as it runs, played again from the pause menu's icon or the results
void ReplayRequest(bool from_pause_menu = false);  // from the menu: leaving opens the pause menu again
bool ReplayActive();
void ReplayFrame(X86Context& ctx);  // game thread, the frame's start (cinematic.cpp's hook): records, or plays
bool ReplayPad(int port, const input::Pad& pad);  // the pad filter: true while the replay has the pad
void DrawReplayHud();                             // inside the ImGui frame: its menu and timeline
bool ReplayMenuHit(float x, float y);             // screen pixels on its menu, or the results' REPLAY
bool ReplayStreaming();  // the replay itself sets the streamed place (replay.cpp's 0x235CD0 hook)
void ReplayRaceRestarted();  // ERestartRace ran (replay.cpp's 0x1A6DE0 hook): the recording starts over

}  // namespace game
