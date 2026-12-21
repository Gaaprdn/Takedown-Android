#pragma once
// What the Android host's parts share: the window, the app's lifecycle and the event routing
#include <cstdint>
#include <string>
#include <filesystem>

union SDL_Event;
struct SDL_Window;
struct ImFont;  // Forward declaration: the full type is provided by Dear ImGui.

namespace input {
struct Pad;
}

namespace host {

// the shared storage's folder for the game, readable and writable with all files access (game_files.cpp)
inline constexpr const char* kShared = "/storage/emulated/0/PrdnID/Street2";

SDL_Window* Window();
// the app is in front with a window to draw to; the renderer and the game wait while it is not
bool Foreground();
// devbug42: the hang watchdog (main.cpp) tells the activity the game is stuck / running again (it offers a bug report)
void GameStuck(bool stuck);
// 0.2.8: a message in the app's one look (StreetScreen) from the game's thread, blocking until it is answered. yes/no are the
// button labels; no empty = one button (always true). Returns true for the first (yes) button. Android only
void SetAnswer(int answer);  // JNI only
bool Message(const std::string& title, const std::string& text, const std::string& yes, const std::string& no);
// 0.2.2: the phone's own motor for the game's rumble (ms 0 stops it; amplitude 1..255); no-op off Android
void Vibrate(int ms, int amplitude);
// counts the native windows Android gave the app: the renderer makes its surface again when this changes
uint32_t SurfaceEpoch();
// the game thread, before a present: returns once the app is in front again
void WaitForeground();
// the window's size in pixels
void WindowPixels(int& w, int& h);

}  // namespace host

// the saves checked as the game checks them, backed up when good and put back from a backup when a write was cut short
// (saves.cpp); before the game boots
namespace saves {
void Guard(const std::filesystem::path& hdd);
}

// controllers through SDL (input.cpp): the main thread hands over their plug events
namespace input {
void OnPadEvent(const SDL_Event& e);
}

// the touch controls and SDL's keyboard and mouse (touch.cpp)
namespace touch {
// main thread, every input event; true when the touch controls took it
bool OnEvent(const SDL_Event& e);
// the touch controls' buttons and stick onto port 0's pad, before the game reads it
void Apply(int port, input::Pad& pad);
// inside the ImGui frame: the controls over the picture
void Draw();
// any touch on the screen in the last few seconds: the controls show
bool Shown();
// a controller was used: the game's hints name its buttons again, not the touch controls
void PadUsed();
// a controller's Select (Back) was pressed: the settings panel opens or closes (0.1.7)
void PadSelect();
// the layout's settings in the game's options (src/common/menu.cpp), saved at once
uint32_t ControlsOpacity();  // percent
void StepOpacity(int step);
uint32_t ControlsSize();  // percent of each control's own size
void StepSize(int step);
bool ControlThemeShown();  // 0.1.8: always true (there is one control type)
const char* ControlThemeName();  // WHITE LINE or CUSTOM: MODERN's button theme
void StepControlTheme(int step);
bool ControlThemeCustom();  // 0.2.7: THEME = CUSTOM
void PickThemeAttack();  // 0.2.7 (native/update.cpp): the gallery pickers of THEME CUSTOM
void PickThemeDefend();
void PickThemeDpad();  // 0.2.7: the third picture of THEME CUSTOM, the D-pad
void DownloadThemeExample();
const char* StickModeName();  // FLOATING or FIXED
const char* MatchLookName();  // AUTO, ON or OFF: the liquid match look of the controls (src/game/match_state.cpp)
void StepMatchLook(int step);
const char* SceneButtonsName();  // AUTO or ALL: the controls fit the front end's scene (src/game/scene_state.cpp)
void StepSceneButtons(int step);
const char* MatchRoleName();  // AUTO (ATTACK / DEFENSE), ATTACK or DEFENSE: the words on the match buttons
void StepMatchRole(int step);
bool RoleAuto();                    // any thread: MATCH BUTTONS is AUTO
void SetDefending(bool defending);  // any thread: the hook's guess at who has the ball (only acts in AUTO)
int MyTeam();                       // 0.1.2: the team (0 or 1) the player controls when the game's own state cannot be read (layout.toml my_team)
float HudAspect();                  // 0.1.4: the shape (width / height) the match HUD keeps when the frame is stretched (layout.toml hud_aspect, 16:9 since 0.2.9)
float HudSqueeze();                // 0.2.9: factor (<= 1) the game's 2D layer is squeezed toward the middle by when the frame is wider than the HUD's shape; 1 = off (menus and match)
void ResetRole();                   // any thread: a match starts, back to the attack words (AUTO only)
void StepStickMode(int step);
void EditLayout();  // the controls over the screen to drag where they go
void LoadArt();     // main thread, once ImGui's context is made: the controls' art into its font atlas
}  // namespace touch

// ImGui's input from SDL's events (ui.cpp), main thread, under app::UiLock
namespace ui {
void OnEvent(const SDL_Event& e);
// render thread, before ImGui::NewFrame: the display size and the frame time
void NewFrame(float width, float height);
// render thread, under app::UiLock, before the backend's NewFrame: the game's font into the atlas once it is loaded;
// true when the atlas is to be uploaded again
bool ApplyGameFont();
// ImGui's own font (the settings panel's), null until ApplyGameFont has built the atlas
ImFont* PlainFont();
// the settings panel's bold condensed face, null when the file is missing
ImFont* BoldFont();
// 0.2.10: the FPS overlay's faces: 0 Inter Bold, 1 Inter ExtraBold, 2 Inter Medium, 3 Poppins Medium, 4 Comic Relief Bold; null before ApplyGameFont
ImFont* PerfFont(int which);
}  // namespace ui
