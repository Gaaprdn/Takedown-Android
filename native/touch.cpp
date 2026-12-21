// Android's input on port 0 beside the controllers: the touch controls, and a keyboard when one is plugged in, as an
// Xbox controller. It is src/common/mouse_keyboard.h. SDL's keys arrive as the virtual keys of common/keys.h.
//
// The touch layout is a racing game's (kRacing below): its buttons press the controller's, and the game's
// menus take a touch as FEng's mouse (src/game/fe_mouse.cpp).
#include "common/mouse_keyboard.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <deque>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <imgui.h>
#include <toml++/toml.hpp>

#include "app/app.h"
#include "common/aspect.h"
#include "common/keys.h"
#include "common/menu.h"
#include "common/fe_mouse.h"
#include "common/hud_layout.h"
#include "common/options.h"
#include "common/translations.h"
#include "host.h"
#include "core/log.h"
#include "kernel/kernel.h"

namespace ui { ImFont* BoldFont(); }  // settings panel font

namespace input {

namespace {

std::atomic<uint64_t> g_capture_ms{0};  // PressedKey
std::atomic<bool> g_settle{false};
std::atomic<bool> g_keyboard{false};  // the keyboard or mouse used last
#ifdef __ANDROID__
std::atomic<bool> g_touch{true};      // the touch controls used last, not a controller or the keys
#else
std::atomic<bool> g_touch{false};     // a PC starts on its keyboard and controllers
#endif
constexpr uint64_t kTapMs = 80;
constexpr uint64_t kCaptureMs = 250;  // PressedKey asked this recently: a key capture is up
// The wheel binds as two keys, codes no key has. A notch holds what is bound to it for one tap.
constexpr int kWheelUp = 0x0E;
constexpr int kWheelDown = 0x0F;
std::atomic<uint64_t> g_wheel_ms[2] = {};  // the last notch up, down
// the keys and mouse buttons held, by virtual key
std::array<std::atomic<bool>, 256> g_down{};

uint64_t NowMs() {
    auto since = std::chrono::steady_clock::now().time_since_epoch();
    return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(since).count()) + 1;
}

// what an action presses: 0-7 analog A B X Y black white LT RT, 8-15 the buttons bits, 16-19 the move keys,
// 20-23 the look keys
struct Target {
    Action action;
    int button;
};
constexpr int kHostKey = -2;
constexpr int kFirstButtonBit = 8;
constexpr int kStart = 12;
constexpr int kFirstMoveKey = 16;
constexpr int kStickMax = 32767;
// the controller's buttons and sticks, each a key of its own
constexpr Target kActions[] = {
    {{"move_up", "LEFT STICK UP", "W"}, 16},
    {{"move_down", "LEFT STICK DOWN", "S"}, 17},
    {{"move_left", "LEFT STICK LEFT", "A"}, 18},
    {{"move_right", "LEFT STICK RIGHT", "D"}, 19},
    {{"button_a", "A", "Space,K"}, 0},
    {{"button_b", "B", "L"}, 1},
    {{"button_x", "X", "J"}, 2},
    {{"button_y", "Y", "I"}, 3},
    {{"button_black", "BLACK", "O"}, 4},
    {{"button_white", "WHITE", "U"}, 5},
    {{"trigger_left", "LEFT TRIGGER", "Q"}, 6},
    {{"trigger_right", "RIGHT TRIGGER", "E"}, 7},
    {{"dpad_up", "DPAD UP", "Up"}, 8},
    {{"dpad_down", "DPAD DOWN", "Down"}, 9},
    {{"dpad_left", "DPAD LEFT", "Left"}, 10},
    {{"dpad_right", "DPAD RIGHT", "Right"}, 11},
    {{"start", "START", "Enter,Escape"}, kStart},
    {{"back", "BACK", "Backspace,Tab"}, 13},
    {{"thumb_left", "LEFT THUMB", "C"}, 14},
    {{"thumb_right", "RIGHT THUMB", "V"}, 15},
    {{"settings_panel", "SETTINGS PANEL", "F10"}, kHostKey},
    // the numpad's, and T F G H beside the move keys for a laptop, which has none
    {{"look_up", "RIGHT STICK UP", "Numpad8,T"}, 20},
    {{"look_down", "RIGHT STICK DOWN", "Numpad5,G"}, 21},
    {{"look_left", "RIGHT STICK LEFT", "Numpad4,F"}, 22},
    {{"look_right", "RIGHT STICK RIGHT", "Numpad6,H"}, 23},
};
constexpr size_t kCount = std::size(kActions);
constexpr size_t HostAction(std::string_view id) {
    size_t i = 0;
    while (kActions[i].action.id != id) i++;
    return i;
}
constexpr size_t kPanelAction = HostAction("settings_panel");
struct Name {
    int vk;
    const char* name;
};
constexpr Name kNames[] = {
    {VK_LBUTTON, "LMB"}, {VK_RBUTTON, "RMB"}, {VK_MBUTTON, "MMB"}, {VK_XBUTTON1, "Mouse4"}, {VK_XBUTTON2, "Mouse5"},
    {kWheelUp, "Wheel Up"}, {kWheelDown, "Wheel Down"},
    {VK_SPACE, "Space"}, {VK_RETURN, "Enter"}, {VK_ESCAPE, "Escape"}, {VK_BACK, "Backspace"}, {VK_TAB, "Tab"},
    {VK_SHIFT, "Shift"}, {VK_CONTROL, "Ctrl"}, {VK_MENU, "Alt"}, {VK_CAPITAL, "CapsLock"},
    {VK_UP, "Up"}, {VK_DOWN, "Down"}, {VK_LEFT, "Left"}, {VK_RIGHT, "Right"},
    {VK_INSERT, "Insert"}, {VK_DELETE, "Delete"}, {VK_HOME, "Home"}, {VK_END, "End"},
    {VK_PRIOR, "PageUp"}, {VK_NEXT, "PageDown"},
    {'A', "A"}, {'B', "B"}, {'C', "C"}, {'D', "D"}, {'E', "E"}, {'F', "F"}, {'G', "G"}, {'H', "H"}, {'I', "I"},
    {'J', "J"}, {'K', "K"}, {'L', "L"}, {'M', "M"}, {'N', "N"}, {'O', "O"}, {'P', "P"}, {'Q', "Q"}, {'R', "R"},
    {'S', "S"}, {'T', "T"}, {'U', "U"}, {'V', "V"}, {'W', "W"}, {'X', "X"}, {'Y', "Y"}, {'Z', "Z"},
    {'0', "0"}, {'1', "1"}, {'2', "2"}, {'3', "3"}, {'4', "4"}, {'5', "5"}, {'6', "6"}, {'7', "7"}, {'8', "8"},
    {'9', "9"},
    {VK_F1, "F1"}, {VK_F2, "F2"}, {VK_F4, "F4"}, {VK_F5, "F5"}, {VK_F6, "F6"}, {VK_F7, "F7"},
    {VK_F8, "F8"}, {VK_F9, "F9"}, {VK_F10, "F10"}, {VK_F11, "F11"}, {VK_F12, "F12"},
    {VK_NUMPAD0, "Numpad0"}, {VK_NUMPAD1, "Numpad1"}, {VK_NUMPAD2, "Numpad2"}, {VK_NUMPAD3, "Numpad3"},
    {VK_NUMPAD4, "Numpad4"}, {VK_NUMPAD5, "Numpad5"}, {VK_NUMPAD6, "Numpad6"}, {VK_NUMPAD7, "Numpad7"},
    {VK_NUMPAD8, "Numpad8"}, {VK_NUMPAD9, "Numpad9"}, {VK_ADD, "NumpadPlus"}, {VK_SUBTRACT, "NumpadMinus"},
    {VK_MULTIPLY, "NumpadStar"}, {VK_DIVIDE, "NumpadSlash"}, {VK_DECIMAL, "NumpadPeriod"},
    {VK_OEM_3, "Backtick"}, {VK_OEM_MINUS, "Minus"}, {VK_OEM_PLUS, "Equals"}, {VK_OEM_4, "LBracket"},
    {VK_OEM_6, "RBracket"}, {VK_OEM_5, "Backslash"}, {VK_OEM_1, "Semicolon"}, {VK_OEM_7, "Quote"},
    {VK_OEM_COMMA, "Comma"}, {VK_OEM_PERIOD, "Period"}, {VK_OEM_2, "Slash"},
};

// held from before the game had the input, these wait for release as the bound keys do
constexpr int kFixed[] = {VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_RETURN, VK_BACK};

using Binds = std::array<std::vector<int>, kCount>;
std::mutex g_bind_lock;
Binds g_binds;

int Vk(const std::string& name) {
    for (const Name& n : kNames)
        if (strcasecmp(n.name, name.c_str()) == 0) return n.vk;
    return 0;
}

const char* NameOf(int vk) {
    for (const Name& n : kNames)
        if (n.vk == vk) return n.name;
    return nullptr;
}

std::vector<int> Parse(const std::string& list) {
    std::vector<int> out;
    size_t start = 0;
    while (start <= list.size()) {
        size_t comma = list.find(',', start);
        if (comma == std::string::npos) comma = list.size();
        if (int vk = Vk(list.substr(start, comma - start))) out.push_back(vk);
        start = comma + 1;
    }
    return out;
}

std::string Join(const std::vector<int>& vks) {
    std::string s;
    for (int vk : vks) {
        if (!s.empty()) s += ',';
        s += NameOf(vk);
    }
    return s;
}

bool Active() { return host::Foreground() && !app::MenuOpen(); }
bool Wheel(int vk) { return vk == kWheelUp || vk == kWheelDown; }
bool Down(int vk) {
    if (Wheel(vk)) return NowMs() - g_wheel_ms[vk == kWheelDown] < kTapMs;
    return vk > 0 && vk < 256 && g_down[size_t(vk)];
}
bool Mouse(int vk) {
    bool button = vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2;
    return button || Wheel(vk);
}
bool KeyCaptureUp() { return NowMs() - g_capture_ms <= kCaptureMs; }

bool HostKeyBound(size_t action, int vk) {
    if (KeyCaptureUp()) return false;
    std::lock_guard lock(g_bind_lock);
    const auto& b = g_binds[action];
    return std::find(b.begin(), b.end(), vk) != b.end();
}

// keys held from before the game had the input wait for release; true once none is held
bool UpdateSettle(const Binds& binds) {
    if (!g_settle) return true;
    for (auto& b : binds)
        for (int vk : b)
            if (Down(vk)) return false;
    for (int vk : kFixed)
        if (Down(vk)) return false;
    g_settle = false;
    return true;
}

struct Held {
    bool used = false;
    int stick[8] = {};  // move forward back left right, look up down left right
};

Held PressActions(const Binds& binds, Pad& p) {
    Held held;
    for (size_t i = 0; i < kCount; i++) {
        int b = kActions[i].button;
        if (b == kHostKey || !std::any_of(binds[i].begin(), binds[i].end(), Down)) continue;
        held.used = true;
        if (b >= kFirstMoveKey) held.stick[b - kFirstMoveKey] = 1;
        else if (b < kFirstButtonBit) p.analog[b] = 0xFF;
        else p.buttons |= uint16_t(1u << (b - kFirstButtonBit));
    }
    return held;
}

// SDL's scancodes as the virtual keys (common/keys.h) the bindings name, by position as on a US keyboard
int VkOf(SDL_Scancode s) {
    if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) return 'A' + (s - SDL_SCANCODE_A);
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_9) return '1' + (s - SDL_SCANCODE_1);
    if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F12) return VK_F1 + (s - SDL_SCANCODE_F1);
    if (s >= SDL_SCANCODE_KP_1 && s <= SDL_SCANCODE_KP_9) return VK_NUMPAD1 + (s - SDL_SCANCODE_KP_1);
    switch (s) {
        case SDL_SCANCODE_0: return '0';
        case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return VK_RETURN;
        case SDL_SCANCODE_ESCAPE: return VK_ESCAPE;
        case SDL_SCANCODE_BACKSPACE: return VK_BACK;
        case SDL_SCANCODE_TAB: return VK_TAB;
        case SDL_SCANCODE_SPACE: return VK_SPACE;
        case SDL_SCANCODE_LSHIFT: case SDL_SCANCODE_RSHIFT: return VK_SHIFT;
        case SDL_SCANCODE_LCTRL: case SDL_SCANCODE_RCTRL: return VK_CONTROL;
        case SDL_SCANCODE_LALT: case SDL_SCANCODE_RALT: return VK_MENU;
        case SDL_SCANCODE_CAPSLOCK: return VK_CAPITAL;
        case SDL_SCANCODE_UP: return VK_UP;
        case SDL_SCANCODE_DOWN: return VK_DOWN;
        case SDL_SCANCODE_LEFT: return VK_LEFT;
        case SDL_SCANCODE_RIGHT: return VK_RIGHT;
        case SDL_SCANCODE_INSERT: return VK_INSERT;
        case SDL_SCANCODE_DELETE: return VK_DELETE;
        case SDL_SCANCODE_HOME: return VK_HOME;
        case SDL_SCANCODE_END: return VK_END;
        case SDL_SCANCODE_PAGEUP: return VK_PRIOR;
        case SDL_SCANCODE_PAGEDOWN: return VK_NEXT;
        case SDL_SCANCODE_KP_0: return VK_NUMPAD0;
        case SDL_SCANCODE_KP_PLUS: return VK_ADD;
        case SDL_SCANCODE_KP_MINUS: return VK_SUBTRACT;
        case SDL_SCANCODE_KP_MULTIPLY: return VK_MULTIPLY;
        case SDL_SCANCODE_KP_DIVIDE: return VK_DIVIDE;
        case SDL_SCANCODE_KP_PERIOD: return VK_DECIMAL;
        case SDL_SCANCODE_GRAVE: return VK_OEM_3;
        case SDL_SCANCODE_MINUS: return VK_OEM_MINUS;
        case SDL_SCANCODE_EQUALS: return VK_OEM_PLUS;
        case SDL_SCANCODE_LEFTBRACKET: return VK_OEM_4;
        case SDL_SCANCODE_RIGHTBRACKET: return VK_OEM_6;
        case SDL_SCANCODE_BACKSLASH: return VK_OEM_5;
        case SDL_SCANCODE_SEMICOLON: return VK_OEM_1;
        case SDL_SCANCODE_APOSTROPHE: return VK_OEM_7;
        case SDL_SCANCODE_COMMA: return VK_OEM_COMMA;
        case SDL_SCANCODE_PERIOD: return VK_OEM_PERIOD;
        case SDL_SCANCODE_SLASH: return VK_OEM_2;
        default: return 0;
    }
}

int VkOfButton(uint8_t b) {
    switch (b) {
        case SDL_BUTTON_LEFT: return VK_LBUTTON;
        case SDL_BUTTON_RIGHT: return VK_RBUTTON;
        case SDL_BUTTON_MIDDLE: return VK_MBUTTON;
        case SDL_BUTTON_X1: return VK_XBUTTON1;
        case SDL_BUTTON_X2: return VK_XBUTTON2;
        default: return 0;
    }
}

}  // namespace

void ReleaseCursor() { g_settle = true; }

void Keyboard(Pad& p) {
    if (!Active()) {
        g_settle = true;
        return;
    }
    Binds binds;
    {
        std::lock_guard lock(g_bind_lock);
        binds = g_binds;
    }
    if (!UpdateSettle(binds)) return;
    bool fixed_down = std::any_of(std::begin(kFixed), std::end(kFixed), Down);
    Held held = PressActions(binds, p);
    const int* stick = held.stick;
    if (int x = stick[3] - stick[2]) p.lx = int16_t(x * kStickMax);
    if (int y = stick[0] - stick[1]) p.ly = int16_t(y * kStickMax);
    if (int x = stick[7] - stick[6]) p.rx = int16_t(x * kStickMax);
    if (int y = stick[4] - stick[5]) p.ry = int16_t(y * kStickMax);
    if (fixed_down || held.used) g_keyboard = true;
}

void SeenPad(const Pad& p) {
    constexpr int16_t kStickPushed = 16000;
    constexpr uint8_t kAnalogPushed = 0x20;
    auto pushed = [](int16_t v) { return v > kStickPushed || v < -kStickPushed; };
    auto pressed = [](uint8_t a) { return a > kAnalogPushed; };
    bool analog = std::any_of(std::begin(p.analog), std::end(p.analog), pressed);
    bool sticks = pushed(p.lx) || pushed(p.ly) || pushed(p.rx) || pushed(p.ry);
    if (p.buttons || analog || sticks) g_keyboard = false;
}

bool KeyboardActive() { return g_keyboard; }

const Action* Actions(size_t* count) {
    static const auto list = [] {
        std::array<Action, kCount> a{};
        for (size_t i = 0; i < kCount; i++) a[i] = kActions[i].action;
        return a;
    }();
    *count = kCount;
    return list.data();
}

std::string Binding(size_t action) {
    std::lock_guard lock(g_bind_lock);
    return action < kCount ? Join(g_binds[action]) : std::string();
}

void Bind(size_t action, int vk, int slot) {
    if (action >= kCount || slot < 0 || slot > 1 || (vk && !NameOf(vk))) return;
    if (kActions[action].button == kHostKey && Mouse(vk)) return;
    {
        std::lock_guard lock(g_bind_lock);
        std::vector<int>& keys = g_binds[action];
        int slots[2] = {0, 0};
        for (size_t i = 0; i < keys.size() && i < 2; i++) slots[i] = keys[i];
        if (vk && slots[1 - slot] == vk) slots[1 - slot] = 0;
        slots[slot] = vk;
        if (!slots[0] && !slots[1] && action == kPanelAction) return;
        keys.clear();
        for (int k : slots) {
            if (k) keys.push_back(k);
        }
        game::Opt().keys[kActions[action].action.id] = Join(keys);
    }
    app::Save();
}

void ResetBindings() {
    game::Opt().keys.clear();
    LoadBindings();
    app::Save();
}

void LoadBindings() {
    std::lock_guard lock(g_bind_lock);
    const auto& keys = game::Opt().keys;
    for (size_t i = 0; i < kCount; i++) {
        auto it = keys.find(kActions[i].action.id);
        g_binds[i] = Parse(it != keys.end() ? it->second : kActions[i].action.defaults);
    }
}

int PressedKey() {
    g_capture_ms = NowMs();
    for (const Name& n : kNames)
        if (Down(n.vk)) return n.vk;
    return 0;
}

bool PanelKey(int vk) { return HostKeyBound(kPanelAction, vk); }

}  // namespace input


// the touch controls
namespace touch {

namespace {

using input::NowMs;

// what a finger on the screen does
// FeTap: a finger in a menu prompting the right stick, FEng's pointer not given yet: a tap or the stick
enum class Role : uint8_t { None, Stick, Look, Button, Drag, Pinch, FeMouse, HudDrag, FeTap, SceneTap, Replay };

// a control of the touch layout: what it shows and presses, on the controller (analog 0-7, button bits from 8) or on
// the host. Where it sits is the layout's, which the player edits
enum : int { kResetCar = -6, kPanel = -1, kAnalogA = 0, kAnalogB = 1, kAnalogX = 2, kAnalogY = 3, kAnalogBlack = 4, kAnalogWhite = 5, kAnalogLT = 6, kAnalogRT = 7 };
constexpr int kBit = 8;  // kBit + n: buttons bit n (dpad up down left right, start, back, left thumb, right thumb)
enum class Icon : uint8_t { Text, Pause, Gear, Back, Up, Down, Left, Right };
// how a control is drawn and touched: a circle, a shoulder's tab, a small pill, the dpad's rounded square, a racing
// game's tall pedal (the triggers). Its place's r is a circle's radius, the others' half height
enum class Shape : uint8_t { Round, Tab, Pill, Square, Pedal };
struct Button {
    const char* id;     // its key in layout.toml
    const char* label;  // in the layout editor
    Icon icon;
    int press;
    Shape shape = Shape::Round;
    const char* caption = nullptr;  // what it does in the game, under a face button
    bool keep = false;  // never hidden: the way back out of the menus
};
// the layout is set in the settings panel (TOUCH CONTROLS): its opacity, size, and the editor that moves the
// controls, see the functions at the end. A Text control shows its label.
// the face buttons' captions are the game's own controls, as its loading screen shows them
constexpr Button kButtons[] = {
    {"a", "A", Icon::Text, kAnalogA, Shape::Round},
    {"b", "B", Icon::Text, kAnalogB, Shape::Round},
    {"x", "X", Icon::Text, kAnalogX, Shape::Round},
    {"y", "Y", Icon::Text, kAnalogY, Shape::Round},
    {"lt", "L2", Icon::Text, kAnalogLT, Shape::Tab},
    {"rt", "R2", Icon::Text, kAnalogRT, Shape::Tab},
    {"start", "START", Icon::Text, kBit + 4, Shape::Round},
    {"back", "SELECT", Icon::Text, kBit + 5, Shape::Round},  // 2026-12-18: a circle beside START (Xbox view icon)
    {"panel", "Settings", Icon::Gear, kPanel, Shape::Round, nullptr, true},
    {"dpad_up", "Up", Icon::Up, kBit + 0, Shape::Square},
    {"dpad_down", "Down", Icon::Down, kBit + 1, Shape::Square},
    {"dpad_left", "Left", Icon::Left, kBit + 2, Shape::Square},
    {"dpad_right", "Right", Icon::Right, kBit + 3, Shape::Square},
    // the player's car put back on the road (src/game/game.cpp's ResetCarFrame): the console has no button for it
    {"reset_car", "RESET", Icon::Text, kResetCar, Shape::Round},
    // the sticks' clicks, buttons of their own on a touch screen
    {"l3", "L3", Icon::Text, kBit + 6, Shape::Round},
    {"r3", "R3", Icon::Text, kBit + 7, Shape::Round},
    // 0.1.4: the console pad's BLACK and WHITE, shown only by CONTROL TYPE = XBOX (outside a match)
    {"black", "R", Icon::Text, kAnalogBlack, Shape::Pill},  // 0.1.24: R = Black (RB)
    {"white", "L", Icon::Text, kAnalogWhite, Shape::Pill},  // 0.1.24: L = White (LB)
};
constexpr size_t kButtonCount = std::size(kButtons);
constexpr size_t kStick = kButtonCount;  // the sticks' places, after the buttons'
constexpr size_t kRStick = kButtonCount + 1;
constexpr size_t kPlaces = kButtonCount + 2;
bool IsStick(size_t i) { return i >= kStick; }
const char* PlaceId(size_t i) { return i == kStick ? "stick" : i == kRStick ? "rstick" : kButtons[i].id; }

// a control the layout may hide: a button but the settings gear, the way back out of the menus, and the sticks (their
// drags then move nothing)
bool Hideable(int i) {
    if (i < 0) return false;
    return IsStick(size_t(i)) || !kButtons[size_t(i)].keep;
}

// where a control sits: its centre as shares of the screen's width and height, its radius in screen heights
struct Place {
    float x, y, r;
    bool hidden = false;
    float alpha = 1.0f;  // this control's own opacity, on top of the layout's (settings: BUTTON OPACITY)
};
using Layout = std::array<Place, kPlaces>;
// The layout's places, as the editor's reset puts them: a b x y, lt rt, start back, the settings, the
// dpad's up down left right, RESET, the stick clicks, the left stick and the right stick.
// As a mobile racing game: the gas and brake pedals (RT, LT) under the right thumb,
// Nitrous over the gas, the e-brake over the brake, Speedbreaker and Look Back near them; a small dpad for the menus
// high on the left, Back, the settings and Start along the top, Black (the camera) in the top right corner, the gear
// lever (the right stick) low in the middle. No left stick, no other shoulders
// a whole pad (the name stays from the racing layout). the RESET place is unused
constexpr Layout kRacing = {{
    // 0.2.0.devbug44 (the player's picture, 1492x672): the XBOX look's places. A B X Y in a diamond on the right, LT and RT in the
    // top corners with WHITE and BLACK under them, BACK and START small at the top middle, the dpad (the Xbox disc between) high
    // on the left, L3 and R3 in the middle, both sticks low
    {0.9169f, 0.5074f, 0.0506f}, {0.9598f, 0.4107f, 0.0506f}, {0.8727f, 0.4107f, 0.0506f}, {0.9169f, 0.3155f, 0.0506f},
    {0.0791f, 0.0893f, 0.0476f, true}, {0.7400f, 0.0893f, 0.0476f, true},  // 0.1.8: LT, RT hidden until the editor shows them (0.1.24: L2, R2; R2 left of SELECT/START/gear)
    {0.5844f, 0.0744f, 0.0327f}, {0.4149f, 0.0744f, 0.0327f}, {0.50f, 0.075f, 0.045f},
    {0.0791f, 0.3021f, 0.0446f}, {0.0791f, 0.4807f, 0.0446f}, {0.0389f, 0.3914f, 0.0446f}, {0.1193f, 0.3914f, 0.0446f},
    {0.33f, 0.075f, 0.036f},
    {0.2694f, 0.5610f, 0.0417f, true}, {0.7299f, 0.5610f, 0.0417f, true},
    {0.7400f, 0.1994f, 0.0342f, true}, {0.0798f, 0.1994f, 0.0342f, true},  // BLACK (R) under RT, WHITE (L) under LT (hidden since 0.1.8)
    {0.3600f, 0.7600f, 0.15f, true}, {0.6400f, 0.7600f, 0.15f, true},  // 0.1.24: stik menu di tengah bawah, di antara D-pad dan A B X Y (hidden)
}};

// The match look's places (fifa street 2, while a match is on; the liquid art, assets/touch/m_*.png): laid out as in
// the player's reference picture of 0.4.3 (tools/ref/match_buttons_v3.jpg, clear glass, 1318x736; x and y are the picture's pixels
// over 1318 and 736, r the art's half size over 736): the left stick low on the left; on the right the four face
// buttons in an arc (Pass A, Crossing X, Skill Y, Shooting B) round the SKILL stick (the right stick), SPRINT (RT)
// above them. The picture has nothing else but what 0.4.2 added at the top: START (SPRINT's pill with another word) beside
// the settings gear (a liquid sphere, m_gear), both in the liquid look. LT and the menus' pad controls the match has no use
// for (dpad, back, the stick clicks) start hidden: the editor shows them again. Same order as kRacing
// 0.2.0.devbug18 (player's request 2026-12-14): the right side's places (A, B, X, Y and the right stick) are MEASURED from the
// player's screenshot 1000156332.png (2400x1080): the four face buttons and the SKILL stick pushed to the right edge, so the
// bottom plates (player names) and the score stay uncovered. The left stick and the top buttons are unchanged.
// 0.1.9 (permintaan pengguna 2026-12-18): tata letak match KEMBALI ke yang lama (dipulihkan dari APK sebelum 0.1.8): stik kiri, stik SKILL,
// A B X Y busur, turbo, START, BACK dan gerigi. D-pad, BLACK, WHITE dan R3 tersembunyi. Skin match tetap white line.
constexpr Layout kMatch = {{
    {0.8117f, 0.8843f, 0.0815f}, {0.9229f, 0.5787f, 0.0815f}, {0.8300f, 0.6685f, 0.0815f}, {0.8420f, 0.4700f, 0.0815f},  // 0.1.43: Y (Show Off) di tempat sendiri, di atas X dan kiri B (skin FIFA, keempat tombol di kanan)
    {0.1392f, 0.3400f, 0.0722f}, {0.7280f, 0.6900f, 0.0722f},  // 0.1.21: Turbo (lt) diturunkan ke bawah scoreboard (sebelumnya y 0.2148 menimpa skor/bar turbo HUD)
    {0.9050f, 0.0741f, 0.0463f}, {0.8467f, 0.0741f, 0.0463f}, {0.9630f, 0.0741f, 0.0463f},  // 0.1.19: jari-jari terukur dari screenshot pengguna
    {0.0750f, 0.2800f, 0.0450f, true}, {0.0750f, 0.4600f, 0.0450f, true}, {0.0350f, 0.3700f, 0.0450f, true}, {0.1150f, 0.3700f, 0.0450f, true},
    {0.33f, 0.075f, 0.036f},
    {0.2250f, 0.4074f, 0.0722f}, {0.5600f, 0.6200f, 0.0450f, true},  // L3 (tempat turbo, 0.1.19: kiri atas stik sesuai screenshot), R3
    {0.9150f, 0.4000f, 0.0400f, true}, {0.0850f, 0.4000f, 0.0400f, true},  // BLACK, WHITE: tidak ada di match
    {0.1458f, 0.7343f, 0.1806f}, {0.9242f, 0.8333f, 0.1315f},  // stik kiri, stik SKILL (0.1.19: terukur dari screenshot)
}};

constexpr float kStickZone = 0.42f;    // share of the width from the left a touch takes the stick in
constexpr float kFixedReach = 1.5f;    // FIXED sticks: their radii from the centre a touch takes them in
constexpr uint64_t kShownMs = 8000;     // the controls hide this long after the last touch while a pad is plugged in

struct Finger {
    SDL_FingerID id = 0;
    Role role = Role::None;
    size_t button = 0;     // or kStick, dragged in the editor
    float x0 = 0, y0 = 0;  // where it went down, pixels; in the editor, its offset from the control's centre
    float x = 0, y = 0;    // where it is
    uint64_t down_ms = 0;
    bool y_swiped = false;  // SKILL (Y): this touch went past the swipe reach (no Y on its lift)
    uint8_t turbo = 0;      // tombol turbo: 0 hijau, 1 kuning (geser atas), 2 merah (geser kanan)
};

std::mutex g_lock;
std::vector<Finger> g_fingers;
bool g_pressed[kButtonCount] = {};
float g_stick_x = 0, g_stick_y = 0;  // -1 to 1, y up (response-shaped for easier small movements)
float g_stick_reach = 0;             // raw left-stick reach, kept separate so sensitivity never makes sprint easier
float g_rstick_x = 0, g_rstick_y = 0;  // the right stick, a drag on the right of the screen
std::atomic<uint64_t> g_touch_ms{0};
// turbo kuning/merah bertahan sebentar setelah jari dilepas, supaya tombol aksi sempat ditekan
constexpr uint64_t kTurboLatchMs = 1500;
constexpr float kTurboSwipe = 0.9f;  // jarak geser, kali radius tombol
uint8_t g_turbo_latch = 0;
uint64_t g_turbo_until = 0;
uint64_t g_y_pulse_until = 0;  // SKILL (Y) tapped: Y is pressed from the lift of the finger, for kYPulseMs (under g_lock)
int g_skill_dir = -1;        // SKILL (Y) swiped and lifted: that combo stays until g_skill_until (under g_lock)
uint64_t g_skill_until = 0;
std::atomic<uint64_t> g_back_until{0};  // the back key's tap of Start or B lasts until then
constexpr uint64_t kBackTapMs = 120;

// the layout in use, under g_lock
Layout g_layout = kRacing;
// the other look's layout: while a match is on g_layout is kMatch's and this one the menus' (SyncLook swaps them).
// MATCH LAYOUT: AUTO follows the match (game::InMatch), ON and OFF force the look
Layout g_layout_alt = kMatch;
bool g_look_match = false;
std::atomic<uint8_t> g_match_mode{0};
// MATCH BUTTONS: the face buttons and the right stick are labelled for attacking (the ball is ours) or defending; the game
// gives no word of who has the ball, so AUTO follows what the player's own control state last did (SetDefending, from
// src/game/possession_log.cpp: a pass, shot or skill move = ours, a tackle = theirs); ATTACK and DEFENSE force the words
std::atomic<bool> g_defending{false};
std::atomic<uint8_t> g_role_mode{0};  // 0 AUTO, 1 ATTACK, 2 DEFENSE
std::atomic<float> g_hud_aspect{16.0f / 9.0f};  // 0.2.9: was 4:3 (dari FIFA Street pertama 0.1.51), see LoadLayout  // 0.1.4: bentuk HUD pertandingan (lebar/tinggi) yang dijaga saat bingkai diregangkan (layout.toml hud_aspect; 1.3333 = 4:3)
std::atomic<int> g_my_team{0};  // 0.1.2: the player's team when it cannot be read from the game (layout.toml my_team, 0 or 1)
constexpr const char* kMatchIds[] = {"auto", "on", "off"};
constexpr const char* kMatchNames[] = {"AUTO", "ON", "OFF"};
// MENU BUTTONS (0.6.0): AUTO fits the controls to the front end's scene (game::FrontScene, src/game/scene_state.cpp): the
// logos show none, a film SKIP, the title START, the menu the dpad and A, a submenu the dpad, A and B; ALL shows the whole
// pad as before. SKIP and START are SPRINT's pill with another word, in the bottom right corner (kSceneCorner*, not
// editable)
std::atomic<bool> g_scene_auto{true};
// CONTROL TYPE (0.2.1): TOUCHSCREEN (was MODERN) touches the menus themselves and plays a match with the look above; XBOX shows
// the whole console pad (A B X Y, BLACK, WHITE, LT, RT, START, BACK, dpad, L3, R3, both sticks) in the menus, the front end
// AND a match (the Xbox layout, not the match's round icons), and a touch on the menus does nothing
std::atomic<bool> g_xbox{false};
// 0.2.3 (permintaan pengguna 2026-12-16): CONTROL TYPE tiga pilihan XBOX / TOUCH (COMING SOON) / MODERN. MODERN = yang dulu
// bernama TOUCHSCREEN. TOUCH belum punya kontrol sendiri: selama dipilih, perilakunya sama dengan MODERN, dan tidak disimpan.
std::atomic<bool> g_touch_soon{false};
// 0.2.7 (permintaan pengguna 2026-12-16): TEMA tombol MODERN, baris baru di bawah CONTROL TYPE yang hanya tampil bila MODERN
// dipilih: LIQUID ORANGE (skin oranye 0.2.3), WHITE LINE (bulatan garis putih), CUSTOM (diunggah dari galeri: gambar menyerang,
// bertahan, dan D-pad (0.2.7); bagian yang belum diunggah memakai WHITE LINE). XBOX tidak memakai tema.
// 2026-12-18 (permintaan pengguna): tema LIQUID ORANGE dihapus; pilihan tersimpan "liquid_orange" dibaca sebagai WHITE LINE
// 0.1.10 (permintaan pengguna 2026-12-18): tema XBOX CLASSIC dihapus; sisa WHITE LINE (bawaan, yang dipakai sekarang) dan CUSTOM
enum { kThemeWhiteLine, kThemeCustom, kThemeCount };
constexpr const char* kThemeIds[kThemeCount] = {"white_line", "custom"};
constexpr const char* kThemeNames[kThemeCount] = {"WHITE LINE", "CUSTOM"};
std::atomic<uint8_t> g_theme{kThemeWhiteLine};  // pilihan tersimpan "xbox_classic" atau "liquid_orange" dibaca sebagai WHITE LINE
// skin MODERN: pada OPACITY bawaan (85%) gambarnya tampil 75%; pengaturan OPACITY tetap berlaku
constexpr float kSkinAlpha = 0.75f / 0.85f;
// a control only the XBOX type has
bool XboxOnly(int press) { return press == kAnalogBlack || press == kAnalogWhite; }
// 0.1.6: the controls a match's look no longer has (SPRINT is the left stick's far reach, TRICK a SKILL swipe)
bool MatchGone(int press) { return press == kAnalogRT || press == kBit + 6; }  // NBA: turbo satu tombol (tempat lt)
// 0.1.24 (permintaan pengguna 2026-12-19): tombol menu tambahan di luar match: L (White), R (Black), L2 (LT), R2 (RT), L3, R3 dan kedua stik.
// Semuanya tersembunyi dari bawaan (kRacing); muncul di menu bila di-unhide dari Edit Layout halaman D-PAD (SHOW)
bool MenuExtraPress(int p) {
    return p == kAnalogWhite || p == kAnalogBlack || p == kAnalogLT || p == kAnalogRT || p == kBit + 6 || p == kBit + 7;
}
bool MenuExtra(size_t i) { return i < kButtonCount && MenuExtraPress(kButtons[i].press); }
// ... atau salah satu stik: yang bisa dipilih, digeser dan di-hide di halaman D-PAD editor
bool MenuExtraOrStick(int i) { return i >= 0 && (IsStick(size_t(i)) || MenuExtra(size_t(i))); }
constexpr float kSceneCornerX = 0.895f, kSceneCornerY = 0.885f, kSceneCornerR = 0.055f;
float g_opacity = 0.85f;
float g_scale = 1.0f;  // every control's size, on top of its own
// STICK MODE: floating, the left stick's side of the screen the left stick and a drag on the other the right stick
// from wherever the thumb lands; fixed, each stick where it is drawn alone, so a stray touch elsewhere moves nothing
bool g_fixed_sticks = true;  // fixed since 0.4.4; the settings' STICK MODE still switches to floating
bool g_loaded = false;
// the editor: the layout before it opened (for Cancel), the control picked
std::atomic<bool> g_editing{false};
Layout g_before = kRacing;
Layout g_before_alt = kMatch;  // 0.2.0: the other look's layout as the editor opened (for Cancel)
bool g_before_look_match = false;
float g_before_opacity = 0.85f;
int g_selected = -1;
// the settings' BUTTON rows: the control they adjust (a place's index), and when one last changed, so the control shows
// over the open panel for a few seconds
size_t g_adjust = 0;
std::atomic<uint64_t> g_adjust_ms{0};
constexpr uint64_t kAdjustShownMs = 4000;

// The FEng menus' own controls, the dpad low on the left and the diamond (the triggers' pills over it) low on the
// right, each moved and sized as one on the editor's MENUS page, in layout.toml's [menu]: its middle in screen heights
// from its own side of the screen (the screen's shape changes the width, not these) and as a share of the height down,
// and its size over the menus' own. They were too small for some thumbs
struct MenuPlace {
    float x, y, scale = 1;
};
enum { kMenuDpad, kMenuDiamond, kMenuGroups };
constexpr const char* kMenuIds[kMenuGroups] = {"dpad", "buttons"};
using MenuLayout = std::array<MenuPlace, kMenuGroups>;
// 0.6.20: the dpad lower (y 0.74 -> 0.80; its lowest button's edge at 0.94 of the height)
constexpr float kOldMenuDpadY = 0.74f;
// 0.1.19 (screenshot pengguna 2400x1080, 1000159161.png): D-pad tengah (422, 775) px, cakram jari-jari 185 px; berlian A B X Y tengah (2098, 710) px,
// jarak 157 px. x dalam tinggi layar (D-pad dari kiri, berlian dari kanan), skala = ukuran terukur / ukuran skala 1
// 0.1.25 (permintaan pengguna 2026-12-19, screenshot kanan): D-pad lebih kecil (skala 1.08 -> 0.81, tengah sama), tombol A B X Y sedikit lebih besar
// (skala 1.21 -> 1.466, tengah sama) tetapi jaraknya dirapatkan (kFeDiamondTight). Tempat lama di bawah ikut diganti saat file dibaca (kOldMenuDefaults)
constexpr MenuLayout kMenuDefaults = {{{0.3907f, 0.7176f, 0.81f}, {0.2796f, 0.6574f, 1.466f}}};
constexpr MenuLayout kOldMenuDefaults = {{{0.3907f, 0.7176f, 1.08f}, {0.2796f, 0.6574f, 1.21f}}};
constexpr float kMenuMinScale = 0.6f, kMenuMaxScale = 2.5f;
MenuLayout g_menu = kMenuDefaults, g_menu_before = kMenuDefaults;
bool g_edit_menus = false;  // editor preview: front-end menu controls
bool g_edit_xbox = false;  // editor preview: full Xbox controller
bool MenuPreview() { return g_editing && g_edit_menus; }
bool XboxPreview() { return g_editing && g_edit_xbox; }
// tampil di menu depan dan submenu: bukan di match, bukan di editor, dan tidak disembunyikan
bool MenuExtraOn(size_t i) { return !g_editing && !g_look_match && MenuExtra(i) && !g_layout[i].hidden; }

// The HUD's speedometer, minimap, race information and EA Trax banner, moved in the editor too (src/game/hud_layout.cpp moves them): their offsets from
// where the game puts them, FEng units (480 to the frame's height), in layout.toml's [hud]
constexpr const char* kHudIds[game::kHudItems] = {"speedometer", "minimap", "race_info", "ea_trax"};
constexpr const char* kHudLabels[game::kHudItems] = {"SPEEDOMETER", "MINIMAP", "RACE INFO", "EA TRAX"};
struct HudPlace {
    float x = 0, y = 0;
};
using HudLayout = std::array<HudPlace, game::kHudItems>;
HudLayout g_hud{}, g_hud_before{};
int g_hud_selected = -1;
HudPlace g_hud_drag_from;  // the dragged item's place as the drag began

void PublishHud() {
    for (size_t i = 0; i < game::kHudItems; i++) {
        game::g_hud_x[i] = g_hud[i].x;
        game::g_hud_y[i] = g_hud[i].y;
    }
}

float Width() {
    int w, h;
    host::WindowPixels(w, h);
    return float(std::max(w, 1));
}
float Height() {
    int w, h;
    host::WindowPixels(w, h);
    return float(std::max(h, 1));
}

// 0.6.12: where the game's picture is on the screen: centred, game::Aspect() wide, the renderer's own letterbox
// (native/vulkan.cpp). A place measured as a SHARE OF THE PICTURE is right on every phone and every INTERFACE WIDTH:
// FULL SCREEN stretches the picture over the whole screen, the other shapes leave black bars the share ignores
struct Pic {
    float x, y, w, h;
};
Pic Picture() {
    const float w = Width(), h = Height(), aspect = std::max(game::Aspect(), 0.1f);
    const float vw = std::min(w, h * aspect), vh = vw / aspect;
    return {(w - vw) / 2, (h - vh) / 2, vw, vh};
}
// a touch as shares of the picture (0..1 inside it, outside it below 0 or above 1)
ImVec2 InPicture(float x, float y) {
    const Pic p = Picture();
    return ImVec2((x - p.x) / std::max(p.w, 1.0f), (y - p.y) / std::max(p.h, 1.0f));
}

std::filesystem::path LayoutFile() { return app::ExeDir() / "layout.toml"; }
// the layout's places changed: a layout saved before keeps its opacity and size but not its places
constexpr int64_t kLayoutVersion = 6;
constexpr int64_t kOldestLayout = 6;  // places saved with the racing layout are dropped
// the match look's places: a layout saved before the reference picture of 0.4.1 keeps its menus' places but gets kMatch's
constexpr int64_t kXboxVersion = 2;  // 1: the XBOX look's places measured from the player's picture (0.2.0.devbug44)
constexpr int64_t kOldestMatch = 14;  // places saved before this are dropped
constexpr int64_t kMatchVersion = 16;  // 16: Y (Show Off) punya tempat sendiri di kanan (0.1.43, hanya bila masih menumpuk di B); 15: Turbo di bawah scoreboard (0.1.21, hanya bila masih di tempat lama); 14: tata letak match dipulihkan, skin XBOX CLASSIC hanya di luar match (2026-12-18); 13: skin XBOX CLASSIC, bawaan hanya D-pad A X Y B START BACK (2026-12-18); 12: SELECT (back) shown beside START (2026-12-18), the other places kept; 11: tata letak bawaan dari screenshot pengguna; 10: turbo satu tombol geser; 9: tiga tombol turbo NBA; 3: START beside the gear (0.4.2); 4: the clear glass picture's places (0.4.3); 5: LT shown, the gear and START in the top right corner (0.4.5); 6: LT in the top left corner (0.4.6); 7: the gear in the far corner, START left of it (0.6.25); 8: A, B, X, Y and the SKILL stick moved to the right edge so they leave the HUD's name plates clear (0.2.0.devbug18)

void LoadLayout() {
    g_loaded = true;
    try {
        toml::table t = toml::parse_file(LayoutFile().string());
        g_layout = kRacing;
        g_layout_alt = kMatch;
        g_look_match = false;
        for (size_t i = 0; i < game::kHudItems; i++)
            if (const toml::table* p = t["hud"][kHudIds[i]].as_table()) {
                g_hud[i].x = float((*p)["x"].value_or(0.0));
                g_hud[i].y = float((*p)["y"].value_or(0.0));
            }
        PublishHud();
        for (size_t i = 0; i < kMenuGroups; i++)
            if (const toml::table* p = t["menu"][kMenuIds[i]].as_table()) {
                MenuPlace& m = g_menu[i];
                m.x = std::clamp(float((*p)["x"].value_or(double(m.x))), 0.0f, 3.0f);
                m.y = std::clamp(float((*p)["y"].value_or(double(m.y))), 0.0f, 1.0f);
                m.scale = std::clamp(float((*p)["scale"].value_or(double(m.scale))), kMenuMinScale, kMenuMaxScale);
                // 0.6.20: a layout saved with the old default dpad place (never moved) gets the new, lower one
                if (i == kMenuDpad && (std::fabs(m.y - kOldMenuDpadY) < 0.0005f || std::fabs(m.y - 0.80f) < 0.0005f))
                    m.y = kMenuDefaults[kMenuDpad].y;  // 0.6.46: 0.80 was the default before the B Back strip
                // 0.1.25: a group still at the 0.1.19 default place and size (never moved or resized) gets the new default
                if (std::fabs(m.x - kOldMenuDefaults[i].x) < 0.0005f && std::fabs(m.y - kOldMenuDefaults[i].y) < 0.0005f &&
                    std::fabs(m.scale - kOldMenuDefaults[i].scale) < 0.0005f)
                    m = kMenuDefaults[i];
            }
        g_opacity = std::clamp(float(t["opacity"].value_or(double(g_opacity))), 0.2f, 1.0f);
        g_scale = std::clamp(float(t["scale"].value_or(double(g_scale))), 0.5f, 1.5f);
        // a file saved before 0.4.4 (no stick_fixed_v) gets the new default once, fixed; after that its own choice stands
        g_fixed_sticks = !t["stick_fixed_v"] || t["stick_mode"].value_or(std::string("fixed")) == "fixed";
        std::string match = t["match_look"].value_or(std::string(kMatchIds[0]));
        for (size_t i = 0; i < std::size(kMatchIds); i++)
            if (match == kMatchIds[i]) g_match_mode = uint8_t(i);
        // 0.1.17 (permintaan pengguna: ikon match HANYA saat pertandingan): "on" memaksa tampilan match di semua layar, jadi pilihan
        // tersimpan "on" dibaca sebagai AUTO (mengikuti game::InMatch)
        if (g_match_mode.load() == 1) g_match_mode = 0;
        g_scene_auto = t["scene_buttons"].value_or(std::string("auto")) != "all";
        g_my_team = int(t["my_team"].value_or(int64_t(0))) == 1 ? 1 : 0;
        // 0.2.9 (dari FIFA Street pertama 0.1.51): bentuk HUD bawaan 16:9 (faktor 0,8 di layar 20:9). DUGAAN untuk FIFA Street 2: game pertama
        // TERUKUR sudah memampatkan 2D-nya sendiri untuk layar lebar (isi menu hanya 45% lebar bila dimampatkan lagi ke 4:3); disc FIFA Street 2
        // juga memuat data/hud/widescrn.big, jadi jalur layar lebar game ada. Bila terlalu lebar/sempit, ubah hud_aspect di layout.toml
        // (1.3333 = cara lama, 2.5 = mati). Berkas lama yang menyimpan 1.3333 dibaca 16:9 sekali (hud_aspect_v < 2).
        g_hud_aspect = t["hud_aspect_v"].value_or(int64_t(1)) >= 2
                           ? std::clamp(float(t["hud_aspect"].value_or(16.0 / 9.0)), 1.0f, 2.5f)
                           : 16.0f / 9.0f;
        g_xbox = false;  // 2026-12-18: CONTROL TYPE dihapus, selalu MODERN (pilihan "xbox" lama diabaikan)
        {
            std::string theme = t["button_theme"].value_or(std::string(kThemeIds[kThemeWhiteLine]));
            g_theme = kThemeWhiteLine;
            for (size_t i = 0; i < kThemeCount; i++)
                if (theme == kThemeIds[i]) g_theme = uint8_t(i);
        }
        int64_t version = t["version"].value_or(int64_t(1));
        // the places of the presets there were besides RACING are not its
        if (version < kOldestLayout || t["preset"].value_or(std::string("racing")) != "racing") return;
        for (size_t i = 0; i < kPlaces && t["xbox_version"].value_or(int64_t(0)) >= kXboxVersion; i++) {
            // the gear lever was hidden before: kRacing's until saved again
            std::string_view id = PlaceId(i);
            if (version < kLayoutVersion && id == "rstick") continue;
            const toml::table* p = t["controls"][PlaceId(i)].as_table();
            if (!p) continue;
            Place& pl = g_layout[i];
            pl.x = std::clamp(float((*p)["x"].value_or(double(pl.x))), 0.0f, 1.0f);
            pl.y = std::clamp(float((*p)["y"].value_or(double(pl.y))), 0.0f, 1.0f);
            pl.r = std::clamp(float((*p)["r"].value_or(double(pl.r))), 0.02f, 0.25f);
            pl.hidden = (*p)["hidden"].value_or(false) && Hideable(int(i));
            pl.alpha = std::clamp(float((*p)["alpha"].value_or(1.0)), 0.2f, 1.0f);
        }
        // 0.1.24: R2, R dan kedua stik menu pindah ke tempat baru; hanya yang masih hidden (belum pernah dipakai) ikut pindah
        if (t["menu_extras_version"].value_or(int64_t(0)) < 1)
            for (size_t i = 0; i < kPlaces; i++) {
                const int press = i < kButtonCount ? kButtons[i].press : -99;
                if ((IsStick(i) || press == kAnalogRT || press == kAnalogBlack) && g_layout[i].hidden) g_layout[i] = kRacing[i];
            }
        // the match look's places, saved beside the menus' ones; a file with none (or from before kMatchVersion) keeps kMatch's
        const int64_t saved_match = t["match_version"].value_or(int64_t(1));
        for (size_t i = 0; i < kPlaces && saved_match >= kOldestMatch; i++) {
            const toml::table* p = t["match_controls"][PlaceId(i)].as_table();
            if (!p) continue;
            Place& pl = g_layout_alt[i];
            pl.x = std::clamp(float((*p)["x"].value_or(double(pl.x))), 0.0f, 1.0f);
            pl.y = std::clamp(float((*p)["y"].value_or(double(pl.y))), 0.0f, 1.0f);
            pl.r = std::clamp(float((*p)["r"].value_or(double(pl.r))), 0.02f, 0.25f);
            pl.hidden = (*p)["hidden"].value_or(pl.hidden) && Hideable(int(i));
            pl.alpha = std::clamp(float((*p)["alpha"].value_or(1.0)), 0.2f, 1.0f);
        }
        if (saved_match < kMatchVersion)  // 12: SELECT was a hidden menu control before; it gets kMatch's place and shows
            for (size_t i = 0; i < kButtonCount; i++)
                if (kButtons[i].press == kBit + 5) g_layout_alt[i] = kMatch[i];
        // 16 (0.1.43): Y tidak lagi berdiri di tempat B; hanya yang masih menumpuk di B (tempat bawaan lama) ikut pindah
        if (saved_match < 16) {
            size_t yi = kButtonCount, bi = kButtonCount;
            for (size_t i = 0; i < kButtonCount; i++) {
                if (kButtons[i].press == kAnalogY) yi = i;
                if (kButtons[i].press == kAnalogB) bi = i;
            }
            if (yi < kButtonCount && bi < kButtonCount && std::fabs(g_layout_alt[yi].x - g_layout_alt[bi].x) < 0.01f &&
                std::fabs(g_layout_alt[yi].y - g_layout_alt[bi].y) < 0.01f)
                g_layout_alt[yi] = kMatch[yi];
        }
        // 15 (0.1.21): Turbo pindah ke bawah scoreboard; hanya yang masih di tempat bawaan lama (0.1392, 0.2148) ikut pindah,
        // posisi yang diatur sendiri oleh pengguna dibiarkan
        if (saved_match < 15)
            for (size_t i = 0; i < kButtonCount; i++)
                if (kButtons[i].press == kAnalogLT && std::fabs(g_layout_alt[i].x - 0.1392f) < 0.01f &&
                    std::fabs(g_layout_alt[i].y - 0.2148f) < 0.01f) {
                    g_layout_alt[i].x = kMatch[i].x;
                    g_layout_alt[i].y = kMatch[i].y;
                }
    } catch (...) {
    }
}

void SaveLayout() {
    // the active look's places are g_layout's, the other's g_layout_alt's
    const Layout& menus = g_look_match ? g_layout_alt : g_layout;
    const Layout& matches = g_look_match ? g_layout : g_layout_alt;
    toml::table controls, match_controls;
    for (size_t i = 0; i < kPlaces; i++) {
        const Place& p = menus[i];
        controls.insert(PlaceId(i),
                        toml::table{{"x", double(p.x)}, {"y", double(p.y)}, {"r", double(p.r)}, {"hidden", p.hidden},
                                    {"alpha", double(p.alpha)}});
        const Place& m = matches[i];
        match_controls.insert(PlaceId(i),
                              toml::table{{"x", double(m.x)}, {"y", double(m.y)}, {"r", double(m.r)}, {"hidden", m.hidden},
                                          {"alpha", double(m.alpha)}});
    }
    toml::table hud;
    for (size_t i = 0; i < game::kHudItems; i++)
        hud.insert(kHudIds[i], toml::table{{"x", double(g_hud[i].x)}, {"y", double(g_hud[i].y)}});
    toml::table menu;
    for (size_t i = 0; i < kMenuGroups; i++)
        menu.insert(kMenuIds[i],
                    toml::table{{"x", double(g_menu[i].x)}, {"y", double(g_menu[i].y)}, {"scale", double(g_menu[i].scale)}});
    toml::table t{{"version", kLayoutVersion}, {"preset", "racing"}, {"opacity", double(g_opacity)},
                  {"scale", double(g_scale)}, {"stick_mode", g_fixed_sticks ? "fixed" : "floating"}, {"stick_fixed_v", 1},
                  {"match_look", kMatchIds[g_match_mode.load()]}, {"match_version", kMatchVersion}, {"menu_extras_version", 1}, {"xbox_version", kXboxVersion},
                  {"scene_buttons", g_scene_auto.load() ? "auto" : "all"}, {"my_team", int64_t(g_my_team.load())}, {"hud_aspect", double(g_hud_aspect.load())}, {"hud_aspect_v", 2},
                  {"control_type", g_xbox.load() ? "xbox" : "modern"},
                  {"button_theme", kThemeIds[std::min<int>(g_theme.load(), kThemeCount - 1)]},
                  {"controls", controls}, {"match_controls", match_controls}, {"hud", hud}, {"menu", menu}};
    std::ofstream(LayoutFile()) << t << "\n";
}

// the match look's layout in g_layout while a match is on (or MATCH LAYOUT is ON), the menus' while not; not while the
// editor is open, which edits the layout it opened with
game::Scene SceneNow();
bool WantMatch() {
    uint8_t mode = g_match_mode;
    // 0.1.14: menu pause = adegan Sub/Menu (FrontScene), jadi bukan tampilan match walau InMatch() masih true dan MatchPaused() tidak melihatnya
    if (mode == 0) {
        const game::Scene sc = SceneNow();
        if (sc == game::Scene::Menu || sc == game::Scene::Sub) return false;
    }
    // 0.1.10 (permintaan pengguna): menu pause dan submenunya (Controller Layout, Options, dst.) memakai tampilan menu (D-pad, A B X Y), bukan match;
    // MatchPaused() saja tidak melihat submenu pause, jadi kedalaman pause dan menu FEng yang tampil juga dihitung
    return mode == 1 || (mode == 0 && game::InMatch() && !game::MatchPaused() && game::PauseDepth() <= 0 && !game::FeMenuShown());
}

void SyncLook() {
    if (g_editing) return;
    // 0.2.1: XBOX keeps its own layout in a match too (the whole console pad, not the match's round icons)
    bool want = WantMatch() && !g_xbox;
    if (want == g_look_match) return;
    std::swap(g_layout, g_layout_alt);
    g_look_match = want;
    g_selected = -1;
}

// the layout a reset (and a control's own size) goes back to: this look's
const Layout& Defaults() { return g_look_match ? kMatch : kRacing; }

void EnsureLayout() {
    if (!g_loaded) LoadLayout();
    SyncLook();
}

// 0.2.0: the editor's pages edit three separate layouts: MATCH = the match look's places (kMatch, [match_controls]),
// XBOX = the menus' look places (kRacing, [controls], what CONTROL TYPE = XBOX shows), MENU = g_menu's D-pad ([menu]).
// While the editor is open SyncLook does nothing, so the page swaps g_layout and g_layout_alt itself
void SetEditLook(bool match) {
    if (g_look_match == match) return;
    std::swap(g_layout, g_layout_alt);
    g_look_match = match;
}

void OpenEditor() {
    g_before = g_layout;
    g_before_alt = g_layout_alt;
    g_before_look_match = g_look_match;
    g_before_opacity = g_opacity;
    g_hud_before = g_hud;
    g_menu_before = g_menu;
    // 0.2.0.devbug44 (the player's request): no page buttons; the editor opens on the panel in use now: a match's, the XBOX
    // type's (0.2.1: no menu D-pad page any more)
    const bool match = !g_xbox;  // 0.2.1: TOUCHSCREEN edits the match controls, XBOX the console pad
    g_edit_menus = false;
    g_edit_xbox = g_xbox;
    SetEditLook(match);
    g_selected = -1;
    g_hud_selected = -1;
    g_editing = true;
}

// a menu of the game's that takes the FEng mouse (src/game/fe_mouse.cpp): a touch there is its pointer, and the
// pad's controls give way to it but for the settings gear
bool FeMenu() { return !g_editing && game::FeMenuShown(); }

constexpr float kTabAspect = 2.3f, kPillAspect = 2.1f, kPedalAspect = 0.6f;

// In a FEng menu the face buttons give way to the menu's own, labelled pills stacked low on the right, the dpad low
// on the left: each pill only while the screen shows its prompt, with its label ("DEFAULTS", the showcase's
// "ZOOM IN"); a screen prompting nothing keeps ENTER (A) and CLOSE (B), its way in and out when no tap reaches its
// accept (no highlighted item, a prompt that is not a mouse region)
int FePrompt(int press) {
    if (press >= kAnalogA && press <= kAnalogY) return press;
    if (press == kAnalogLT) return game::kFePromptLT;
    if (press == kAnalogRT) return game::kFePromptRT;
    return -1;
}
game::Scene SceneNow();
// 2026-12-18 (permintaan pengguna): in the front end's menus and submenus A, B, X and Y are on the screen again, in the
// line skin of a match, as a diamond low on the right (the D-pad stays low on the left)
bool MenuFace(size_t i) {
    if (i >= kButtonCount || g_editing) return false;
    const int p = kButtons[i].press;
    if (p < kAnalogA || p > kAnalogY) return false;
    const game::Scene s = SceneNow();
    // 0.1.13: di luar match, layar tanpa adegan khusus (logo NBA, dll.) juga memakai D-pad dan A B X Y MENU (yang diatur di halaman D-PAD Edit Layout)
    return s == game::Scene::Menu || s == game::Scene::Sub || (s == game::Scene::Off && !g_look_match);
}
// START and SELECT: beside the settings gear in every look and scene (the layout's hidden flag still hides them)
bool TopPill(int press) { return press == kBit + 4 || press == kBit + 5; }
std::string FeLabel(size_t i) {
    if (i >= kButtonCount || MenuFace(i)) return {};
    if (g_xbox && !g_editing) return {};  // 0.2.1: XBOX shows the console pad as it is, no menu pills
    const Button& b = kButtons[i];
    int prompt = FePrompt(b.press);
    if (MenuPreview()) {  // the editor's MENUS page: every face button and the triggers, as a menu labels them
        if (prompt < 0 || b.press == kAnalogLT || b.press == kAnalogRT) return {};  // 0.1.24: L2 dan R2 di halaman ini adalah tombol biasa
        if (b.press == kAnalogA || b.press == kAnalogB) return app::Ui(b.press == kAnalogA ? "ENTER" : "CLOSE");
        return b.label;
    }
    if (!FeMenu() || prompt < 0) return {};
    game::FePrompts p = game::CurrentFePrompts();
    if (b.press == kAnalogA || b.press == kAnalogB) {
        bool any = std::any_of(std::begin(p.shown), std::end(p.shown), [](bool s) { return s; });
        if (any && !p.shown[prompt]) return {};
        if (!p.label[prompt].empty()) return p.label[prompt];
        return app::Ui(b.press == kAnalogA ? "ENTER" : "CLOSE");
    }
    if (!p.shown[prompt]) return {};
    // triggers prompted with no label beside either are no prompt (the options screens' L1 and R1 images): the map's
    // and the showcase's have one at least
    if ((prompt == game::kFePromptLT || prompt == game::kFePromptRT) && p.label[game::kFePromptLT].empty() &&
        p.label[game::kFePromptRT].empty())
        return {};
    // the triggers zoom wherever they are prompted (the showcase, the world map): a label that is no action (the
    // map's L is followed by its zoom, "ZOOM 1.5X", its R by nothing) gives way to ZOOM OUT and ZOOM IN
    if (prompt == game::kFePromptLT || prompt == game::kFePromptRT) {
        auto action = [&](int i) {
            const std::string& l = p.label[i];
            return !l.empty() && std::none_of(l.begin(), l.end(), [](char c) { return c >= '0' && c <= '9'; });
        };
        if (!action(game::kFePromptLT) || !action(game::kFePromptRT))
            return app::Ui(prompt == game::kFePromptLT ? "ZOOM OUT" : "ZOOM IN");
    }
    return p.label[prompt].empty() ? std::string(b.label) : p.label[prompt];
}
bool FeFace(size_t i) { return !FeLabel(i).empty(); }
// A, B, X and Y in a FEng menu: their art as a pad's diamond low on the right, the prompt's label under each; the
// triggers, rarer (the map's and the showcase's zoom), stay labelled pills side by side above it
bool FeIcon(size_t i) { return FeFace(i) && kButtons[i].press >= kAnalogA && kButtons[i].press <= kAnalogY; }
// the dpad in a FEng menu: its buttons' steps from its middle (g_menu's) and their radius, in screen heights, times its
// size
constexpr float kFeDpadStep = 0.095f, kFeDpadR = 0.048f;  // 0.1.7: R is the pads' own half size (165 of 325 steps)
game::Scene SceneNow();
// 0.2.3 (permintaan pengguna 2026-12-16): D-pad grafiti kembali di menu depan dan submenu (TOUCHSCREEN). Sejak 0.2.3 sentuhan
// langsung pada baris/panah dimatikan, jadi D-pad inilah yang memilih; XBOX tetap memakai pad penuhnya (SceneNow = Off di sana)
bool FeDpad(size_t i) {
    if (i >= kButtonCount || g_xbox) return false;
    const int p = kButtons[i].press;
    if (p < kBit || p > kBit + 3) return false;
    if (MenuPreview()) return true;  // halaman D-PAD editor: tampil walau editor dibuka dari pertandingan
    const game::Scene s = SceneNow();
    // 0.1.13: di luar match, layar tanpa adegan khusus (logo NBA, dll.) juga memakai D-pad dan A B X Y MENU (yang diatur di halaman D-PAD Edit Layout)
    return s == game::Scene::Menu || s == game::Scene::Sub || (s == game::Scene::Off && !g_look_match);
}
// the diamond's buttons' steps from its middle and their radius; the triggers' pills a step and a half above it,
// either side of its middle
constexpr float kFeDiamondStep = 0.12f, kFeDiamondR = 0.05f;
constexpr float kFeDiamondTight = 0.8f;  // 0.1.25: jarak A B X Y dirapatkan (ukuran tombol tidak berubah)
constexpr float kFeTriggerR = 0.036f;
constexpr float kFeTextSize = 0.8f;  // the label's height over the pill's half height
// a pill's half width: its label's (ImGui's default font is monospaced, 7 of 13 pixels a letter) and some
float FeHalfWidth(const std::string& label, float hh) {
    return std::max(hh * kPillAspect, float(label.size()) * hh * kFeTextSize * 7.0f / 13.0f / 2.0f + hh * 0.7f);
}

// CINEMATIC MODE (src/game/cinematic.cpp) flies a camera on the pad: whatever the layout, the left half of the screen
// is a floating left stick (move) and the right half a floating right stick (look); the buttons stay (the pedals zoom,
// Black and White the height, Start the menu, B out)
bool Cinematic() { return !g_editing && game::CinematicActive(); }

// MATCH BUTTONS AUTO: the controls are there while X is a pass or a switch of player, that is while the player's
// movement state runs; a trick scene, a replay or a cut-scene shows none of them (the sticks, SPRINT, TRICK, START and
// the face buttons; the settings gear stays, the way back to the menus)
bool NoPlayButtons() { return g_look_match && !g_editing && RoleAuto() && !game::PlayActive(); }

// a replay shows A (return) and X (rewind) only, the game's own prompts there; a goal celebration shows nothing
bool ReplayButtonsOnly() { return NoPlayButtons() && game::ReplayHudUp(); }

// MENU BUTTONS AUTO: the front end's scene, Off when none applies (the editor, MENU BUTTONS = ALL, MATCH LAYOUT forced ON,
// a match: the match's own rules)
game::Scene SceneNow() {
    if (g_editing || !g_scene_auto || g_match_mode.load() == 1) return game::Scene::Off;
    const game::Scene s = game::FrontScene();
    // XBOX: the menus and submenus (and a match's pause menu) show the whole pad; the logos, films and the title keep theirs
    if (g_xbox && (s == game::Scene::Menu || s == game::Scene::Sub)) return game::Scene::Off;
    return s;
}

// the control SKIP (A) or START (Start) stands for in the bottom right corner, in the scene that has it
bool SceneCorner(size_t i) {
    if (i >= kButtonCount) return false;
    const game::Scene s = SceneNow();
    return s == game::Scene::Skip && kButtons[i].press == kAnalogA;  // 0.6.8: the title has no corner pill, a touch anywhere continues
}

// which controls a scene shows: the settings gear always; none in the logos; SKIP; START; dpad and A; dpad, A and B (the
// layout's own hidden flag still hides a menu control the player turned off)
bool SceneShown(size_t i, game::Scene s) {
    const Button& b = kButtons[i];
    if (b.keep) return true;
    const int p = b.press;
    switch (s) {
        case game::Scene::Clean: return false;
        case game::Scene::Skip: return p == kAnalogA;
        case game::Scene::Start: return false;  // 0.6.8: touch anywhere (FingerDown/FingerUp), the gear stays (keep)
        // 0.6.20 (the player's request): the menus can be touched now, so A and B are gone from the screen; only the dpad
        // stays. A tap presses A, the hint bar's words press B/X/Y (HintAt)
        case game::Scene::Menu: return FeDpad(i) || MenuFace(i) || MenuExtraOn(i);  // 0.2.3: the graffiti D-pad is back (the big A Select strip is drawn apart)
        case game::Scene::Sub: return FeDpad(i) || MenuFace(i) || MenuExtraOn(i);
        default: return true;
    }
}

bool ButtonShown(size_t i) {
    const Button& b = kButtons[i];
    // no car to reset
    if (b.press == kResetCar) return false;
    // BLACK and WHITE: the XBOX type's, and never in a match's look
    // 0.1.24: L dan R (White, Black) ada di menu (bila di-unhide), tidak pernah di match
    if (XboxOnly(b.press) && !XboxPreview() && g_look_match) return false;
    // 0.1.6: a match has no SPRINT (RT) or TRICK (LT) button: the left stick sprints, the SKILL pad is Dpad + L
    if (g_look_match && !XboxPreview() && MatchGone(b.press)) return false;
    if (g_editing) {
        if (MenuPreview()) return FeDpad(i) || (b.press >= kAnalogA && b.press <= kAnalogY) || MenuExtra(i);  // MENU: D-pad, A B X Y menu (0.1.10), L R L2 R2 L3 R3 (0.1.24)
        // XBOX: the full controller, including BLACK and WHITE; the gear outside a match stands where kMatch puts it
        if (XboxPreview()) return b.press != kPanel;
        // MATCH (0.2.0, whatever CONTROL TYPE is): the match's controls only: A B X Y, START and the settings gear
        return (b.press >= kAnalogA && b.press <= kAnalogY) || b.press == kAnalogLT || b.press == kAnalogRT || b.press == kBit + 6 ||
               b.press == kBit + 4 || b.press == kBit + 5 || b.press == kPanel;
    }
    // START and SELECT stand beside the gear whatever the scene (2026-12-18)
    // 0.1.7 (permintaan pengguna 2026-12-18): di luar match hanya D-pad + A B X Y (dan roda gigi pengaturan); START dan SELECT hanya di match
    // 0.1.8 (permintaan pengguna): START dan BACK bawaan di match dan di menu (kembali seperti sebelum 0.1.7); tempatnya milik tata letak match
    if (TopPill(b.press)) {
        if (g_look_match) return !g_layout[i].hidden;
        const game::Scene sc = SceneNow();
        return (sc == game::Scene::Off || sc == game::Scene::Menu || sc == game::Scene::Sub) && !g_layout_alt[i].hidden;
    }
    if (const game::Scene s = SceneNow(); s != game::Scene::Off) return SceneShown(i, s);
    if (FeFace(i) || FeDpad(i)) return true;
    if (g_layout[i].hidden && !b.keep) return false;  // the settings gear is never hidden
    if (FeMenu() && !g_xbox) return b.keep;  // the settings gear alone (0.2.1: XBOX keeps its whole pad)
    if (NoPlayButtons() && !b.keep) {
        // SPRINT, TRICK, START, B, Y: all but the settings gear; in a replay A and X stay
        return false;  // 0.6.29: a replay is touched on the game's own X and A prompts (ReplayZoneAt), no buttons over them
    }
    return true;
}

// the control the settings' BUTTON rows adjust, while the panel is open and one of them changed a moment ago
bool AdjustPreview(size_t i) {
    return app::MenuOpen() && i == g_adjust && NowMs() - g_adjust_ms < kAdjustShownMs;
}

// ---- the controls' art (tools/touch_art.py, the APK's assets/touch): glass on clear, in ImGui's font atlas, so the
// draw lists draw it with no texture of their own. A face button's and a pedal's carry the pad's letter in a badge
// over the body
struct Art {
    const char* name;
    float body;  // the body's height over the image's width, the badge left out
    int rect = -1;  // the atlas' custom rect, -1 while not loaded
    float aspect = 1;  // the image's height over its width
    ImVec2 uv0, uv1;
};
Art g_art[] = {{"a", 1.0f},     {"b", 1.0f},     {"x", 1.0f},          {"y", 1.0f},
               {"lt", 0.453f},  {"rt", 0.453f}, {"start", 1.0f},
               {"back", 1.0f},  {"up", 1.0f},    {"down", 1.0f},       {"left", 1.0f},
               {"right", 1.0f}, {"stick_ring", 1.0f}, {"stick_knob", 1.0f},
               {"stick_shift", 1.66f}, {"reset_car", 1.0f}, {"l3", 1.0f}, {"r3", 1.0f},
               // the match look (tools/ref_art.py: cut from the player's reference picture; m_lt, m_start and m_gear are made from its pieces in the same script): bubbles, then pills (their height over their width; m_sprint is cut centred on the pill), then the
               // sticks' rings and knobs, the SKILL stick's own
               {"m_a", 1.0f}, {"m_b", 1.0f}, {"m_x", 1.0f}, {"m_y", 1.0f},
               {"m_sprint", 0.4030f}, {"m_lt", 0.4030f}, {"t_white", 1.0f}, {"t_green", 1.0f}, {"t_yellow", 1.0f}, {"t_red", 1.0f}, {"m_start", 1.0f}, {"m_gear", 1.0f},
               // a replay's two prompts: glass circles with the letter (tools/glass_art.py replay)
               {"r_a", 1.0f}, {"r_x", 1.0f},
               // the front end's SKIP (a film) and START (the title): SPRINT's pill with another word (tools/ref_art.py)
               {"m_skip", 0.4030f}, {"m_press", 0.4030f},
               // the same face buttons and SKILL stick without the ball (Switch, Tackle, Skill, Intercept; BLOCK)
               {"d_a", 1.0f}, {"d_b", 1.0f}, {"d_x", 1.0f}, {"d_y", 1.0f}, {"d_rs_ring", 1.0f},
               {"m_stick_ring", 1.0f}, {"m_stick_knob", 1.0f}, {"m_rs_ring", 1.0f}, {"m_rs_knob", 1.0f},
               // 0.6.39: the game's own hints "A Accept" and "A Select", cut from the player's screenshots (paper edge feathered)
               {"h_accept", 1.0f}, {"h_select", 1.0f}, {"h_select_bar", 1.0f},  // 0.2.5: h_select_bar = A Select without the paper, for a free slot in the bar (tools/bar_select_inbar_art.py)
               // 0.6.46: the player's own "B Back" and "A Select" strips
               {"menu_back", 1.0f}, {"menu_select", 1.0f},
               // 0.6.48: the settings panel's picture (src/common/menu.cpp)
               {"set_bg", 1.0f}, {"set_parts", 1.0f},  // tools/panel_art.py
               // 0.1.6: MODERN's dpad, the player's graffiti stone pads (cut from his picture; dp_center is the disc between)
               {"dp_up", 1.0f}, {"dp_down", 1.0f}, {"dp_left", 1.0f}, {"dp_right", 1.0f}, {"dp_center", 1.0f},
               // 0.2.3: D-pad menu MODERN, satu gambar utuh (tools/modern_art.py)
               {"md_dpad", 1.0f},
               // 0.2.7: tema WHITE LINE untuk MODERN (tools/whiteline_art.py): wl_ = menyerang, wld_ = bertahan
               {"wl_a", 1.0f}, {"wl_b", 1.0f}, {"wl_x", 1.0f}, {"wl_y", 1.0f},
               {"wld_a", 1.0f}, {"wld_b", 1.0f}, {"wld_x", 1.0f}, {"wld_y", 1.0f},
               {"wl_stick_ring", 1.0f}, {"wl_stick_knob", 1.0f}, {"wl_rs_ring", 1.0f}, {"wld_rs_ring", 1.0f}, {"wl_rs_knob", 1.0f},
               {"wl_sprint", 0.4030f}, {"wl_lt", 0.4030f}, {"wl_skip", 0.4030f}, {"wl_press", 0.4030f},
               {"wl_start", 1.0f}, {"wl_gear", 1.0f}, {"wl_dpad", 1.0f},
               // 2026-12-18: START outside a match (the Xbox menu icon) and SELECT (the Xbox view icon), tools/whiteline_pad_icons.py
               {"wl_start_x", 1.0f}, {"wl_select", 1.0f},
               // 0.2.7: THEME CUSTOM, cut from the player's one picture by the activity (importTheme); read from custom_theme/ in the
               // settings folder, not the APK (LoadArt). Missing files simply leave these unloaded
               {"cl_a", 1.0f}, {"cl_b", 1.0f}, {"cl_x", 1.0f}, {"cl_y", 1.0f},
               {"cl_stick_ring", 1.0f}, {"cl_stick_knob", 1.0f}, {"cl_rs_ring", 1.0f}, {"cl_rs_knob", 1.0f},
               {"cld_a", 1.0f}, {"cld_b", 1.0f}, {"cld_x", 1.0f}, {"cld_y", 1.0f}, {"cld_rs_ring", 1.0f},  // the defence picture
               {"cl_dpad", 1.0f},  // 0.2.7: the D-pad picture (a third image, cut by importThemeDpad)
               // 0.1.11: gambar MENU tema WHITE LINE = gambar Xbox Classic pengguna (tools/xbox_classic_art.py): D-pad utuh dan A B X Y di menu/pause
               {"xc_a", 1.0f}, {"xc_b", 1.0f}, {"xc_x", 1.0f}, {"xc_y", 1.0f}, {"xc_dpad", 1.0f},
               // 0.2.10: overlay FPS, dua versi (tools/perf_panel_art.py): pelat dan judul STREET 2, "Prdn." SIMPLE
               {"perf_st_plate", 1.0f}, {"perf_st_name", 1.0f}, {"perf_st_brand", 1.0f}, {"perf_sm_brand", 1.0f}};

const Art* FindArt(std::string_view name) {
    for (const Art& a : g_art)
        if (a.rect >= 0 && name == a.name) return &a;
    return nullptr;
}

// 0.2.7: the art of the chosen MODERN theme for a skin name (m_*, d_*): WHITE LINE swaps in its own picture where it has one,
// every other theme (and XBOX) keeps the name's own
const Art* SkinArt(std::string_view name) {
    if (g_theme.load() == kThemeCustom) {
        // the player's picture has the face buttons and the sticks (attack and defence use the same picture); the pills, the
        // pause sphere and the gear are WHITE LINE's, so a custom theme still has a whole set
        static const std::pair<std::string_view, std::string_view> kCustom[] = {
            {"m_a", "cl_a"}, {"m_b", "cl_b"}, {"m_x", "cl_x"}, {"m_y", "cl_y"},
            {"d_a", "cld_a"}, {"d_b", "cld_b"}, {"d_x", "cld_x"}, {"d_y", "cld_y"},  // the defence picture, else the attack one
            {"d_a", "cl_a"}, {"d_b", "cl_b"}, {"d_x", "cl_x"}, {"d_y", "cl_y"},
            {"m_stick_ring", "cl_stick_ring"}, {"m_stick_knob", "cl_stick_knob"}, {"m_rs_ring", "cl_rs_ring"},
            {"d_rs_ring", "cld_rs_ring"}, {"d_rs_ring", "cl_rs_ring"}, {"m_rs_knob", "cl_rs_knob"},
            {"md_dpad", "cl_dpad"}};  // 0.2.7: the player's D-pad picture, else WHITE LINE's (below)
        for (const auto& [from, to] : kCustom)
            if (name == from)
                if (const Art* a = FindArt(to)) return a;
    }
    // WHITE LINE (2026-12-18: the only built-in look, also what a CUSTOM theme falls back to for what it has no picture of)
    static const std::pair<std::string_view, std::string_view> kWhiteLine[] = {
        {"m_a", "wl_a"}, {"m_b", "wl_b"}, {"m_x", "wl_x"}, {"m_y", "wl_y"},
        {"d_a", "wld_a"}, {"d_b", "wld_b"}, {"d_x", "wld_x"}, {"d_y", "wld_y"},
        {"m_stick_ring", "wl_stick_ring"}, {"m_stick_knob", "wl_stick_knob"}, {"m_rs_ring", "wl_rs_ring"},
        {"d_rs_ring", "wld_rs_ring"}, {"m_rs_knob", "wl_rs_knob"},
        {"m_sprint", "wl_sprint"}, {"m_lt", "wl_lt"}, {"m_skip", "wl_skip"}, {"m_press", "wl_press"},
        {"m_start", "wl_start"}, {"m_gear", "wl_gear"}, {"md_dpad", "wl_dpad"}};
    for (const auto& [from, to] : kWhiteLine)
        if (name == from)
            if (const Art* a = FindArt(to)) return a;
    return FindArt(name);
}

// a control's art: by its id, the dpad's by its direction; nullptr to draw it as before
// level turbo sekarang: dari jari yang menahan tombolnya, kalau tidak ada dari sisa sesudah dilepas (g_lock dipegang)
uint8_t TurboLevel() {
    for (const Finger& f : g_fingers)
        if (f.role == Role::Button && kButtons[f.button].press == kAnalogLT) return f.turbo;
    return NowMs() < g_turbo_until ? g_turbo_latch : 0;
}

// 0.1.12 (permintaan pengguna): di luar match (menu, pause, layar logo, Edit Layout halaman D-PAD) D-pad dan A B X Y memakai gambar Xbox Classic,
// di layar mana pun; hanya gerigi, START dan SELECT tetap white line. CUSTOM memakai gambar pengguna. Match memakai white line attack/defense.
bool MenuSkin() { return (!g_look_match || MenuPreview()) && g_theme.load() != kThemeCustom; }

const Art* ArtOf(size_t i) {
    // the menus' own controls (a prompt's A B X Y, LT, RT) stay the plain buttons with their labels
    if (i >= kButtonCount || (FeFace(i) && !(FeIcon(i) && MenuSkin() && FindArt("xc_a")))) return nullptr;
    if (SceneCorner(i)) return SkinArt(SceneNow() == game::Scene::Skip ? "m_skip" : "m_press");
    std::string_view id = kButtons[i].id;
    // the settings gear is the liquid glass sphere everywhere (0.6.2), not only in a match
    if (id == "panel" && !g_editing) return SkinArt("m_gear");
    // 2026-12-18: SELECT is the Xbox view icon in a circle; START outside a match the Xbox menu icon (in a match, the pause sphere below)
    if (id == "back")
        if (const Art* a = FindArt("wl_select")) return a;
    if (id == "start" && !g_look_match)
        if (const Art* a = FindArt("wl_start_x")) return a;
    if (MenuSkin() && (id == "a" || id == "b" || id == "x" || id == "y"))
        if (const Art* a = FindArt(id == "a" ? "xc_a" : id == "b" ? "xc_b" : id == "x" ? "xc_x" : "xc_y")) return a;
    if (id.starts_with("dpad_") && MenuSkin())
        if (const Art* a = FindArt("xc_dpad")) return a;  // satu gambar untuk keempat bantalan (digambar sekali per frame)
    if (MenuFace(i)) {
        if (g_theme.load() != kThemeCustom)  // gambar menu: Xbox Classic (CUSTOM memakai gambar pengguna)
            if (const Art* a = FindArt(id == "a" ? "xc_a" : id == "b" ? "xc_b" : id == "x" ? "xc_x" : "xc_y")) return a;
        return SkinArt(id == "a" ? "m_a" : id == "b" ? "m_b" : id == "x" ? "m_x" : "m_y");
    }
    if (id.starts_with("dpad_")) {
        id.remove_prefix(5);
        {  // 0.2.0 (the player's request): the graffiti pads (with the FIFA Street 2 disc between) in every layout, XBOX too
            static const std::pair<std::string_view, std::string_view> kPads[] = {
                {"up", "dp_up"}, {"down", "dp_down"}, {"left", "dp_left"}, {"right", "dp_right"}};
            for (const auto& [from, to] : kPads)
                if (id == from) return FindArt(to);
        }
    }
    if (g_look_match && !XboxPreview()) {  // a match's liquid art where there is one: the face buttons, SPRINT (RT), LT, Start
        const bool def = g_defending.load();  // the buttons' words without the ball
        const uint8_t turbo = id == "lt" && !g_editing ? TurboLevel() : 0;  // level 0 = t_white (bawaan), 1 = kuning, 2 = merah
        std::string_view m = id == "lt" ? (turbo == 2 ? "t_red" : turbo == 1 ? "t_yellow" : "t_white") : id == "start" ? "m_start"
                             : id == "panel" ? "m_gear"
                             : id == "a" ? (def ? "d_a" : "m_a") : id == "b" ? (def ? "d_b" : "m_b")
                             : id == "x" ? (def ? "d_x" : "m_x") : id == "y" ? (def ? "d_y" : "m_y") : "";
        // a replay: A (return) and X (rewind) are plain glass circles with their letter, green and blue as the game's own
        if ((id == "a" || id == "x") && game::ReplayHudUp() && !g_editing && RoleAuto()) m = id == "a" ? "r_a" : "r_x";
        if (!m.empty()) return SkinArt(m);
    }
    return FindArt(id);
}

// the art's body centred on c, hh its half height, the badge above it; turned by angle radians about c
void DrawArt(ImDrawList* dl, const Art& a, ImVec2 c, float hh, ImU32 tint, float angle = 0) {
    float hw = hh / a.body;
    float top = hh - 2 * hw * a.aspect;  // from c, the badge's top
    ImVec2 corner[4] = {{-hw, top}, {hw, top}, {hw, hh}, {-hw, hh}};
    float s = std::sin(angle), k = std::cos(angle);
    for (ImVec2& p : corner) p = ImVec2(c.x + p.x * k - p.y * s, c.y + p.x * s + p.y * k);
    dl->PrimReserve(6, 4);
    dl->PrimQuadUV(corner[0], corner[1], corner[2], corner[3], a.uv0, ImVec2(a.uv1.x, a.uv0.y), a.uv1,
                   ImVec2(a.uv0.x, a.uv1.y), tint);
}

// MODERN's menu dpad as tools/dpad_art.py cut it from tools/ref/dpad_graffiti.png: each piece's centre from the disc's
// and its half width and height, in the picture's pixels; a pad's centre is kDpadRefStep from the disc's, which is
// kFeDpadStep on screen, so the pieces fit together exactly as in the picture
struct DpadPiece {
    const char* name;
    float dx, dy, hw, hh;
};
constexpr DpadPiece kDpadPieces[] = {{"dp_center", 0.0f, 0.0f, 182.5f, 183.0f},  {"dp_left", -325.5f, 0.0f, 164.0f, 165.0f},
                                     {"dp_right", 326.0f, 0.0f, 164.5f, 165.0f},  {"dp_down", 0.5f, 325.0f, 165.0f, 164.0f},
                                     {"dp_up", 0.5f, -325.0f, 165.0f, 164.0f}};
constexpr float kDpadRefStep = 325.0f;

// the art stretched over a box, its true shape when hw:hh is its own
void DrawArtBox(ImDrawList* dl, const Art& a, ImVec2 c, float hw, float hh, ImU32 tint) {
    dl->PrimReserve(6, 4);
    dl->PrimQuadUV(ImVec2(c.x - hw, c.y - hh), ImVec2(c.x + hw, c.y - hh), ImVec2(c.x + hw, c.y + hh), ImVec2(c.x - hw, c.y + hh),
                   a.uv0, ImVec2(a.uv1.x, a.uv0.y), a.uv1, ImVec2(a.uv0.x, a.uv1.y), tint);
}

ImU32 ArtTint(bool on, int fade);
ImVec2 MenuCentre(int g);
// one piece of the dpad where the picture has it, a pressed pad a little in; false if it isn't one or has no art
bool DrawDpadPiece(ImDrawList* dl, std::string_view name, bool on, int fade) {
    const Art* art = FindArt(name);
    if (!art) return false;
    for (const DpadPiece& p : kDpadPieces) {
        if (name != p.name) continue;
        const MenuPlace& m = g_menu[kMenuDpad];
        float u = kFeDpadStep * m.scale * Height() / kDpadRefStep, k = on ? 0.92f : 1.0f;
        ImVec2 c = MenuCentre(kMenuDpad);
        DrawArtBox(dl, *art, ImVec2(c.x + p.dx * u, c.y + p.dy * u), p.hw * u * k, p.hh * u * k, ArtTint(on, fade));
        return true;
    }
    return false;
}

// a control's place: its layout's, or the FEng menus' own for a face button, a trigger and the dpad
Place PlaceOf(size_t i) {
    float h = Height(), w = std::max(Width(), 1.0f);
    if (i < kButtonCount && FeFace(i)) {
        // A bottom, B right, X left, Y top, as on the pad; LT left and RT right above
        constexpr float kStep[game::kFePromptCount][2] = {{0, 1}, {1, 0}, {-1, 0}, {0, -1}, {-0.9f, -2.3f}, {0.9f, -2.3f}};
        const float* s = kStep[FePrompt(kButtons[i].press)];
        const MenuPlace& m = g_menu[kMenuDiamond];
        float x = w - (m.x - s[0] * kFeDiamondStep * kFeDiamondTight * m.scale) * h;
        return {x / w, m.y + s[1] * kFeDiamondStep * kFeDiamondTight * m.scale, (FeIcon(i) ? kFeDiamondR : kFeTriggerR) * m.scale};
    }
    if (MenuFace(i)) {  // A bottom, B right, X left, Y top, as on the pad
        constexpr float kStep[4][2] = {{0, 1}, {1, 0}, {-1, 0}, {0, -1}};
        const float* s = kStep[kButtons[i].press];
        const MenuPlace& m = g_menu[kMenuDiamond];
        float x = w - (m.x - s[0] * kFeDiamondStep * kFeDiamondTight * m.scale) * h;
        return {x / w, m.y + s[1] * kFeDiamondStep * kFeDiamondTight * m.scale, kFeDiamondR * m.scale};
    }
    if (FeDpad(i)) {
        constexpr float kStep[4][2] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};  // up, down, left, right
        const float* s = kStep[kButtons[i].press - kBit];
        const MenuPlace& m = g_menu[kMenuDpad];
        return {(m.x + s[0] * kFeDpadStep * m.scale) * h / w, m.y + s[1] * kFeDpadStep * m.scale, kFeDpadR * m.scale};
    }
    if (SceneCorner(i)) return {kSceneCornerX, kSceneCornerY, kSceneCornerR};  // SKIP and START: the bottom right corner
    // outside a match the gear stands where the match look puts it, in the top right corner (0.6.2)
    // 2026-12-18: and so do START and SELECT beside it, at the match layout's places (the player's, once edited)
    if (i < kButtonCount && (kButtons[i].press == kPanel || TopPill(kButtons[i].press)) && !g_look_match && !g_editing)
        return g_layout_alt[i];
    return g_layout[i];
}

void Centre(size_t i, float& cx, float& cy) {
    Place p = PlaceOf(i);
    cx = p.x * Width();
    cy = p.y * Height();
}

float Radius(size_t i) { return PlaceOf(i).r * g_scale * Height(); }

bool Pedal(size_t) { return false; }  // the triggers are plain tabs

// a control's shape: the triggers are pedals
Shape ShapeOf(size_t i) {
    if (FeIcon(i)) return Shape::Round;
    if (FeFace(i)) return Shape::Pill;
    if (const Art* a = ArtOf(i)) return a->body == 1.0f ? Shape::Round : Shape::Pedal;  // a pedal's art: its own size
    return Pedal(i) ? Shape::Pedal : kButtons[i].shape;
}

// a control's half width and half height, pixels
void Extent(size_t i, float& hw, float& hh) {
    hh = Radius(i);
    if (FeIcon(i)) {
        hw = hh;
        return;
    }
    if (std::string label = FeLabel(i); !label.empty()) {
        hw = FeHalfWidth(label, hh);
        return;
    }
    if (const Art* a = ArtOf(i)) {
        hw = hh / a->body;
        return;
    }
    Shape s = i < kButtonCount ? ShapeOf(i) : Shape::Round;
    hw = hh * (s == Shape::Tab ? kTabAspect : s == Shape::Pill ? kPillAspect : s == Shape::Pedal ? kPedalAspect : 1.0f);
}

// the editor's bar at the top: Reset, smaller and bigger for the picked control, hide or show it, the race's or the
// menus' controls to edit, Cancel, Done, in screen shares
constexpr const char* kBarLabels[] = {"RESET", "-", "+", "HIDE", "CANCEL", "DONE"};
enum { kBarReset, kBarSmaller, kBarBigger, kBarHide, kBarCancel, kBarDone, kBarCount };
constexpr float kBarY = 0.17f, kBarH = 0.09f, kBarW = 0.13f, kBarGap = 0.02f;
constexpr float kBarSizeW = 0.07f;                       // the - and + buttons
constexpr float kMinRadius = 0.02f, kMaxRadius = 0.25f;  // a control's own radius, in screen heights
constexpr float kSizeStep = 1.1f;                        // a tap on - or +

float BarWidth(int i) { return i == kBarSmaller || i == kBarBigger ? kBarSizeW : kBarW; }

// the bar's button under a point, -1 for none
int BarAt(float x, float y, float rect[4] = nullptr, int which = -1) {
    float w = Width(), h = Height();
    float total = (kBarCount - 1) * kBarGap;
    for (int i = 0; i < kBarCount; i++) total += BarWidth(i);
    float left = 0.5f - total / 2;
    for (int i = 0; i < kBarCount; i++) {
        float x0 = left * w, y0 = kBarY * h;
        float x1 = x0 + BarWidth(i) * w, y1 = y0 + kBarH * h;
        left += BarWidth(i) + kBarGap;
        if (i == which && rect) {
            rect[0] = x0, rect[1] = y0, rect[2] = x1, rect[3] = y1;
            return i;
        }
        if (which < 0 && x >= x0 && x <= x1 && y >= y0 && y <= y1) return i;
    }
    return -1;
}

// 0.2.3 (permintaan pengguna 2026-12-16): tombol ganti halaman di bawah RESET, D-PAD (posisi D-pad menu) <-> ANALOG
// (kontrol pertandingan). Hanya MODERN; XBOX sudah mengatur D-pad-nya di halaman XBOX.
ImVec4 PageButtonRect() {
    float r[4];
    BarAt(0, 0, r, kBarReset);
    const float y0 = r[3] + Height() * 0.025f;
    return ImVec4(r[0], y0, r[2], y0 + kBarH * Height());
}
bool PageButtonHit(float x, float y) {
    if (g_edit_xbox) return false;
    const ImVec4 r = PageButtonRect();
    return x >= r.x && x <= r.z && y >= r.y && y <= r.w;
}

void ResetLayout() {
    // 0.2.0: RESET puts back only the page being edited
    if (MenuPreview()) {
        g_menu = kMenuDefaults;
        for (size_t i = 0; i < kPlaces; i++)  // 0.1.24: L R L2 R2 L3 R3 dan stik kembali ke tempat dan keadaan hidden bawaan
            if (IsStick(i) || MenuExtra(i)) g_layout[i] = kRacing[i];
    } else {
        g_layout = Defaults();
    }
    g_hud = {};
    PublishHud();
    g_selected = -1;
    g_hud_selected = -1;
}

void CloseEditor(bool keep) {
    if (keep) {
        SaveLayout();
    } else {
        // both looks as the editor opened: g_before is the look g_before_look_match names, g_before_alt the other
        SetEditLook(g_before_look_match);
        g_layout = g_before;
        g_layout_alt = g_before_alt;
        g_opacity = g_before_opacity;
        g_hud = g_hud_before;
        g_menu = g_menu_before;
        PublishHud();
    }
    g_selected = -1;
    g_hud_selected = -1;
    g_edit_menus = false;
    g_edit_xbox = false;
    g_editing = false;
}

// the button under a point, kButtonCount for none
size_t HitButton(float x, float y) {
    // the nearest control that holds the point (in its own sizes): the match's face buttons sit close, and the first
    // in the list took a touch meant for its neighbour
    size_t best = kButtonCount;
    float best_d = 1e9f;
    for (size_t i = 0; i < kButtonCount; i++) {
        if (!ButtonShown(i)) continue;
        float cx, cy, hw, hh;
        Centre(i, cx, cy);
        Extent(i, hw, hh);
        float d = -1;
        if (ShapeOf(i) == Shape::Round) {
            float r = hh * 1.25f;  // a little slack around the drawn circle
            // a match bubble's art is wider than the bubble (its badge): the touch is the bubble's and its badge's
            if (g_look_match && kButtons[i].press >= kAnalogA && kButtons[i].press <= kAnalogY && ArtOf(i)) r *= 0.8f;
            float d2 = (x - cx) * (x - cx) + (y - cy) * (y - cy);
            if (d2 <= r * r) d = std::sqrt(d2) / hh;
        } else if (std::fabs(x - cx) <= hw + hh * 0.2f && std::fabs(y - cy) <= hh * 1.2f) {
            d = std::max(std::fabs(x - cx) / std::max(hw, 1.0f), std::fabs(y - cy) / std::max(hh, 1.0f));
        }
        if (d >= 0 && d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

// a stick's deflection from where the finger came down, its radius the stick's
void StickOf(const Finger& f, float& x, float& y, size_t stick = kStick) {
    float r = Radius(stick);
    float dx = (f.x - f.x0) / r, dy = (f.y - f.y0) / r;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len > 1) {
        dx /= len;
        dy /= len;
    }
    x = dx;
    y = -dy;
}

void UpdateStick(const Finger& f) {
    float x = 0, y = 0;
    StickOf(f, x, y);
    // Make small thumb movements register more clearly without changing the maximum travel.
    // Sprint uses g_stick_reach below, not this boosted output.
    g_stick_reach = std::min(1.0f, std::hypot(x, y));
    constexpr float kMoveResponse = 0.65f;
    const float response = g_stick_reach > 0.0001f
        ? std::pow(g_stick_reach, kMoveResponse) / g_stick_reach : 0.0f;
    g_stick_x = x * response;
    g_stick_y = y * response;
}

// 0.1.6 (the player's request): in a match the left stick sprints by itself once pushed out past kSprintOn of its reach
// (until it falls back under kSprintOff), the same as RT; a pad's own R (RT) still sprints with the stick.
// The right stick is the game's right stick again, analog only. The SKILL button (Y) takes the game's skill combos by
// gesture (the player's list, 2026-12-11):
//   tap (no swipe, any duration)   Y on the lift: a random trick
//   swipe up                       LT + Dpad up: the "Top O' The World" taunt
//   swipe down                     Dpad down: a basic taunt
//   swipe left                     White (LB) + Y: juggling; the right stick then also holds Black (RB)
//   swipe right                    LT + RT + Y: the Signature Move
// A swipe's combo lasts while the finger is down, and kYPulseMs past the lift so a quick flick still reaches the game.
// 0.1.9 (clarification): sprint must be harder to activate; require a near-maximum stick push.
constexpr float kSprintOn = 0.985f, kSprintOff = 0.96f, kSkillSwipe = 0.6f;
constexpr uint64_t kYPulseMs = 90;
constexpr bool kSportGestures = false;  // NBA: Y tombol biasa, turbo lewat LT/RT (gestur di atas milik game olahraga; tidak dipakai Burnout 3)
enum { kSkillNone = -1, kSkillUp = 0, kSkillDown = 1, kSkillLeft = 2, kSkillRight = 3 };

// the touch screen's match controls: the play itself, no menu, scene, cinematic or editor over it
bool MatchPlayTouch() { return g_look_match && !g_editing && !FeMenu() && !Cinematic() && SceneNow() == game::Scene::Off; }

// the direction of a finger's swipe off the SKILL button (Y), kSkillNone while it is within the swipe reach
int SkillDir(const Finger& f) {
    const float dx = f.x - f.x0, dy = f.y - f.y0;
    if (!f.y_swiped || std::hypot(dx, dy) < Radius(f.button) * kSkillSwipe) return kSkillNone;
    if (std::fabs(dx) > std::fabs(dy)) return dx < 0 ? kSkillLeft : kSkillRight;
    return dy < 0 ? kSkillUp : kSkillDown;  // the screen's y is down
}

// what the finger on the SKILL button (Y) is doing; the latched swipe flag lives on the Finger (Recount sets it)
struct SkillPad {
    bool held = false;     // a finger is on Y in a match's play
    int dir = kSkillNone;  // the swipe's direction, also for kYPulseMs after the lift
};
SkillPad SkillNow() {
    SkillPad p;
    if (!kSportGestures || !MatchPlayTouch()) return p;
    for (const Finger& f : g_fingers) {
        if (f.role != Role::Button || kButtons[f.button].press != kAnalogY) continue;
        p.held = true;
        p.dir = SkillDir(f);
        return p;
    }
    if (NowMs() < g_skill_until) p.dir = g_skill_dir;
    return p;
}

// whether RT is held in a match, from the touch sprint or a pad's R: the SPRINT word on the screen (set in Apply)
static bool g_sprint_label = false;

bool Sprinting() {
    static bool on = false;
    const float len = g_stick_reach;
    on = len >= kSprintOn || (on && len >= kSprintOff);
    return on;
}

// FLOATING: the left stick's zone is the side of the screen it is placed on, kStickZone of the width at least and out
// to its place's reach, so a stick moved in the editor still takes the touches where it is drawn
bool InStickZone(float x) {
    float w = Width(), cx = g_layout[kStick].x * w, reach = Radius(kStick) * kFixedReach;
    if (g_layout[kStick].x <= 0.5f) return x < std::max(w * kStickZone, cx + reach);
    return x > std::min(w * (1 - kStickZone), cx - reach);
}

// FIXED sticks: the one a touch came down near, its deflection from the centre; kPlaces for none
size_t FixedStickAt(float x, float y) {
    for (size_t s : {kStick, kRStick}) {
        if (g_layout[s].hidden) continue;
        float cx = g_layout[s].x * Width(), cy = g_layout[s].y * Height(), r = Radius(s) * kFixedReach;
        if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r) return s;
    }
    return kPlaces;
}

// a control held past its going (a menu's ENTER into the loading screen that follows) is let go: an A landing on a
// loading screen crashed it
void Recount() {
    std::fill(std::begin(g_pressed), std::end(g_pressed), false);
    bool stick = false, rstick = false;
    for (const Finger& f : g_fingers) {
        if (f.role == Role::Button && ButtonShown(f.button)) g_pressed[f.button] = true;
        if (f.role == Role::Replay && ReplayButtonsOnly()) g_pressed[f.button] = true;
        if (f.role == Role::Stick) stick = true;
        if (f.role == Role::Look) rstick = true;
    }
    if (!stick) g_stick_x = g_stick_y = g_stick_reach = 0;
    if (!rstick) g_rstick_x = g_rstick_y = 0;
    // SKILL (Y) in a match's play: latch a swipe (and whether a hold came before it), and keep Y itself down only
    // through Apply (a tap's pulse on the lift, or a swipe's combo), never as a plain press
    if (kSportGestures && MatchPlayTouch()) {
        for (Finger& f : g_fingers) {
            if (f.role != Role::Button || kButtons[f.button].press != kAnalogY || f.y_swiped) continue;
            if (std::hypot(f.x - f.x0, f.y - f.y0) >= Radius(f.button) * kSkillSwipe) {
                f.y_swiped = true;
            }
        }
        for (size_t i = 0; i < kButtonCount; i++)
            if (kButtons[i].press == kAnalogY) g_pressed[i] = false;
    }
}

// Pad presses the FEng menus get from touches, one after another: a swipe's dpad steps (the list follows the finger:
// a swipe left or up goes to the next item, right or down; an arrow per kSwipeStep of the swipe), a tap on the
// highlighted item's A (src/game/fe_mouse.cpp)
constexpr float kSwipe = 0.06f, kSwipeStep = 0.12f;  // screen heights
constexpr int kMaxSwipeSteps = 6;
constexpr uint64_t kFePressMs = 60, kFeGapMs = 60;
struct FeQueue {
    int press = -1;  // kBit + dpad bit or kAnalogA
    int left = 0;
    uint64_t until = 0;  // the press is held until then, then let go until a gap later
    bool down = false;
    uint64_t press_ms = kFePressMs, gap_ms = kFeGapMs;  // .devbug38: lebih pendek saat berjalan ke baris yang diketuk
} g_fe_queue;
constexpr uint64_t kRowPressMs = 34, kRowGapMs = 34;  // sekitar 2 bingkai pada 60 fps

// a tap's A waits this long, for FEng's mouse to have answered it if it does (src/game/fe_mouse.cpp's FeTakeAccept)
constexpr uint64_t kFeAcceptMs = 150;
uint64_t g_fe_accept_at = 0;
bool g_panel_after_pause = false;  // the gear's Start is queued: the settings panel opens when it is out
// 0.2.5: Edit Layout in a match pauses the game first: a Start is given to it until then (Apply, even while editing)
uint64_t g_edit_pause_until = 0;

void FeQueuePresses(int press, int count) {
    if (g_fe_queue.left && g_fe_queue.press != press) g_fe_queue.left = 0;
    g_fe_queue.press = press;
    g_fe_queue.left += count;
    g_fe_queue.press_ms = kFePressMs;
    g_fe_queue.gap_ms = kFeGapMs;
}

// the press held now, -1 for none
int FeQueuePress() {
    FeQueue& q = g_fe_queue;
    uint64_t now = NowMs();
    if (now < q.until) return q.down ? q.press : -1;
    if (q.down) {
        q.down = false;
        q.until = now + q.gap_ms;
        return -1;
    }
    if (q.left <= 0) return -1;
    q.left--;
    q.down = true;
    q.until = now + q.press_ms;
    return q.press;
}

// the main menu's rows (tangkapan layar pengguna 2026-12-09, 2400x1080: Play Now, Game Modes, Creation Zone, Rewards,
// Options, Radio Stations), the middles as shares of the screen's height, and the board's width. The same board in every
// front-end screen is NOT known: only this menu is measured
constexpr float kMenuRowY[] = {0.380f, 0.444f, 0.519f, 0.583f, 0.656f, 0.730f};
constexpr float kMenuRowHalf = 0.034f, kMenuX0 = 0.25f, kMenuX1 = 0.76f;
bool g_fe_then_a = false;  // the dpad presses are out: A follows (a tap on a menu row)
int g_then_press = -1, g_then_count = 0;  // .devbug46: a screen tap's second kind of press (FeScreenTap), sent when the first are out
int g_more_press[2] = {-1, -1}, g_more_count[2] = {0, 0};  // 0.2.2: the third and fourth kinds (keyboard: vertical, horizontal, A)
// 0.6.7: a tap on a menu row walks the highlight there press by press, reading the game's own highlight between presses
// (game::MenuNavStep, src/game/menu_focus.cpp), then A. No hook and no log. When the highlight cannot be read it fails and
// the old open-loop count (MenuRow, then A) is used.
bool g_nav_on = false;
int g_nav_target = 0;
bool g_row_on = false;  // a tapped row (game::FeRowTapStep) is being walked to
uint64_t g_nav_next_ms = 0;
constexpr uint64_t kNavSettleMs = 240;  // a press (60) + the gap (60) + time for the highlight to move

// the row a touch is on, -1 for none
int MenuRowAt(float x, float y) {
    const ImVec2 n = InPicture(x, y);  // 0.6.12: shares of the game's picture, not of the screen
    const float nx = n.x, ny = n.y;
    if (nx < kMenuX0 || nx > kMenuX1) return -1;
    for (int r = 0; r < int(std::size(kMenuRowY)); r++)
        if (std::fabs(ny - kMenuRowY[r]) <= kMenuRowHalf) return r;
    return -1;
}

// 0.6.14: the submenus' hint bar (B Back, X Random, Start Enable/Disable, A Select), the same strip at the bottom of the
// screens measured (Pick Sides, Select Team; the player's screenshots 2400x1080, FULL SCREEN, tools/pic_share.py). As SHARES OF
// THE PICTURE, so right on every phone and INTERFACE WIDTH. A tap on a hint's words presses that button. The hints sit where
// the game puts them: the Back hint is at the left on both screens seen; Random and Start-Enable/Disable share a slot
// (Random 1045..1292 px, the Start icon 1266..1296 px), cut at 0.533; Start's text and Select's overlap at 1581 px, cut there.
// DUGAAN: the bar is at the same height and Back at the same place on the other submenus; not measured yet.
struct Hint {
    float x0, x1;
    int press;
};
constexpr float kHintY0 = 0.856f, kHintY1 = 0.944f;
constexpr Hint kHints[] = {
    {0.200f, 0.304f, kAnalogB},  // B  Back
    {0.360f, 0.433f, kAnalogY},  // Y  Info (0.6.19: My Rules, Win By)
    {0.434f, 0.533f, kAnalogX},  // X  Random (Select Team, Select Venue)
    {0.534f, 0.658f, kAnalogA},  // 0.6.19: A  Continue (My Rules); was Start Enable/Disable (Pick Sides), which it covers
    {0.659f, 0.763f, kAnalogA},  // A  Select
};

// the press the hint under a touch stands for, -1 for none
int HintAt(float x, float y) {
    const ImVec2 n = InPicture(x, y);
    if (n.y < kHintY0 || n.y > kHintY1) return -1;
    for (const Hint& h : kHints)
        if (n.x >= h.x0 && n.x <= h.x1) return h.press;
    return -1;
}

// 0.6.38: in a match the pause menu's bar is higher than the front end's (TERUKUR, the player's Options and Video Options
// screenshots, 2400x1080: B Back 540..715 px, A Accept 1030..1255 px, both at y 890 px = 0.824 of the picture, the paper strip
// 0.79..0.87). The top level has no bar: only the overlay's A (Select); its screens: Back, and A (Accept)
int TapHint(float x, float y) {
    if (!game::InMatch()) return HintAt(x, y);
    const ImVec2 n = InPicture(x, y);
    // 0.6.40: the pause screens' bars are NOT all at the same height (Video Options 0.824, Trick Book 0.903: TERUKUR from the
    // player's screenshots, 2400x1080), so Back takes the whole band from 0.775 down to 0.965
    if (game::PauseDepth() > 0 && n.x >= 0.200f && n.x <= 0.320f && n.y >= 0.775f && n.y <= 0.965f) return kAnalogB;
    if (n.y < 0.775f || n.y > 0.875f) return -1;
    if (n.x >= 0.395f && n.x <= 0.560f) return kAnalogA;
    return -1;
}

// 0.6.46 (the player's request and picture): "B Back" in the bottom left corner and "A Select" in the bottom right one,
// ALWAYS shown in the main menu, every submenu and the pause menu (Scene::Sub there); never during play. Height of a strip
// as a share of the screen's; the whole strip is the touch target
constexpr float kStripH = 0.12f, kStripBottom = 0.99f;
bool MenuStripsShown() {
    // 0.2.3 (permintaan pengguna 2026-12-16): tombol besar A Select (skin lama, menu_select) kembali di pojok kanan bawah,
    // di menu depan (Play Now dst); B Back besar tidak dikembalikan
    // 0.2.4 (permintaan pengguna 2026-12-16): tombol A Select besar juga muncul di SEMUA layar menu (Scene::Sub) yang bar bawah
    // gamenya TIDAK punya tombol A (Game Modes, Creation Zone, Rewards, Options, Pick Sides, popup Radio, dst). Layar yang
    // bar-nya sudah punya A (Select Team, Starting Four, Select Venue, My Rules) tetap memakai petunjuk bawaan game.
    // 0.1.7 (permintaan pengguna 2026-12-18): tombol besar A Select dibuang; di luar match hanya D-pad + A B X Y white line
    if (true) return false;
    if (g_editing || app::MenuOpen()) return false;
    const game::Scene sc = SceneNow();
    return (sc == game::Scene::Menu || sc == game::Scene::Sub) && !game::FeBarHasA();
}
// the strip's rectangle (x0, y0, x1, y1); width follows the picture's shape
ImVec4 StripRect(const char* art, bool right) {
    // 0.2.4: "A Select" menempel di ujung kanan bar (di luar isinya), berlatar kertas bar yang sama tinggi
    // (tools/bar_select_art.py, 360x100 pada gambar 2400x1080, mulai x=1880; bar menu pause lebih tinggi letaknya)
    if (std::string_view(art) == "h_select") {
        const Pic p = Picture();
        // 0.2.5 (aturan A Select butir 2-4): ada slot kosong di bar = A Select di slot itu, tanpa kertas tambahan
        // (tools/bar_select_inbar_art.py, 280x70; tulisan mulai x=20). Bar penuh = butir 5 di bawah (menempel di luar bar).
        if (const float slot = game::FeBarASlot(); slot >= 0.0f) {
            const float h = p.h * (70.0f / 1080.0f), w = h * 4.0f;
            const float cy = p.y + p.h * (game::InMatch() ? 0.826f : 0.905f);
            const float x0 = p.x + p.w * slot - w * (20.0f / 280.0f);
            return ImVec4(x0, cy - h * 0.5f, x0 + w, cy + h * 0.5f);
        }
        const float h = p.h * (100.0f / 1080.0f), w = h * (360.0f / 100.0f);
        const float cy = p.y + p.h * (game::InMatch() ? 0.826f : 0.905f);
        const float x0 = std::min(p.x + p.w * (1880.0f / 2400.0f), p.x + p.w - w);
        const float y0 = cy - h * 0.51f;
        return ImVec4(x0, y0, x0 + w, y0 + h);
    }
    const Art* a = FindArt(art);
    const float h = Height() * kStripH, w = h / (a ? a->aspect : 0.22f), y1 = Height() * kStripBottom;
    const float x0 = right ? Width() - w : 0.0f;
    return ImVec4(x0, y1 - h, x0 + w, y1);
}
bool StripHit(const char* art, bool right, float x, float y) {
    if (!MenuStripsShown()) return false;
    const ImVec4 r = StripRect(art, right);
    return x >= r.x && x <= r.z && y >= r.y && y <= r.w;
}
bool BigAHit(float x, float y) { return StripHit("h_select", true, x, y); }
bool BigBHit(float, float) { return false; }  // 0.2.3: no big B Back strip, only A Select

// 0.6.15: the left and right arrows beside a team's flag (Select Team): a tap on one presses the dpad's Left or Right. TERUKUR
// from the player's screenshot (HOME active; the arrows 439..506 and 1123..1189 px, y 574..656, zones a little larger than the
// arrows). The AWAY pair (only the active side shows its arrows) is NOT seen yet: DUGAAN, from the cards' edges. Only in a
// submenu (Scene::Sub); in the main menu these places are rows. As in the bar, shares of the picture.
struct Arrow {
    float x0, x1, y0, y1;
    int press;
    bool side;  // beside Pick Sides' papers: moves g_side
};
constexpr float kArrowY0 = 0.505f, kArrowY1 = 0.639f;
constexpr Arrow kArrows[] = {
    {0.175f, 0.219f, kArrowY0, kArrowY1, kBit + 2, true},   // HOME, left
    {0.460f, 0.504f, kArrowY0, kArrowY1, kBit + 3, true},   // HOME, right
    {0.505f, 0.547f, kArrowY0, kArrowY1, kBit + 2, true},   // AWAY, left  (DUGAAN)
    {0.771f, 0.815f, kArrowY0, kArrowY1, kBit + 3, true},   // AWAY, right (DUGAAN)
    // 0.6.19, measured from the player's screenshots (2400x1080): Select Venue's two arrows (1375..1440 and 1895..1960 px,
    // y 670..755), My Rules' right arrow (1810..1950 px, every row from Difficulty to Game Ball, y 245..850)
    {0.565f, 0.608f, 0.600f, 0.720f, kBit + 2, false},      // Select Venue, left
    {0.788f, 0.822f, 0.600f, 0.720f, kBit + 3, false},      // Select Venue, right
    {0.770f, 0.820f, 0.220f, 0.800f, kBit + 3, false},      // My Rules, right (values step forward and wrap)
};

// 0.6.20: the arrows and Pick Sides' papers (below) belong to the screens under Play Now and Game Modes (Friendly, Pick Sides,
// Select Team, Select Venue, My Rules). Under Creation Zone, Rewards, Options and Radio Stations they covered the rows: the
// first tap on an Options row went to a paper (a dpad Left/Right) and only the second pressed A, so every choice took two
// taps. The row the main menu had highlighted when A went in is read in src/game/scene_state.cpp (SubEntryRow); unknown (-1)
// keeps the old behaviour. DUGAAN: Play Now (row 0) leads to those screens too.
bool FriendlyZones() {
    const int r = game::SubEntryRow();
    return r < 0 || r <= 1;
}

// 0.6.32: the flags, cards and papers of the Friendly screens (Select Team, Pick Sides, Starting Four, Select Venue, My Rules),
// TERUKUR from the player's screenshots: cards x 0.19..0.81, y 0.22..0.78 of the picture; the hint bar is below
[[maybe_unused]] bool CardArea(float x, float y) {
    const ImVec2 n = InPicture(x, y);
    return n.x >= 0.19f && n.x <= 0.81f && n.y >= 0.22f && n.y <= 0.78f;
}

// the index in kArrows of the arrow under a touch, -1 for none
[[maybe_unused]] int ArrowAt(float x, float y) {
    const ImVec2 n = InPicture(x, y);
    for (const Arrow& a : kArrows)
        if (n.x >= a.x0 && n.x <= a.x1 && n.y >= a.y0 && n.y <= a.y1) return int(&a - kArrows);
    return -1;
}

// 0.6.16: Pick Sides' three touch choices: the HOME paper, the middle (the controller) and the AWAY paper. TERUKUR from the
// player's three screenshots (2400x1080, controller at HOME, in the middle, at AWAY): HOME paper x 465..1050 px, middle
// 1060..1320 px, AWAY paper 1320..1920 px, y 290..915 px; shares of the picture. A tap on the other side's paper walks the
// controller there with two Left/Right presses (the ends are DUGAAN: clamp, so no position is needed), a tap on the middle
// walks it back one press, a tap on the side the controller is on presses A (its "Continue"). The side is counted from the
// presses given here (g_side, -1 HOME, 0 middle, +1 AWAY); it is put at 0 outside the submenus and by B.
// DUGAAN: the game does not tell Pick Sides from Select Team here, so these zones act in every submenu.
constexpr float kSideY0 = 0.270f, kSideY1 = 0.850f;
constexpr float kSideHomeX0 = 0.194f, kSideMidX0 = 0.4375f, kSideAwayX0 = 0.550f, kSideAwayX1 = 0.800f;
int g_side = 0;

// the choice under a touch: -1 HOME, 0 middle, +1 AWAY; 2 for none
[[maybe_unused]] int SideAt(float x, float y) {
    const ImVec2 n = InPicture(x, y);
    if (n.y < kSideY0 || n.y > kSideY1 || n.x < kSideHomeX0 || n.x > kSideAwayX1) return 2;
    return n.x < kSideMidX0 ? -1 : (n.x < kSideAwayX0 ? 0 : 1);
}

[[maybe_unused]] void SideTap(int target) {
    // 0.6.17: one press from where the controller is (the player's idea): a tap on the other paper moves it there, a tap on
    // the paper it is on presses A (Continue)
    const int steps = target - g_side;
    if (steps == 0) {
        if (target != 0) FeQueuePresses(kAnalogA, 1);
        return;
    }
    FeQueuePresses(kBit + (steps < 0 ? 2 : 3), std::abs(steps));
    g_side = target;
}

// a finger lifted from a FEng menu: a swipe steps the dpad, a tap that came down on the highlighted item presses A
void FeSwipe(const Finger& f) {
    float h = Height(), dx = f.x - f.x0, dy = f.y - f.y0;
    float along = std::max(std::fabs(dx), std::fabs(dy));
    if (along < kSwipe * h) {
        g_fe_accept_at = NowMs() + kFeAcceptMs;
        return;
    }
    game::FeTakeAccept();  // a swipe accepts nothing
    g_nav_on = false;      // a swipe takes the dpad back from a walk to a row
    g_then_count = 0;      // .devbug46: and from a screen tap's second presses
    g_more_count[0] = g_more_count[1] = 0;
    game::MenuNavCancel();
    g_row_on = false;
    int steps = std::clamp(int(along / (kSwipeStep * h) + 0.5f), 1, kMaxSwipeSteps);
    int dpad = std::fabs(dx) > std::fabs(dy) ? (dx < 0 ? 3 : 2) : (dy < 0 ? 1 : 0);  // up down left right
    FeQueuePresses(kBit + dpad, steps);
}

// the FEng mouse at a finger, in shares of the frame as the presenter letterboxes it
void FePointer(const Finger& f, bool down) {
    float w = Width(), h = Height(), aspect = game::Aspect();
    float vw = std::min(w, h * aspect), vh = vw / aspect;
    float nx = (f.x - (w - vw) / 2) / vw;
    // 0.2.9: the menus' 2D layer is squeezed toward the middle (HudSqueeze), so a tap's x is stretched back to where the game drew it
    if (const float k = HudSqueeze(); k < 1.0f) nx = std::clamp(0.5f + (nx - 0.5f) / k, 0.0f, 1.0f);
    game::FeTouch(down, nx, (f.y - (h - vh) / 2) / vh);
}

// FEng's screen in the frame as the presenter letterboxes it: 480 high, and 480 times the frame's aspect wide with
// the console's widescreen flag (3:2 and wider), else the 640 wide layout stretched (src/game/fe_mouse.cpp)
struct FeFrame {
    float x0, y0, w, h;  // the frame on the screen, pixels
    float wide;          // FEng's width
};
FeFrame FeScreen() {
    float w = Width(), h = Height(), aspect = game::Aspect();
    float vw = std::min(w, h * aspect), vh = vw / aspect;
    return {(w - vw) / 2, (h - vh) / 2, vw, vh, aspect >= 1.5f ? 480.0f * aspect : 640.0f};
}

// a HUD item's box on the screen where it is moved to: its middle and half sizes, pixels
void HudRect(size_t i, float& cx, float& cy, float& hw, float& hh) {
    FeFrame f = FeScreen();
    const game::HudBox& b = game::kHudBoxes[i];
    cx = f.x0 + (0.5f + (b.x + g_hud[i].x) / f.wide) * f.w;
    cy = f.y0 + (0.5f + (b.y + g_hud[i].y) / 480.0f) * f.h;
    hw = b.hw / f.wide * f.w;
    hh = b.hh / 480.0f * f.h;
}

// the HUD item under a point, -1 for none
int HitHud(float x, float y) {
    for (size_t i = 0; i < game::kHudItems; i++) {
        float cx, cy, hw, hh;
        HudRect(i, cx, cy, hw, hh);
        if (std::fabs(x - cx) <= hw && std::fabs(y - cy) <= hh) return int(i);
    }
    return -1;
}

// a HUD item dragged by a finger from where it was as the drag began; its box kept in the frame
void DragHud(size_t i, float dx, float dy) {
    FeFrame f = FeScreen();
    const game::HudBox& b = game::kHudBoxes[i];
    float lim_x = f.wide / 2 - b.hw, lim_y = 240.0f - b.hh;
    g_hud[i].x = std::clamp(b.x + g_hud_drag_from.x + dx / f.w * f.wide, -lim_x, lim_x) - b.x;
    g_hud[i].y = std::clamp(b.y + g_hud_drag_from.y + dy / f.h * 480.0f, -lim_y, lim_y) - b.y;
    PublishHud();
}

void Resize(size_t i, float r) { g_layout[i].r = std::clamp(r, kMinRadius, kMaxRadius); }

// on the MENUS page a control is its group, the dpad or the diamond, moved and sized as one; -1 for none
int MenuGroup(size_t i) {
    if (!MenuPreview() || i >= kButtonCount) return -1;
    if (FeDpad(i)) return kMenuDpad;
    const int p = kButtons[i].press;
    return p >= kAnalogA && p <= kAnalogY ? kMenuDiamond : -1;  // 0.1.10: A B X Y menu ikut diatur di halaman D-PAD
}
void ResizeMenu(int g, float scale) { g_menu[size_t(g)].scale = std::clamp(scale, kMenuMinScale, kMenuMaxScale); }
// a group's middle, pixels: the dpad's from the left, the diamond's from the right
ImVec2 MenuCentre(int g) {
    const MenuPlace& m = g_menu[size_t(g)];
    float h = Height();
    return ImVec2(g == kMenuDpad ? m.x * h : Width() - m.x * h, m.y * h);
}
void MoveMenu(int g, float x, float y) {
    MenuPlace& m = g_menu[size_t(g)];
    float h = Height(), w = Width();
    m.x = std::clamp((g == kMenuDpad ? x : w - x) / h, 0.0f, w / h);
    m.y = std::clamp(y / h, 0.0f, 1.0f);
}
// the picked control's size, for - + and a pinch: its own radius, or on the MENUS page its group's scale
float PickedSize(size_t i) {
    int g = MenuGroup(i);
    return g >= 0 ? g_menu[size_t(g)].scale : g_layout[i].r;
}
// 0.1.7 (the player's request): in the editor's own page the dpad's four pads are one piece too: a drag, a resize or
// HIDE on any of them takes all four along, so they keep their places to each other (the graffiti picture stays whole)
bool LayoutDpad(size_t i) {
    return !MenuPreview() && i < kButtonCount && kButtons[i].press >= kBit && kButtons[i].press <= kBit + 3;
}
template <typename F> void ForDpad(F f) {
    for (size_t j = 0; j < kButtonCount; j++)
        if (LayoutDpad(j)) f(j);
}
// moves the four by one step, held back so none leaves the screen (each clamped alone would bend the cross)
void MoveDpad(float dx, float dy) {
    ForDpad([&](size_t j) {
        dx = std::clamp(dx, -g_layout[j].x, 1.0f - g_layout[j].x);
        dy = std::clamp(dy, -g_layout[j].y, 1.0f - g_layout[j].y);
    });
    ForDpad([&](size_t j) {
        g_layout[j].x += dx;
        g_layout[j].y += dy;
    });
}
// the four to radius r (the picked pad's), their steps from their middle in the same ratio
void ResizeDpad(size_t i, float r) {
    float from = std::max(g_layout[i].r, 0.0001f), k = std::clamp(r, kMinRadius, kMaxRadius) / from;
    float w = Width(), h = Height(), mx = 0, my = 0;
    int n = 0;
    ForDpad([&](size_t j) {
        mx += g_layout[j].x * w;
        my += g_layout[j].y * h;
        n++;
    });
    mx /= float(n), my /= float(n);
    ForDpad([&](size_t j) {
        Place& p = g_layout[j];
        p.r = std::clamp(p.r * k, kMinRadius, kMaxRadius);
        p.x = std::clamp((mx + (p.x * w - mx) * k) / w, 0.0f, 1.0f);
        p.y = std::clamp((my + (p.y * h - my) * k) / h, 0.0f, 1.0f);
    });
}

void ResizePicked(size_t i, float size) {
    if (int g = MenuGroup(i); g >= 0) ResizeMenu(g, size);
    else if (LayoutDpad(i)) ResizeDpad(i, size);
    else Resize(i, size);
}

// the editor: a touch on the bar resets, resizes the picked control, cancels or saves; a second finger while one
// drags a control pinches it bigger or smaller; on a control picks it up to move it, anywhere else lets go of the pick
void EditDown(Finger& f, float x, float y) {
    if (PageButtonHit(x, y)) {
        g_edit_menus = !g_edit_menus;
        SetEditLook(!g_edit_menus);  // 0.1.24: halaman D-PAD mengedit tata letak menu (kRacing), ANALOG tata letak match
        g_selected = -1;
        g_hud_selected = -1;
        return;
    }
    int bar = BarAt(x, y);
    switch (bar) {
        case kBarReset:
            ResetLayout();
            return;
        case kBarSmaller:
        case kBarBigger:
            if (g_selected >= 0) {
                float r = PickedSize(size_t(g_selected));
                ResizePicked(size_t(g_selected), bar == kBarBigger ? r * kSizeStep : r / kSizeStep);
            }
            return;
        case kBarHide:  // the menus' controls are their only way through some screens: never hidden
            if ((!MenuPreview() || MenuExtraOrStick(g_selected)) && Hideable(g_selected)) {
                bool hide = !g_layout[size_t(g_selected)].hidden;
                if (LayoutDpad(size_t(g_selected))) ForDpad([&](size_t j) { g_layout[j].hidden = hide; });
                else g_layout[size_t(g_selected)].hidden = hide;
            }
            return;
        case kBarCancel:
            CloseEditor(false);
            return;
        case kBarDone:
            CloseEditor(true);
            return;
        default:
            break;
    }
    for (const Finger& d : g_fingers) {
        if (d.role != Role::Drag) continue;
        // the span between the fingers and the control's size as the pinch began
        f.role = Role::Pinch;
        f.button = d.button;
        f.x0 = std::max(std::hypot(x - d.x, y - d.y), 1.0f);
        f.y0 = PickedSize(d.button);
        return;
    }
    // kPlaces for none: kButtonCount, HitButton's none, is the left stick's place
    size_t b = HitButton(x, y);
    if (MenuPreview()) {  // the menus' dpad or diamond, held by any of its buttons; nothing else is on this page
        int g = MenuGroup(b);
        if (g >= 0) {
            g_selected = int(b);
            ImVec2 c = MenuCentre(g);
            f.role = Role::Drag;
            f.button = b;
            f.x0 = x - c.x;
            f.y0 = y - c.y;
            return;
        }
        // 0.1.24: L R L2 R2 L3 R3 dan kedua stik dipilih dan digeser seperti kontrol biasa (g_layout = tata letak menu di halaman ini)
        bool extra = b < kButtonCount && MenuExtra(b);
        if (!extra && b == kButtonCount)
            for (size_t st : {kStick, kRStick}) {
                const float sx = g_layout[st].x * Width(), sy = g_layout[st].y * Height(), sr = Radius(st);
                if ((x - sx) * (x - sx) + (y - sy) * (y - sy) <= sr * sr) extra = true;
            }
        if (!extra) {
            g_selected = -1;
            return;
        }
    }
    if (b == kButtonCount) {
        b = kPlaces;
        for (size_t s : {kStick, kRStick}) {
            float sx = g_layout[s].x * Width(), sy = g_layout[s].y * Height(), sr = Radius(s);
            if (b == kPlaces && (x - sx) * (x - sx) + (y - sy) * (y - sy) <= sr * sr) b = s;
        }
    }
    // else a HUD item, under the controls
    if (b == kPlaces) {
        g_selected = -1;
        g_hud_selected = g_editing ? -1 : HitHud(x, y);
        if (g_hud_selected >= 0) {
            f.role = Role::HudDrag;
            f.button = size_t(g_hud_selected);
            g_hud_drag_from = g_hud[f.button];
        }
        return;
    }
    g_hud_selected = -1;
    g_selected = int(b);
    f.role = Role::Drag;
    f.button = b;
    f.x0 = x - g_layout[b].x * Width();
    f.y0 = y - g_layout[b].y * Height();
}

// 0.6.29 (the player's request: the replay was not touchable and its glass buttons sat over the game's prompts): a replay's
// own prompts, X (rewind, held) and A (return), are the touch targets. TERUKUR from the player's screenshot (2400x1080): the
// X icon at 1417,833 px and the A icon at 1417,902 px (0.590, 0.771 and 0.835 of the picture); the words beside them are
// white on the white replay fade, so each zone runs well to the right of its icon and is as tall as the two rows' spacing.
struct ReplayZone {
    float x0, x1, y0, y1;
    int press;
};
constexpr ReplayZone kReplayZones[] = {{0.50f, 0.84f, 0.722f, 0.803f, kAnalogX}, {0.50f, 0.84f, 0.803f, 0.890f, kAnalogA}};

size_t ButtonOfPress(int press) {
    for (size_t i = 0; i < kButtonCount; i++)
        if (kButtons[i].press == press) return i;
    return kButtonCount;
}

size_t ReplayZoneAt(float x, float y) {
    const ImVec2 n = InPicture(x, y);
    for (const ReplayZone& z : kReplayZones)
        if (n.x >= z.x0 && n.x <= z.x1 && n.y >= z.y0 && n.y <= z.y1) return ButtonOfPress(z.press);
    return kButtonCount;
}

// the gear (touch) and the pad's Select open and close the settings panel; in a race it pauses first (Start), as the
// panel blanks the pad and the race would go on under it, and opens once the press is out (Apply). g_lock held.
void PressGear() {
    if (app::MenuOpen()) {
        app::ToggleMenu();
    } else if (game::Racing() && !FeMenu()) {
        FeQueuePresses(kBit + 4, 1);
        g_panel_after_pause = true;
    } else {
        app::ToggleMenu();
    }
}

void FingerDown(SDL_FingerID id, float x, float y) {
    // Android gives a new finger the id of one lifted: one still here lost its lift, and kept, it would move with the
    // new finger (a stick pushed by a touch on the other side)
    std::erase_if(g_fingers, [id](const Finger& o) { return o.id == id; });
    Finger f;
    f.id = id;
    f.x0 = f.x = x;
    f.y0 = f.y = y;
    if (g_editing) {
        EditDown(f, x, y);
        g_fingers.push_back(f);
        return;
    }
    input::g_touch = true;
    size_t b = HitButton(x, y);
    if (b < kButtonCount) {
        f.role = Role::Button;
        f.button = b;
        f.down_ms = NowMs();
        if (kButtons[b].press == kAnalogLT) g_turbo_until = 0;  // sentuhan baru mulai dari hijau
        // the gear opens and closes the settings panel; in a race it pauses first (Start), as the panel blanks the
        // pad and the race would go on under it, and opens once the press is out (Apply)
        if (kButtons[b].press == kPanel) PressGear();
        if (kButtons[b].press == kResetCar) game::g_reset_car = true;
    } else if (ReplayButtonsOnly() && ReplayZoneAt(x, y) < kButtonCount) {
        f.role = Role::Replay;
        f.button = ReplayZoneAt(x, y);
        f.down_ms = NowMs();
    } else if (ReplayButtonsOnly()) {
        f.role = Role::None;  // a replay has no sticks
    } else if (SceneNow() != game::Scene::Off) {
        // a front-end scene has no sticks (the menus take the dpad); in the menu and the submenus a touch off the buttons
        // is a gesture: a swipe steps the dpad, a tap presses A (0.6.2; the game has no pointer here, so no tap on an item)
        const game::Scene sc = SceneNow();
        // 0.6.41 (the player's rule): no touch on the title until its TAP TO PLAY is up (TitleTouchReady)
        // 0.1.24: stik menu yang di-unhide (Edit Layout halaman D-PAD) bekerja di menu depan dan submenu; hidden = bawaan, tidak ada stik
        const size_t menu_stick = !g_look_match && (sc == game::Scene::Menu || sc == game::Scene::Sub) ? FixedStickAt(x, y) : kPlaces;
        if (menu_stick != kPlaces) {
            f.role = menu_stick == kStick ? Role::Stick : Role::Look;
            f.x0 = g_layout[menu_stick].x * Width();
            f.y0 = g_layout[menu_stick].y * Height();
            if (menu_stick == kStick) UpdateStick(f);
            else StickOf(f, g_rstick_x, g_rstick_y, kRStick);
        } else if (sc == game::Scene::Menu || sc == game::Scene::Sub || (sc == game::Scene::Start && game::TitleTouchReady()))
            f.role = Role::SceneTap;
        // 0.1.2: the big A presses as the finger comes down, not at the lift (a finger that rolled past kSwipe lost the
        // press). Where the game may still be on the title (TitleMaybeStuck) Start goes first and A follows: A alone was
        // replaced by Start, so every A in the main menu did nothing until the dpad was used (or 20 s passed)
        if (f.role == Role::SceneTap && sc != game::Scene::Start && BigAHit(x, y)) {
            f.role = Role::None;
            if (sc == game::Scene::Menu) g_side = 0;
            if (sc == game::Scene::Menu && game::TitleMaybeStuck()) {
                FeQueuePresses(kBit + 4, 1);
                g_fe_then_a = true;
            } else {
                FeQueuePresses(kAnalogA, 1);
            }
        }
    } else if (Cinematic()) {
        f.role = x < Width() / 2 ? Role::Stick : Role::Look;
    } else if (FeMenu() && !g_xbox && game::CurrentFePrompts().right_stick) {
        f.role = Role::FeTap;  // FEng's pointer would click whatever the drag began on (the map's GPS)
    } else if (FeMenu() && !g_xbox) {
        // 0.2.1: with CONTROL TYPE = XBOX a touch on the menus does nothing (the pad's buttons and sticks still work)
        f.role = Role::FeMouse;
        FePointer(f, true);
    } else if (g_fixed_sticks || g_xbox || g_layout[kStick].hidden) {
        // with no left stick (RACING) the gear lever is taken where it sits: floating, a thumb off a pedal shifted
        size_t s = FixedStickAt(x, y);
        f.role = s == kStick ? Role::Stick : s == kRStick ? Role::Look : Role::None;
        if (s != kPlaces) {
            f.x0 = g_layout[s].x * Width();
            f.y0 = g_layout[s].y * Height();
            if (s == kStick) UpdateStick(f);
            else StickOf(f, g_rstick_x, g_rstick_y, kRStick);
        }
    } else if (!g_layout[kStick].hidden && InStickZone(x)) {
        f.role = Role::Stick;
    } else {
        f.role = g_layout[kRStick].hidden ? Role::None : Role::Look;
    }
    g_fingers.push_back(f);
    Recount();
}

void FingerMove(SDL_FingerID id, float x, float y) {
    for (Finger& f : g_fingers) {
        if (f.id != id) continue;
        f.x = x;
        f.y = y;
        if (f.role == Role::HudDrag) DragHud(f.button, f.x - f.x0, f.y - f.y0);
        if (f.role == Role::Drag) {
            if (int g = MenuGroup(f.button); g >= 0) {
                MoveMenu(g, x - f.x0, y - f.y0);
            } else if (LayoutDpad(f.button)) {
                const Place& p = g_layout[f.button];
                MoveDpad((x - f.x0) / Width() - p.x, (y - f.y0) / Height() - p.y);
            } else if (!MenuPreview() || MenuExtraOrStick(int(f.button))) {  // 0.1.24: L R L2 R2 L3 R3 dan stik bisa digeser di halaman D-PAD
                Place& p = g_layout[f.button];
                p.x = std::clamp((x - f.x0) / Width(), 0.0f, 1.0f);
                p.y = std::clamp((y - f.y0) / Height(), 0.0f, 1.0f);
            }
        }
        // a pinch sizes the control by the span between its two fingers, whichever moved
        if (f.role == Role::Drag || f.role == Role::Pinch) {
            for (const Finger& o : g_fingers) {
                const Finger& pinch = f.role == Role::Pinch ? f : o;
                const Finger& drag = f.role == Role::Pinch ? o : f;
                if (&o == &f || pinch.role != Role::Pinch || drag.role != Role::Drag || pinch.button != drag.button) continue;
                ResizePicked(f.button, pinch.y0 * std::hypot(pinch.x - drag.x, pinch.y - drag.y) / pinch.x0);
            }
        }
        if (f.role == Role::Stick) UpdateStick(f);
        if (f.role == Role::Button && kButtons[f.button].press == kAnalogLT && MatchPlayTouch()) {
            const float right = x - f.x0, up = f.y0 - y;
            const bool swiped = std::max(right, up) >= Radius(f.button) * kTurboSwipe;
            f.turbo = !swiped ? 0 : up >= right ? 1 : 2;
        }
        // a menu prompting the right stick (the showcase turning the car, the map's cursor): a drag past a tap's reach
        // is the stick from where it came down
        if (f.role == Role::FeTap && std::hypot(f.x - f.x0, f.y - f.y0) >= kSwipe * Height()) f.role = Role::Look;
        if (f.role == Role::FeMouse) FePointer(f, true);
        if (f.role == Role::Look) StickOf(f, g_rstick_x, g_rstick_y, kRStick);
        break;
    }
}

// .devbug46: a tap on an arrow, on Pick Sides' papers or on a Starting Four row (src/game/fe_probe.cpp's FeScreenTap, the
// places read from the game's own clips): the first presses go out now, the second kind (then_*) when they are out
game::FeTapAct g_screen_act;
int ScreenPress(int code) { return code == 4 ? kAnalogA : kBit + code; }  // 0 up 1 down 2 left 3 right 4 A
void ScreenActStart(const game::FeTapAct& a) {
    g_nav_on = false;  // like a swipe: the dpad is taken back from a walk to a row
    game::MenuNavCancel();
    g_row_on = false;
    g_then_press = -1;
    g_then_count = 0;
    g_more_count[0] = g_more_count[1] = 0;
    if (a.count <= 0 || a.dpad < 0) return;
    FeQueuePresses(ScreenPress(a.dpad), a.count);
    if (a.then_count > 0 && a.then_dpad >= 0) {
        g_then_press = ScreenPress(a.then_dpad);
        g_then_count = a.then_count;
    }
    // 0.2.2: tahap ketiga dan keempat (keyboard Name Player: geser, lalu A)
    if (a.third_count > 0 && a.third_dpad >= 0) {
        g_more_press[0] = ScreenPress(a.third_dpad);
        g_more_count[0] = a.third_count;
    }
    if (a.fourth_count > 0 && a.fourth_dpad >= 0) {
        g_more_press[1] = ScreenPress(a.fourth_dpad);
        g_more_count[1] = a.fourth_count;
    }
}

// 0.2.3 (permintaan pengguna, sementara sampai ketuk baris/panah/kartu beres): di layar menu (Scene::Menu dan Scene::Sub) sentuhan
// HANYA menekan tombol aksi di bar bawah (A, B, X, Y, Start, L, R, termasuk B besar). Memilih dan menggeser lewat dpad di layar.
// Ketuk baris, panah, kartu/bendera, Pick Sides, Starting Four dan "A di mana saja" dimatikan. Ubah ke false untuk menyalakannya lagi.
constexpr bool kMenuTouchPromptsOnly = true;

void FingerUp(SDL_FingerID id) {
    // 0.6.25 made a finger that went down before the title was up count as the title's touch; 0.6.41 (the player's rule: no
    // touch before TAP TO PLAY shows) removes that: such a finger keeps its role (none) and does nothing
    for (const Finger& f : g_fingers)
        if (f.id == id && f.role == Role::FeMouse) {
            FePointer(f, false);
            FeSwipe(f);
        } else if (f.id == id && f.role == Role::SceneTap) {
            const float h = Height(), along = std::max(std::fabs(f.x - f.x0), std::fabs(f.y - f.y0));
            if (SceneNow() == game::Scene::Start) {
                // 0.6.8: the title's PRESS START: a touch anywhere (a tap or a swipe) is Start; 0.6.41: only once it is up
                if (game::TitleTouchReady()) FeQueuePresses(kBit + 4, 1);
            } else if (along < kSwipe * h) {  // a tap
                if (const game::Scene sc = SceneNow(); sc == game::Scene::Sub || sc == game::Scene::Menu) {
                    // 0.6.16: which screen and item the game has highlighted under this tap, to measure each screen
                    std::string screen;
                    int ha = 0, hb = 0;
                    const ImVec2 n = InPicture(f.x0, f.y0);
                    if (game::MenuScreenProbe(screen, ha, hb))
                        LOGR("scene: tap %s at %.3f,%.3f screen=%s a=%d b=%d", sc == game::Scene::Sub ? "sub" : "menu", n.x, n.y,
                             screen.c_str(), ha, hb);
                    else
                        LOGR("scene: tap %s at %.3f,%.3f screen=? (highlight unreadable)", sc == game::Scene::Sub ? "sub" : "menu", n.x, n.y);
                }
                if (SceneNow() != game::Scene::Sub) g_side = 0;
                game::FeTapLog(InPicture(f.x0, f.y0).x, InPicture(f.x0, f.y0).y);  // 0.2.2: new screens go to the log once
                const char* via = "tak ada target (jatuh ke aturan umum)";
                if (BigBHit(f.x0, f.y0)) {
                    via = "tombol B besar";
                    FeQueuePresses(kAnalogB, 1);  // 0.6.41: the big B Back
                    g_side = 0;
                } else if (const int key = game::FePromptTap(InPicture(f.x0, f.y0).x, InPicture(f.x0, f.y0).y); key != -1) {
                    // .devbug30: the prompt read from the game's own clips
                    via = key >= 0 ? "petunjuk bar (dibaca dari klip)" : "petunjuk bar tidak dikenal";
                    const int press[] = {kAnalogA, kAnalogB, kAnalogX, kAnalogY, kBit + 4, kAnalogLT, kAnalogRT, kAnalogWhite, kAnalogBlack};  // 0.2.4: + White, Black
                    if (key >= 0) FeQueuePresses(press[key], 1);  // -2: unknown, never the screenshot table's guess
                    if (key == 1) g_side = 0;
                } else if (const int hint = TapHint(f.x0, f.y0); hint >= 0) {  // 0.6.30: the pause menu's top level has no hint bar, its screens (Options) do
                    via = "petunjuk bar (tabel layar)";
                    FeQueuePresses(hint, 1);  // 0.6.14: a hint's words in the bar at the bottom
                    if (hint == kAnalogB) g_side = 0;
                // 0.6.21/0.6.22 made the arrows and Pick Sides' papers NOT touch targets (the screenshot tables were wrong on
                // some screens); .devbug46 (the player's request) brings them back, now NATIVE: FeScreenTap reads the arrow
                // clips, Pick Sides' rows and Starting Four's highlighted row from the game's memory (no screenshot table).
                // ArrowAt / kArrows / SideAt / SideTap / FriendlyZones stay below, unused
                } else if (kMenuTouchPromptsOnly) {
                    // 0.2.3: tombol aksi sudah ditangani di atas; sisanya tidak menyentuh apa pun (dpad di layar yang memilih)
                    if (SceneNow() == game::Scene::Menu && game::TitleMaybeStuck()) {
                        via = "TAP TO PLAY (Start)";  // layar judul tetap bisa disentuh
                        FeQueuePresses(kBit + 4, 1);
                    } else {
                        via = "sentuh di luar tombol aksi: diabaikan (0.2.3, pakai dpad)";
                    }
                } else if (game::FeScreenTap(InPicture(f.x0, f.y0).x, InPicture(f.x0, f.y0).y, g_screen_act)) {
                    // .devbug46 (the player's request: the arrows, Pick Sides and Starting Four by touch): native, from the clips
                    via = "panah/layar (FeScreenTap)";
                    ScreenActStart(g_screen_act);
                } else if (const ImVec2 r = InPicture(f.x0, f.y0); game::FeRowTapBegin(r.x, r.y)) {
                    // .devbug29: the row under the finger, read from the game's own clips
                    via = "baris menu (FeRowTapBegin)";
                    g_nav_on = false;
                    g_row_on = true;
                    g_nav_next_ms = 0;
                    // .devbug39: every press to the tapped row goes out as ONE quick burst (each press moves the game's
                    // mCurSlot by exactly 1, see CATATAN_BUG.md devbug39); FeRowTapStep then only checks and presses A
                    if (const int burst = game::FeRowTapBurst(int(kRowPressMs), int(kRowGapMs)); burst != 0) {
                        FeQueuePresses(kBit + (burst > 0 ? 1 : 0), std::abs(burst));
                        g_fe_queue.press_ms = kRowPressMs;
                        g_fe_queue.gap_ms = kRowGapMs;
                    }
                } else if (SceneNow() == game::Scene::Menu && game::TitleMaybeStuck()) {
                    // 0.6.31: the game may still be on TAP TO PLAY (Start came too early): a tap is Start again, until the
                    // game has been given anything else
                    via = "TAP TO PLAY (Start)";
                    FeQueuePresses(kBit + 4, 1);
                } else if (SceneNow() == game::Scene::Menu) {
                    // 0.6.10 (the player's idea): the dpad (or a swipe) moves the highlight, a tap on a row's text presses A on
                    // the highlighted row. No walking to the tapped row (it jumped and missed); a tap off the rows does nothing
                    via = MenuRowAt(f.x0, f.y0) >= 0 ? "menu: A pada baris tersorot (tabel)" : "menu: di luar baris, diabaikan";
                    if (MenuRowAt(f.x0, f.y0) >= 0) FeQueuePresses(kAnalogA, 1);
                } else if (!game::InMatch() && FriendlyZones()) {  // 0.6.35: anywhere, not only over the cards
                    via = "kartu/bendera: diabaikan (tabel)";
                    // 0.6.32 (the player: a tap on Select Team accepted the team): over the flags and cards a tap does
                    // nothing; the dpad moves, the hint bar's A Select accepts
                } else {
                    via = "A (aturan umum)";
                    FeQueuePresses(kAnalogA, 1);
                }
                game::FeTapNote(via);
            }
            // 0.6.11 (the player's request): no swipe in the menus; the dpad buttons choose, a tap presses A. A drag does nothing
        } else if (f.id == id && f.role == Role::FeTap) {  // a tap after all: FEng's pointer pressed there and let go
            FePointer(f, true);
            FePointer(f, false);
            FeSwipe(f);
        }
    // SKILL (Y) lifted in a match's play: without a swipe Y is pressed from the lift; with one its combo stays for a moment
    if (kSportGestures && MatchPlayTouch())
        for (const Finger& f : g_fingers) {
            if (f.id != id || f.role != Role::Button || kButtons[f.button].press != kAnalogY) continue;
            if (!f.y_swiped) {
                g_y_pulse_until = NowMs() + kYPulseMs;
            } else {
                g_skill_dir = SkillDir(f);
                g_skill_until = NowMs() + kYPulseMs;
            }
        }
    for (const Finger& f : g_fingers)
        if (f.id == id && f.role == Role::Button && f.turbo) {
            g_turbo_latch = f.turbo;
            g_turbo_until = NowMs() + kTurboLatchMs;
        }
    std::erase_if(g_fingers, [id](const Finger& f) { return f.id == id; });
    Recount();
}

bool PadPlugged() {
    int n = 0;
    if (SDL_JoystickID* ids = SDL_GetGamepads(&n)) SDL_free(ids);
    return n > 0;
}

// verbose builds: F9 writes the physical memory to dump_N.bin beside the settings, for diffing
void DumpGuest() {
    static int n = 0;
    std::filesystem::path p = app::ExeDir() / ("dump_" + std::to_string(n++) + ".bin");
    std::ofstream f(p, std::ios::binary);
    f.write(static_cast<const char*>(kernel::HostPtr(0x80000000u)), mem::kPhysicalSize);
    LOGI("dump: %s", p.c_str());
}

void KeyEvent(const SDL_KeyboardEvent& k) {
    // Android's back key: out of the layout editor or the settings panel, else the game's pause menu (its options
    // are the settings), in the game's menus back out of them
    if (k.scancode == SDL_SCANCODE_AC_BACK) {
        if (!k.down || k.repeat) return;
        std::lock_guard lock(g_lock);
        if (g_editing) {
            CloseEditor(false);
        } else if (app::MenuOpen()) {
            app::ToggleMenu();
        } else {
            g_back_until = NowMs() + kBackTapMs;
        }
        return;
    }
    int vk = input::VkOf(k.scancode);
    if (!vk) return;
    input::g_down[size_t(vk)] = k.down;
    if (!k.down) return;
    input::g_keyboard = true;
    input::g_touch = false;
    if (logx::Verbose() && !k.repeat && vk == VK_F9) DumpGuest();
    if (!k.repeat && input::PanelKey(vk)) app::ToggleMenu();
    else if (vk == VK_ESCAPE && app::MenuOpen() && !app::Capturing()) app::ToggleMenu();
}

}  // namespace

bool OnEvent(const SDL_Event& e) {
    switch (e.type) {
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            KeyEvent(e.key);
            return app::MenuOpen() ? false : true;
        case SDL_EVENT_MOUSE_MOTION:
            if (e.motion.which == SDL_TOUCH_MOUSEID) return true;
            input::g_keyboard = true;
            input::g_touch = false;
            return !app::MenuOpen();
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (e.button.which == SDL_TOUCH_MOUSEID) return true;
            if (int vk = input::VkOfButton(e.button.button)) input::g_down[size_t(vk)] = e.button.down;
            input::g_keyboard = true;
            input::g_touch = false;
            return !app::MenuOpen();
        case SDL_EVENT_MOUSE_WHEEL:
            if (e.wheel.y != 0) input::g_wheel_ms[e.wheel.y < 0] = NowMs();
            return !app::MenuOpen();
        case SDL_EVENT_WILL_ENTER_BACKGROUND: {
            // the fingers' lifts may not come while the app is away: none is held when it is back
            std::lock_guard lock(g_lock);
            g_fingers.clear();
            Recount();
            return false;
        }
        case SDL_EVENT_FINGER_DOWN:
        case SDL_EVENT_FINGER_MOTION:
        case SDL_EVENT_FINGER_UP:
        case SDL_EVENT_FINGER_CANCELED: {
            g_touch_ms = NowMs();
            float x = e.tfinger.x * Width(), y = e.tfinger.y * Height();
            std::lock_guard lock(g_lock);
            EnsureLayout();
            if (e.type == SDL_EVENT_FINGER_DOWN) {
                // the settings panel takes the touches, but for the button that closes it
                if (app::MenuOpen() && !g_editing) {
                    size_t b = HitButton(x, y);
                    if (b == kButtonCount || kButtons[b].press != kPanel) return false;
                }
                // cinematic mode's menu takes its own touches (ImGui's), not the controls under it; the replay all of
                // them, its controls are its menu and timeline
                if (game::CinematicMenuHit(x, y) || game::ReplayMenuHit(x, y)) return false;
                if (game::ReplayActive() && !g_editing) return false;
                FingerDown(e.tfinger.fingerID, x, y);
                return true;
            }
            bool ours = std::any_of(g_fingers.begin(), g_fingers.end(),
                                    [&](const Finger& f) { return f.id == e.tfinger.fingerID; });
            if (!ours) return false;
            if (e.type == SDL_EVENT_FINGER_MOTION) FingerMove(e.tfinger.fingerID, x, y);
            else FingerUp(e.tfinger.fingerID);
            return true;
        }
        default:
            return false;
    }
}

void Apply(int port, input::Pad& pad) {
    if (port == 0 && g_editing) {
        g_sprint_label = false;
        std::lock_guard lock(g_lock);
        if (g_edit_pause_until) {
            if (NowMs() < g_edit_pause_until) pad.buttons |= uint16_t(1u << 4);  // Start: the pause menu (SceneObservePad notes it)
            else g_edit_pause_until = 0;
        }
    }
    if (port != 0 || g_editing) return;
    std::lock_guard lock(g_lock);
    EnsureLayout();
    Recount();  // a control the screen no longer shows is let go
    bool used = false;
    for (size_t i = 0; i < kButtonCount; i++) {
        if (!g_pressed[i]) continue;
        int p = kButtons[i].press;
        if (p < 0) continue;
        used = true;
        if (p < kBit) pad.analog[p] = 0xFF;
        else pad.buttons |= uint16_t(1u << (p - kBit));
    }
    // turbo di pertandingan: hijau = LT (lewat tombolnya), kuning = LT+RT, merah = LT+RT+L3
    if (const uint8_t turbo = MatchPlayTouch() && !XboxPreview() ? TurboLevel() : 0; turbo) {
        used = true;
        pad.analog[kAnalogLT] = pad.analog[kAnalogRT] = 0xFF;
        if (turbo == 2) pad.buttons |= uint16_t(1u << 6);
    }
    if (g_fe_accept_at && NowMs() >= g_fe_accept_at) {
        g_fe_accept_at = 0;
        if (game::FeTakeAccept()) FeQueuePresses(kAnalogA, 1);
    }
    if (int p = FeQueuePress(); p >= 0) {
        used = true;
        if (p < kBit) pad.analog[p] = 0xFF;
        else pad.buttons |= uint16_t(1u << (p - kBit));
    } else if (g_nav_on && !g_fe_queue.left && NowMs() >= g_nav_next_ms) {
        const uint64_t tn = NowMs();
        switch (game::MenuNavStep()) {
            case game::NavStep::Wait: g_nav_next_ms = tn + 50; break;
            case game::NavStep::Down: FeQueuePresses(kBit + 1, 1); g_nav_next_ms = tn + kNavSettleMs; break;
            case game::NavStep::Up: FeQueuePresses(kBit + 0, 1); g_nav_next_ms = tn + kNavSettleMs; break;
            case game::NavStep::Arrive:  // 0.2.2: only FeRowTapStep returns this
                g_nav_on = false;
                break;
            case game::NavStep::Accept:
                g_nav_on = false;
                FeQueuePresses(kAnalogA, 1);
                break;
            case game::NavStep::Fail: {  // the old count, from the row the game's memory (or the guess) gives
                g_nav_on = false;
                const int delta = g_nav_target - game::MenuRow();
                if (delta) FeQueuePresses(kBit + (delta > 0 ? 1 : 0), std::abs(delta));
                g_fe_then_a = true;
                break;
            }
        }
    } else if (g_row_on && !g_fe_queue.left && NowMs() >= g_nav_next_ms) {
        const game::NavStep step = game::FeRowTapStep();
        if (step == game::NavStep::Down || step == game::NavStep::Up) {
            FeQueuePresses(kBit + (step == game::NavStep::Down ? 1 : 0), 1);
            g_fe_queue.press_ms = kRowPressMs;
            g_fe_queue.gap_ms = kRowGapMs;
        } else if (step != game::NavStep::Wait) {
            g_row_on = false;
            if (step == game::NavStep::Accept) FeQueuePresses(kAnalogA, 1);
            if (step == game::NavStep::Arrive) {
                // 0.2.2 (My Rules): on the row, NO A (A = Continue); only the left/right presses the tap asked for, if any
                int d = -1, c = 0;
                game::FeRowTapAfter(d, c);
                if (d >= 2 && c > 0) FeQueuePresses(kBit + d, c);
            }
        }
    } else if (g_then_count > 0 && !g_fe_queue.left) {
        const int c = g_then_count;  // .devbug46: the second kind of press of a screen tap
        g_then_count = 0;
        FeQueuePresses(g_then_press, c);
        // 0.2.2: the third and fourth kinds move up one place
        g_then_press = g_more_press[0];
        g_then_count = g_more_count[0];
        g_more_press[0] = g_more_press[1];
        g_more_count[0] = g_more_count[1];
        g_more_count[1] = 0;
    } else if (g_fe_then_a && !g_fe_queue.left) {
        g_fe_then_a = false;
        FeQueuePresses(kAnalogA, 1);
    } else if (g_panel_after_pause && !g_fe_queue.left) {
        g_panel_after_pause = false;
        if (!app::MenuOpen()) app::ToggleMenu();
    }
    if (NowMs() < g_back_until) {
        used = true;
        if (FeMenu()) pad.analog[kAnalogB] = 0xFF;
        else pad.buttons |= uint16_t(1u << 4);  // Start
    }
    const float sx = std::clamp(g_stick_x, -1.0f, 1.0f);
    if (sx || g_stick_y) {
        used = true;
        pad.lx = int16_t(sx * 32767.0f);
        pad.ly = int16_t(std::clamp(g_stick_y, -1.0f, 1.0f) * 32767.0f);
    }
    const bool match_play = MatchPlayTouch();
    if (const bool sprint = Sprinting(); kSportGestures && match_play && sprint) pad.analog[kAnalogRT] = 0xFF;  // SPRINT: the left stick far out
    // SKILL (Y): see SkillNow for the gestures
    if (match_play) {
        const SkillPad sk = SkillNow();
        if (sk.dir != kSkillNone) {
            used = true;
            if (sk.dir == kSkillUp || sk.dir == kSkillDown) {
                pad.buttons |= uint16_t(1u << sk.dir);  // kBit + 0..1: dpad up, down
                if (sk.dir == kSkillUp) pad.analog[kAnalogLT] = 0xFF;  // Top O' The World
            } else if (sk.dir == kSkillLeft) {
                pad.analog[kAnalogWhite] = pad.analog[kAnalogY] = 0xFF;  // juggling: LB + Y
                if (g_rstick_x || g_rstick_y) pad.analog[kAnalogBlack] = 0xFF;  // LB + RB + right stick
            } else {
                pad.analog[kAnalogLT] = pad.analog[kAnalogRT] = pad.analog[kAnalogY] = 0xFF;  // the Signature Move
            }
        }
        if (NowMs() < g_y_pulse_until) {
            used = true;
            pad.analog[kAnalogY] = 0xFF;  // a tap, from the lift
        }
    }
    // the right stick is the game's right stick, analog only
    if (g_rstick_x || g_rstick_y) {
        used = true;
        pad.rx = int16_t(std::clamp(g_rstick_x, -1.0f, 1.0f) * 32767.0f);
        pad.ry = int16_t(std::clamp(g_rstick_y, -1.0f, 1.0f) * 32767.0f);
    }
    // 0.1.31 (permintaan pengguna 2026-12-19): Gamebreaker cukup tekan B. Saat meter penuh B menjadi kombo Gamebreaker
    // (B + dua turbo = B + LT + RT, panduan NBA Street V3); di luar itu B tetap shoot/dunk. Dipasang setelah semua sumber
    // (sentuh dan pad fisik) tersusun, jadi B pad fisik ikut; hanya saat menyerang di dalam pertandingan.
    if (match_play && !g_defending.load() && pad.analog[kAnalogB] > 0x80 && game::GamebreakerReady()) {
        used = true;
        pad.analog[kAnalogLT] = pad.analog[kAnalogRT] = 0xFF;
    }
    g_sprint_label = match_play && pad.analog[kAnalogRT] > 0x80;  // the touch sprint and a pad's R alike
    if (used) pad.connected = true;
}

// cinematic mode's picture alone (its menu hidden, its path playing): the controls a moment after a touch, as on a pad
constexpr uint64_t kCleanShownMs = 2500;
#ifdef __ANDROID__
bool Shown() {
    if (game::ReplayActive()) return false;  // its own menu and timeline (ImGui's)
    if (Cinematic() && game::CinematicClean()) return NowMs() - g_touch_ms < kCleanShownMs;
    return !PadPlugged() || NowMs() - g_touch_ms < kShownMs;
}
// 0.1.7: the settings gear never goes away with a pad plugged in (the pad's Select opens the same panel); only the
// replay (its own menu) and cinematic mode's clean picture hide it
bool GearShown() {
    if (game::ReplayActive()) return false;
    if (Cinematic() && game::CinematicClean()) return Shown();
    return true;
}
#else
// a PC plays on its keyboard and controllers: the controls only on a touch screen, a while after it is touched
bool Shown() { return !game::ReplayActive() && g_touch_ms && NowMs() - g_touch_ms < kShownMs; }
bool GearShown() { return Shown(); }
#endif

namespace {

constexpr float kPi = 3.14159265f;

// an icon in white line art inside a button of radius r: points in units of r, from its centre, y down
struct Pen {
    ImDrawList* dl;
    ImVec2 c;
    float r;
    ImU32 col;
    float th;  // line thickness
    ImVec2 P(float x, float y) const { return ImVec2(c.x + x * r, c.y + y * r); }
    // a point turned by angle a about the centre
    ImVec2 R(float x, float y, float a) const {
        float s = std::sin(a), k = std::cos(a);
        return P(x * k - y * s, x * s + y * k);
    }
    void Line(float x0, float y0, float x1, float y1) const { dl->AddLine(P(x0, y0), P(x1, y1), col, th); }
    void Dot(float x, float y, float rad) const { dl->AddCircleFilled(P(x, y), rad * r, col, 24); }
    void Box(float x0, float y0, float x1, float y1, float round = 0) const {
        dl->AddRectFilled(P(x0, y0), P(x1, y1), col, round * r);
    }
};

void DrawIcon(const Pen& p, Icon icon) {
    switch (icon) {
        case Icon::Text:  // its label, Draw writes it
            break;
        case Icon::Pause:
            p.Box(-0.28f, -0.36f, -0.08f, 0.36f, 0.03f);
            p.Box(0.08f, -0.36f, 0.28f, 0.36f, 0.03f);
            break;
        case Icon::Gear:
            for (int i = 0; i < 8; i++) {
                float a = i * kPi / 4;
                p.dl->AddLine(p.R(0.3f, 0, a), p.R(0.52f, 0, a), p.col, p.th * 2.4f);
            }
            p.Dot(0, 0, 0.36f);
            p.dl->AddCircleFilled(p.c, 0.15f * p.r, IM_COL32(0, 0, 0, 200), 20);
            break;
        case Icon::Back:
        case Icon::Left:
            p.Line(0.14f, -0.36f, -0.22f, 0);
            p.Line(-0.22f, 0, 0.14f, 0.36f);
            break;
        case Icon::Right:
            p.Line(-0.14f, -0.36f, 0.22f, 0);
            p.Line(0.22f, 0, -0.14f, 0.36f);
            break;
        case Icon::Up:
            p.Line(-0.36f, 0.14f, 0, -0.22f);
            p.Line(0, -0.22f, 0.36f, 0.14f);
            break;
        case Icon::Down:
            p.Line(-0.36f, -0.14f, 0, 0.22f);
            p.Line(0, 0.22f, 0.36f, -0.14f);
            break;
    }
}

// a colour at the layout's opacity
ImU32 Fade(int r, int g, int b, int a) { return IM_COL32(r, g, b, int(float(a) * g_opacity)); }

// the controls' look: dark glass edged in warm parchment, saffron when pressed, the face buttons rimmed in their colour
struct Rgb {
    int r, g, b;
};
constexpr Rgb kGlass = {28, 22, 16}, kEdge = {235, 205, 150}, kSaffron = {224, 138, 44},
              kCream = {240, 228, 205};
ImU32 Fade(Rgb c, int a) { return Fade(c.r, c.g, c.b, a); }

// the Xbox controller's colour of a button: A green, B red, X blue, Y yellow, the triggers saffron, the rest the edge's
Rgb ButtonColour(int press) {
    switch (press) {
        case kAnalogA: return {95, 196, 110};
        case kAnalogB: return {224, 86, 76};
        case kAnalogX: return {111, 159, 224};
        case kAnalogY: return {232, 190, 72};
        case kAnalogLT:
        case kAnalogRT: return kSaffron;
        case kAnalogBlack:
        case kAnalogWhite: return {200, 200, 205};
        default: return kEdge;
    }
}

// the art at the layout's opacity, a little darker while pressed
ImU32 ArtTint(bool on, int fade) { return on ? Fade(205, 205, 205, 255) : Fade(255, 255, 255, 255 * fade / 100); }

// 0.2.0.devbug44: the XBOX type's look (the player's picture), on the XBOX page of the editor and outside a match
bool XboxLook() { return XboxPreview() || (g_xbox && !g_look_match); }
void DrawXboxStick(ImDrawList* dl, float th, ImVec2 at, float r, float sx, float sy, bool held);

// a stick with no art: glass, its edge, the four directions and its knob
void DrawStickShapes(ImDrawList* dl, float th, ImVec2 at, float r, float sx, float sy, bool held) {
    dl->AddCircleFilled(at, r, Fade(kGlass, held ? 165 : 120), 64);
    dl->AddCircle(at, r, Fade(kEdge, held ? 110 : 70), 64, th * 0.7f);
    dl->AddCircle(at, r * 0.7f, Fade(kEdge, 30), 64, th * 0.5f);
    for (int i = 0; i < 4; i++) {  // the four directions
        float a = i * kPi / 2;
        ImVec2 tip(at.x + std::cos(a) * r * 0.88f, at.y + std::sin(a) * r * 0.88f);
        ImVec2 l(at.x + std::cos(a + 0.12f) * r * 0.76f, at.y + std::sin(a + 0.12f) * r * 0.76f);
        ImVec2 rr(at.x + std::cos(a - 0.12f) * r * 0.76f, at.y + std::sin(a - 0.12f) * r * 0.76f);
        dl->AddTriangleFilled(tip, l, rr, Fade(kEdge, held ? 150 : 95));
    }
    ImVec2 knob(at.x + sx * r, at.y - sy * r);
    dl->AddCircleFilled(knob, r * 0.42f, held ? Fade(kSaffron, 150) : Fade(60, 48, 36, 170), 48);
    dl->AddCircle(knob, r * 0.42f, Fade(kEdge, held ? 200 : 120), 48, th * 0.8f);
}

void DrawStick(ImDrawList* dl, float th, size_t stick) {
    // a hidden right stick: faint and crossed out in the editor, else not drawn. Cinematic mode's sticks float with no
    // place: drawn only under the thumb
    const bool cinematic = Cinematic();
    if (cinematic && std::none_of(g_fingers.begin(), g_fingers.end(), [stick](const Finger& f) {
            return f.role == (stick == kStick ? Role::Stick : Role::Look);
        }))
        return;
    bool hidden = g_layout[stick].hidden && !cinematic;
    if (hidden && !g_editing) return;
    // 0.1.24: stik yang di-unhide dari Edit Layout (halaman D-PAD) juga tampil di menu depan dan submenu
    const game::Scene sc_now = SceneNow();
    const bool menu_stick = !g_look_match && (sc_now == game::Scene::Menu || sc_now == game::Scene::Sub);
    if (NoPlayButtons() || (sc_now != game::Scene::Off && !menu_stick)) return;
    float opacity = g_opacity;
    g_opacity *= g_layout[stick].alpha;  // BUTTON OPACITY
    if (hidden) g_opacity *= 0.4f;
    // at rest in its place, else where the thumb came down
    float r = Radius(stick);
    ImVec2 at(g_layout[stick].x * Width(), g_layout[stick].y * Height());
    Role role = stick == kStick ? Role::Stick : Role::Look;
    float sx = stick == kStick ? g_stick_x : g_rstick_x, sy = stick == kStick ? g_stick_y : g_rstick_y;
    bool held = false;
    for (const Finger& f : g_fingers)
        if (f.role == role && !g_editing) {
            at = ImVec2(f.x0, f.y0);
            held = true;
        }
    // a match's sticks are liquid: teal on the left, green and badged SKILL on the right
    const bool liquid = g_look_match && FindArt("m_stick_ring") && FindArt("m_rs_ring");
    const Art* ring = SkinArt(liquid ? (stick == kStick ? "m_stick_ring" : g_defending ? "d_rs_ring" : "m_rs_ring") : "stick_ring");
    const Art* knob_art = SkinArt(liquid ? (stick == kStick ? "m_stick_knob" : "m_rs_knob") : "stick_knob");
    if (XboxLook()) {
        DrawXboxStick(dl, th, at, r, sx, sy, held);
    } else if (ring && knob_art) {
        // the left stick a ring with a knob; the right one, which shifts gears, the gear lever moved by the thumb
        const float travel = 0.45f, knob_r = 0.42f;
        ImVec2 knob(at.x + sx * r * travel, at.y - sy * r * travel);
        if (liquid && !g_xbox) g_opacity *= kSkinAlpha;  // dipulihkan di akhir fungsi
        DrawArt(dl, *ring, at, r, ArtTint(false, 100));
        DrawArt(dl, *knob_art, knob, r * knob_r, ArtTint(held, 100));
    } else {
        DrawStickShapes(dl, th, at, r, sx, sy, held);
    }
    g_opacity = opacity;
    if (hidden) {
        float k = r * 0.35f;
        dl->AddLine(ImVec2(at.x - k, at.y - k), ImVec2(at.x + k, at.y + k), IM_COL32(255, 80, 60, 220), th);
        dl->AddLine(ImVec2(at.x - k, at.y + k), ImVec2(at.x + k, at.y - k), IM_COL32(255, 80, 60, 220), th);
    }
}

// a text centred on a point, its height a share of the screen's
void CentredText(ImDrawList* dl, ImVec2 at, float size, ImU32 colour, const char* text) {
    ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, text);
    dl->AddText(ImGui::GetFont(), size, ImVec2(at.x - ts.x / 2, at.y - ts.y / 2), colour, text);
}

// ---- 0.2.0.devbug44: the XBOX type's look, drawn from the player's picture: glossy A B X Y in the pad's colours, teal glass
// triggers, round BACK/START/L3/R3, dark pills for WHITE and BLACK, red-arrowed dpad pads round the Xbox disc, sticks with a
// teal glow and chevrons
ImU32 XCol(int r, int g, int b, int a, int fade) { return Fade(r, g, b, a * fade / 100); }

Rgb XFaceColour(int press) {
    switch (press) {
        case kAnalogA: return {52, 200, 84};
        case kAnalogB: return {226, 58, 58};
        case kAnalogX: return {46, 108, 232};
        default: return {244, 198, 38};  // Y
    }
}

void XArc(ImDrawList* dl, ImVec2 at, float r, float a0, float a1, ImU32 col, float th) {
    ImVec2 pts[26];
    for (int k = 0; k < 26; k++) {
        float a = a0 + (a1 - a0) * float(k) / 25.0f;
        pts[k] = ImVec2(at.x + std::cos(a) * r, at.y + std::sin(a) * r);
    }
    dl->AddPolyline(pts, 26, col, 0, th);
}

void XChevron(ImDrawList* dl, ImVec2 tip, float dx, float dy, float size, ImU32 col, float th) {
    // the tip and two arms going back along (dx, dy)
    ImVec2 n(-dy, dx);
    ImVec2 a(tip.x + dx * size + n.x * size, tip.y + dy * size + n.y * size);
    ImVec2 b(tip.x + dx * size - n.x * size, tip.y + dy * size - n.y * size);
    dl->AddLine(a, tip, col, th);
    dl->AddLine(tip, b, col, th);
}

void DrawXboxStick(ImDrawList* dl, float th, ImVec2 at, float r, float sx, float sy, bool held) {
    const float ring = r * 0.9f;
    dl->AddCircleFilled(at, ring, Fade(12, 18, 20, held ? 150 : 105), 64);
    dl->AddCircle(at, ring, Fade(190, 205, 205, 120), 64, th * 0.8f);
    dl->AddCircle(at, ring * 0.93f, Fade(190, 205, 205, 38), 64, th * 0.5f);
    for (int k = 0; k < 2; k++) {  // the teal glow along the upper left and the lower right
        const float a0 = kPi * (k == 0 ? 1.08f : 0.08f), a1 = a0 + kPi * 0.36f;
        XArc(dl, at, ring, a0, a1, Fade(70, 235, 205, held ? 150 : 100), th * 3.2f);
        XArc(dl, at, ring, a0, a1, Fade(160, 255, 238, 230), th * 1.3f);
    }
    const float cs = r * 0.05f;  // the chevrons outside, left and right
    XChevron(dl, ImVec2(at.x - r * 1.06f, at.y), 1, 0, cs, Fade(90, 230, 210, 230), th * 1.3f);
    XChevron(dl, ImVec2(at.x + r * 1.06f, at.y), -1, 0, cs, Fade(90, 230, 210, 230), th * 1.3f);
    const float dirs[4][2] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};  // the four directions inside, faint
    for (const auto& d : dirs)
        XChevron(dl, ImVec2(at.x + d[0] * r * 0.74f, at.y + d[1] * r * 0.74f), -d[0], -d[1], r * 0.05f, Fade(200, 210, 210, 110), th * 0.9f);
    const ImVec2 k(at.x + sx * r * 0.45f, at.y - sy * r * 0.45f);
    const float kr = r * 0.46f;
    dl->AddCircleFilled(k, kr, Fade(24, 32, 34, 235), 48);
    dl->AddCircle(k, kr, Fade(185, 205, 205, held ? 220 : 150), 48, th * 0.9f);
    dl->AddCircle(k, kr * 0.72f, Fade(185, 205, 205, 90), 48, th * 0.6f);
    dl->AddCircleFilled(k, kr * 0.45f, Fade(46, 60, 62, 235), 40);
    dl->AddCircle(k, kr * 0.45f, Fade(205, 225, 225, 130), 40, th * 0.6f);
    dl->AddCircleFilled(ImVec2(k.x - kr * 0.2f, k.y - kr * 0.24f), kr * 0.3f, Fade(255, 255, 255, 24), 24);
    if (held) dl->AddCircle(k, kr * 1.08f, Fade(70, 235, 205, 170), 48, th * 1.4f);
}

void DrawXboxFace(ImDrawList* dl, ImVec2 c, float r, Rgb col, bool on, int fade, float th, const char* letter) {
    if (on) r *= 0.92f;
    dl->AddCircleFilled(c, r * 1.16f, XCol(col.r, col.g, col.b, on ? 95 : 55, fade), 48);  // the glow
    dl->AddCircleFilled(c, r * 1.02f, XCol(10, 10, 14, 235, fade), 48);
    dl->AddCircleFilled(c, r * 0.94f, XCol(col.r * 45 / 100, col.g * 45 / 100, col.b * 45 / 100, 245, fade), 48);
    dl->AddCircleFilled(ImVec2(c.x, c.y + r * 0.04f), r * 0.80f, XCol(col.r * (on ? 95 : 78) / 100, col.g * (on ? 95 : 78) / 100, col.b * (on ? 95 : 78) / 100, 245, fade), 48);
    dl->AddCircleFilled(ImVec2(c.x, c.y - r * 0.42f), r * 0.46f, XCol(255, 255, 255, on ? 26 : 46, fade), 32);  // the gloss
    dl->AddCircle(c, r * 1.02f, XCol(col.r, col.g, col.b, 200, fade), 48, th * 1.1f);
    CentredText(dl, c, r * 1.0f, XCol(std::min(255, col.r + 70), std::min(255, col.g + 70), std::min(255, col.b + 70), 255, fade), letter);
}

void DrawXboxControl(ImDrawList* dl, size_t i, bool on, int fade, float th) {
    const Button& b = kButtons[i];
    float cx, cy, hw, hh;
    Centre(i, cx, cy);
    Extent(i, hw, hh);
    const ImVec2 c(cx, cy);
    const int p = b.press;
    if (p >= kAnalogA && p <= kAnalogY) {
        DrawXboxFace(dl, c, hh, XFaceColour(p), on, fade, th, b.label);
    } else if (p == kAnalogLT || p == kAnalogRT) {  // teal glass triggers
        if (on) hw *= 0.94f, hh *= 0.94f;
        const ImVec2 p0(cx - hw, cy - hh), p1(cx + hw, cy + hh);
        const float round = hh * 0.45f;
        dl->AddRect(ImVec2(p0.x - th, p0.y - th), ImVec2(p1.x + th, p1.y + th), XCol(70, 235, 205, 40, fade), round, 0, th * 2.4f);
        dl->AddRectFilled(p0, p1, on ? XCol(40, 96, 90, 238, fade) : XCol(26, 34, 36, 228, fade), round);
        dl->AddRectFilled(ImVec2(p0.x + hw * 0.08f, p0.y + hh * 0.1f), ImVec2(p1.x - hw * 0.08f, cy), XCol(255, 255, 255, 18, fade), round * 0.8f);
        dl->AddRect(p0, p1, XCol(120, 235, 215, on ? 235 : 150, fade), round, 0, th);
        CentredText(dl, c, hh * 0.95f, XCol(225, 240, 238, 250, fade), b.label);
    } else if (p == kAnalogBlack || p == kAnalogWhite) {  // dark pills
        if (on) hw *= 0.94f, hh *= 0.94f;
        const ImVec2 p0(cx - hw, cy - hh), p1(cx + hw, cy + hh);
        dl->AddRectFilled(p0, p1, on ? XCol(60, 66, 70, 235, fade) : XCol(14, 16, 18, 215, fade), hh);
        dl->AddRect(p0, p1, XCol(170, 175, 180, on ? 220 : 150, fade), hh, 0, th * 0.8f);
        CentredText(dl, c, hh * 0.78f, XCol(190, 195, 198, 245, fade), b.label);
    } else if (p >= kBit && p <= kBit + 3) {  // the dpad: dark pads with red arrows round the Xbox disc
        static int disc_frame = -1;
        if (disc_frame != ImGui::GetFrameCount()) {
            disc_frame = ImGui::GetFrameCount();
            float mx = 0, my = 0;
            int n = 0;
            ForDpad([&](size_t j) {
                float jx, jy;
                Centre(j, jx, jy);
                mx += jx, my += jy, n++;
            });
            if (n > 0) {
                const ImVec2 m(mx / float(n), my / float(n));
                const float rd = hh * 0.92f;
                dl->AddCircleFilled(m, rd, XCol(16, 18, 20, 240, fade), 48);
                dl->AddCircle(m, rd, XCol(150, 155, 160, 140, fade), 48, th * 0.8f);
                const float lr = rd * 0.62f;  // the Xbox sphere: a pale disc with a dark X
                dl->AddCircleFilled(m, lr, XCol(232, 238, 238, 240, fade), 40);
                dl->AddLine(ImVec2(m.x - lr * 0.52f, m.y - lr * 0.58f), ImVec2(m.x + lr * 0.52f, m.y + lr * 0.58f), XCol(18, 20, 22, 255, fade), lr * 0.2f);
                dl->AddLine(ImVec2(m.x - lr * 0.52f, m.y + lr * 0.58f), ImVec2(m.x + lr * 0.52f, m.y - lr * 0.58f), XCol(18, 20, 22, 255, fade), lr * 0.2f);
            }
        }
        const float k = on ? 0.93f : 1.0f;
        const ImVec2 p0(cx - hw * k, cy - hh * k), p1(cx + hw * k, cy + hh * k);
        const float round = hh * 0.3f;
        dl->AddRectFilled(p0, p1, on ? XCol(58, 40, 42, 240, fade) : XCol(20, 22, 24, 238, fade), round);
        dl->AddRectFilled(ImVec2(p0.x + hw * 0.1f, p0.y + hh * 0.08f), ImVec2(p1.x - hw * 0.1f, cy), XCol(255, 255, 255, 14, fade), round * 0.8f);
        dl->AddRect(p0, p1, XCol(150, 155, 160, 150, fade), round, 0, th * 0.8f);
        const ImU32 red = on ? XCol(255, 120, 110, 255, fade) : XCol(235, 58, 58, 245, fade);
        DrawIcon({dl, c, hh * 0.85f, XCol(235, 58, 58, 70, fade), th * 3.0f}, b.icon);  // a soft red glow under the arrow
        DrawIcon({dl, c, hh * 0.85f, red, th * 1.6f}, b.icon);
    } else {  // BACK, START, L3, R3: round glass
        const float r = on ? hh * 0.92f : hh;
        dl->AddCircleFilled(c, r, on ? XCol(70, 78, 80, 235, fade) : XCol(22, 26, 28, 218, fade), 40);
        dl->AddCircleFilled(ImVec2(c.x, c.y - r * 0.38f), r * 0.5f, XCol(255, 255, 255, 20, fade), 24);
        dl->AddCircle(c, r, XCol(175, 195, 195, on ? 230 : 150, fade), 40, th * 0.8f);
        const bool small = p == kBit + 4 || p == kBit + 5;
        CentredText(dl, c, r * (small ? 0.44f : 0.86f), XCol(215, 225, 225, 245, fade), b.label);
    }
}

// 0.2.0 (permintaan pengguna 2026-12-19): B menyala berapi-api selama meter Gamebreaker penuh (GamebreakerReady). Digambar
// dengan primitif ImGui saja (tanpa aset): halo oranye yang berdenyut, 16 lidah api tiga lapis (merah, oranye, kuning) yang
// bergoyang dan memanjang ke atas, bunga api naik. Waktu dari ImGui::GetTime(), jadi tidak butuh status tambahan.
float FlameFlicker(int k, float t) {  // 0..1, berbeda tiap lidah
    return 0.5f + 0.5f * std::sin(t * (7.0f + float(k % 5)) + float(k) * 2.3f) * std::sin(t * 3.7f + float(k) * 1.7f);
}

void GamebreakerFlames(ImDrawList* dl, ImVec2 c, float r) {
    constexpr int kTongues = 16;
    constexpr float kPi = 3.14159265f;
    const float t = float(ImGui::GetTime());
    const float pulse = 0.5f + 0.5f * std::sin(t * 6.0f);
    for (int h = 4; h >= 1; h--) dl->AddCircleFilled(c, r * (1.0f + 0.15f * float(h) + 0.05f * pulse), Fade(255, 90, 0, 20 + int(10.0f * pulse)), 48);
    struct Layer {
        float scale;
        int r, g, b, a;
    };
    const Layer layers[3] = {{1.0f, 225, 35, 0, 190}, {0.72f, 255, 140, 0, 215}, {0.44f, 255, 232, 90, 235}};
    for (const Layer& L : layers) {
        for (int k = 0; k < kTongues; k++) {
            const float ang = 2.0f * kPi * float(k) / float(kTongues) + 0.12f * std::sin(t * 2.0f + float(k));
            const float rx = std::cos(ang), ry = std::sin(ang);  // radial, y down
            const float up = -ry;                                // 1 at the top, -1 at the bottom: fire rises
            const float len = r * L.scale * (0.5f + 0.5f * FlameFlicker(k, t)) * (0.75f + 0.45f * up);
            float dx = rx * 0.7f + 0.28f * std::sin(t * 7.0f + float(k) * 1.3f), dy = ry * 0.7f - 0.7f;
            const float dn = std::sqrt(dx * dx + dy * dy);
            dx /= dn;
            dy /= dn;
            const float tx = -ry, ty = rx;                       // along the rim
            const float w = r * 0.22f * (0.45f + 0.55f * L.scale);
            const ImVec2 bp(c.x + rx * r * 0.86f, c.y + ry * r * 0.86f);
            const ImVec2 left(bp.x + tx * w, bp.y + ty * w), right(bp.x - tx * w, bp.y - ty * w);
            const ImVec2 mid(bp.x + dx * len * 0.5f, bp.y + dy * len * 0.5f);
            const ImVec2 ml(mid.x + tx * w * 1.05f, mid.y + ty * w * 1.05f), mr(mid.x - tx * w * 1.05f, mid.y - ty * w * 1.05f);
            const ImVec2 tip(bp.x + dx * len, bp.y + dy * len);
            const ImU32 col = Fade(L.r, L.g, L.b, L.a);
            dl->AddTriangleFilled(left, ml, mr, col);
            dl->AddTriangleFilled(left, mr, right, col);
            dl->AddTriangleFilled(ml, tip, mr, col);
        }
    }
    for (int k = 0; k < 7; k++) {  // sparks rising off the button
        const float p = std::fmod(t * 0.85f + float(k) * 0.143f, 1.0f);
        const float x = c.x + r * 1.15f * std::sin(float(k) * 2.1f + t * 1.3f) * (0.4f + 0.6f * p);
        const float y = c.y - r * (0.7f + 1.5f * p);
        dl->AddCircleFilled(ImVec2(x, y), r * 0.07f * (1.0f - p) + 0.8f, Fade(255, 220, 90, int(230.0f * (1.0f - p))), 10);
    }
}

// over the button's picture: a hot rim and a warm tint, pulsing with the flames
void GamebreakerGlow(ImDrawList* dl, ImVec2 c, float r) {
    const float pulse = 0.5f + 0.5f * std::sin(float(ImGui::GetTime()) * 6.0f);
    dl->AddCircleFilled(c, r * 0.96f, Fade(255, 110, 0, 28 + int(34.0f * pulse)), 48);
    dl->AddCircle(c, r * 1.02f, Fade(255, 205, 70, 150 + int(90.0f * pulse)), 48, r * 0.07f);
}

// a control in its shape: glass, its edge, its icon or label, a face button's caption under it. fade is the share
// (of 100) a hidden control shows at in the editor
// a face button's move under it, in a dark band to read over the game
void DrawCaption(ImDrawList* dl, size_t i, float cx, float cy, int fade, const char* caption) {
    float size = Radius(i) * 0.42f;
    ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, caption);
    ImVec2 at(cx, cy + Radius(i) + size * 0.75f);
    dl->AddRectFilled(ImVec2(at.x - ts.x / 2 - size * 0.35f, at.y - ts.y / 2 - size * 0.05f),
                      ImVec2(at.x + ts.x / 2 + size * 0.35f, at.y + ts.y / 2 + size * 0.05f), Fade(kGlass, 130 * fade / 100),
                      size * 0.3f);
    CentredText(dl, at, size, Fade(kCream, 215 * fade / 100), caption);
}


void DrawControl(ImDrawList* dl, size_t i, bool on, int fade, float th) {
    const Button& b = kButtons[i];
    // a menu's A, B, X or Y: as in a race, its prompt's label for its caption
    std::string menu_caption = FeIcon(i) ? FeLabel(i) : std::string();
    if (std::string label = FeLabel(i); !label.empty() && menu_caption.empty()) {  // a menu's pill: glass rimmed in the button's colour
        float cx, cy, hw, hh;
        Centre(i, cx, cy);
        Extent(i, hw, hh);
        ImVec2 p0(cx - hw, cy - hh), p1(cx + hw, cy + hh);
        dl->AddRectFilled(p0, p1, on ? Fade(kSaffron, 150) : Fade(kGlass, 175), hh);
        dl->AddRect(p0, p1, Fade(ButtonColour(b.press), 220), hh, 0, th);
        CentredText(dl, ImVec2(cx, cy), hh * kFeTextSize, on ? Fade(255, 255, 255, 255) : Fade(kCream, 235), label.c_str());
        return;
    }
    if (XboxLook() && !FeDpad(i) && b.press != kPanel && !SceneCorner(i)) {  // 0.2.0.devbug44: the XBOX type's own look
        DrawXboxControl(dl, i, on, fade, th);
        return;
    }
    if (const Art* art = ArtOf(i)) {  // its look and its name are the art's: no caption but a menu's
        float cx, cy;
        Centre(i, cx, cy);
        float hh = Radius(i);
        // MODERN's dpad (0.1.7): the player's picture put back whole, every piece at its own place and size in it, the
        // disc once a frame under the first pad drawn
        const Art* xc_disc = g_theme.load() != kThemeCustom ? FindArt("xc_dpad") : nullptr;  // gambar menu: D-pad Xbox Classic
        if (FeDpad(i) && !g_xbox && (xc_disc || SkinArt("md_dpad"))) {
            // 0.2.3: D-pad MODERN digambar utuh sekali per frame; panah yang ditekan diberi kilau. Jarak panah dari pusat
            // gambar asli 270 px (= kFeDpadStep di layar), setengah lebar potongan 412 px.
            const MenuPlace& m = g_menu[kMenuDpad];
            const float u = kFeDpadStep * m.scale * Height() / 270.0f;
            const ImVec2 c = MenuCentre(kMenuDpad);
            static int pad_frame = -1;
            if (pad_frame != ImGui::GetFrameCount()) {
                pad_frame = ImGui::GetFrameCount();
                const float opacity = g_opacity;
                g_opacity *= kSkinAlpha;
                if (xc_disc) DrawArtBox(dl, *xc_disc, c, 619.0f * u, 619.0f * u, ArtTint(false, fade));  // jari-jari 0.157 tinggi layar x skala
                else DrawArtBox(dl, *SkinArt("md_dpad"), c, 412.0f * u, 412.0f * u, ArtTint(false, fade));
                g_opacity = opacity;
            }
            if (on) dl->AddCircleFilled(ImVec2(cx, cy), 105.0f * u, Fade(255, 240, 200, 90), 32);
            if (!menu_caption.empty()) DrawCaption(dl, i, cx, cy, fade, menu_caption.c_str());
            return;
        }
        if (!FeDpad(i) && b.press >= kBit && b.press <= kBit + 3 && art->name == std::string_view("xc_dpad")) {
            // D-pad tata letak (layar logo, dll.) dalam gambar Xbox Classic: satu cakram di tengah empat bantalan, sekali per frame
            static int xc_frame = -1;
            if (xc_frame != ImGui::GetFrameCount()) {
                xc_frame = ImGui::GetFrameCount();
                float mx = 0, my = 0;
                int n = 0;
                ForDpad([&](size_t j) {
                    float jx, jy;
                    Centre(j, jx, jy);
                    mx += jx, my += jy, n++;
                });
                const float opacity_xc = g_opacity;
                g_opacity *= kSkinAlpha;
                if (n > 0) DrawArtBox(dl, *art, ImVec2(mx / float(n), my / float(n)), hh * 3.3f, hh * 3.3f, ArtTint(false, fade));
                g_opacity = opacity_xc;
            }
            if (on) dl->AddCircleFilled(ImVec2(cx, cy), hh * 0.9f, Fade(255, 240, 200, 90), 32);
            return;
        }
        if (FeDpad(i)) {
            static int disc_frame = -1;
            if (disc_frame != ImGui::GetFrameCount()) {
                disc_frame = ImGui::GetFrameCount();
                DrawDpadPiece(dl, "dp_center", false, fade);
            }
            if (DrawDpadPiece(dl, art->name, on, fade)) {
                if (!menu_caption.empty()) DrawCaption(dl, i, cx, cy, fade, menu_caption.c_str());
                return;
            }
        } else if (b.press >= kBit && b.press <= kBit + 3) {
            // 0.2.0: the layout's own D-pad (XBOX page and XBOX type): the disc once a frame under the four pads, at their
            // middle, its size the pads' (the picture's disc is 183 over the pads' 165)
            static int layout_disc_frame = -1;
            if (layout_disc_frame != ImGui::GetFrameCount()) {
                layout_disc_frame = ImGui::GetFrameCount();
                if (const Art* disc = FindArt("dp_center")) {
                    float mx = 0, my = 0;
                    int n = 0;
                    ForDpad([&](size_t j) {
                        float jx, jy;
                        Centre(j, jx, jy);
                        mx += jx, my += jy, n++;
                    });
                    if (n > 0) DrawArtBox(dl, *disc, ImVec2(mx / float(n), my / float(n)), hh * 182.5f / 165.0f, hh * 183.0f / 165.0f,
                                          ArtTint(false, fade));
                }
            }
        }
        const float opacity = g_opacity;
        if (((g_look_match || MenuFace(i)) && !g_xbox && b.press >= kAnalogA && b.press <= kAnalogY)) g_opacity *= kSkinAlpha;
        ImU32 tint = ArtTint(on, fade);
        // 0.2.0: B berapi-api bila menekannya kini memicu Gamebreaker (meter penuh, menyerang, di dalam pertandingan)
        const bool fire = b.press == kAnalogB && g_look_match && !g_editing && !g_xbox && !g_defending.load() && game::GamebreakerReady();
        if (fire) GamebreakerFlames(dl, ImVec2(cx, cy), hh);
        DrawArt(dl, *art, ImVec2(cx, cy), on ? hh * 0.92f : hh, tint);
        if (fire) GamebreakerGlow(dl, ImVec2(cx, cy), hh);
        g_opacity = opacity;
        if (!menu_caption.empty()) DrawCaption(dl, i, cx, cy, fade, menu_caption.c_str());
        return;
    }
    float cx, cy, hw, hh;
    Centre(i, cx, cy);
    Extent(i, hw, hh);
    if (on) hw *= 0.9f, hh *= 0.9f;  // pressed in
    ImVec2 c(cx, cy);
    Shape shape = ShapeOf(i);
    Rgb colour = ButtonColour(b.press);
    ImU32 fill = on ? Fade(kSaffron, 120) : Fade(kGlass, 155 * fade / 100);
    switch (shape) {
        case Shape::Round: {
            bool face = b.press >= kAnalogA && b.press <= kAnalogY;
            dl->AddCircleFilled(c, hh, on && face ? Fade(colour, 110) : fill, 48);
            dl->AddCircle(c, hh, face ? Fade(colour, 200 * fade / 100) : Fade(kEdge, 70 * fade / 100), 48,
                          th * (face ? 1.1f : 0.7f));
            if (face) dl->AddCircle(c, hh * 0.82f, Fade(kEdge, 28 * fade / 100), 48, th * 0.5f);
            break;
        }
        case Shape::Tab:
        case Shape::Pill: {
            float round = shape == Shape::Pill ? hh : hh * 0.45f;
            ImVec2 p0(cx - hw, cy - hh), p1(cx + hw, cy + hh);
            dl->AddRectFilled(p0, p1, fill, round);
            dl->AddRect(p0, p1, Fade(kEdge, 70 * fade / 100), round, 0, th * 0.7f);
            if (shape == Shape::Tab)  // the trigger's or the button's colour along its foot
                dl->AddRectFilled(ImVec2(cx - hw * 0.55f, cy + hh * 0.62f), ImVec2(cx + hw * 0.55f, cy + hh * 0.62f + th * 1.3f),
                                  Fade(colour, 210 * fade / 100), th);
            break;
        }
        case Shape::Square: {
            float round = hh * 0.3f;
            dl->AddRectFilled(ImVec2(cx - hw, cy - hh), ImVec2(cx + hw, cy + hh), fill, round);
            dl->AddRect(ImVec2(cx - hw, cy - hh), ImVec2(cx + hw, cy + hh), Fade(kEdge, 60 * fade / 100), round, 0,
                        th * 0.6f);
            break;
        }
        case Shape::Pedal: {  // a tall pedal rimmed green for the gas, red for the brake, its grip ridges, its name low
            Rgb pedal = b.press == kAnalogRT ? Rgb{95, 196, 110} : Rgb{224, 86, 76};
            float round = hw * 0.4f;
            ImVec2 p0(cx - hw, cy - hh), p1(cx + hw, cy + hh);
            dl->AddRectFilled(p0, p1, on ? Fade(pedal, 130) : fill, round);
            dl->AddRect(p0, p1, Fade(pedal, 210 * fade / 100), round, 0, th * 1.1f);
            for (int r = 0; r < 5; r++) {
                float y = cy - hh * 0.62f + float(r) * hh * 0.24f;
                dl->AddLine(ImVec2(cx - hw * 0.55f, y), ImVec2(cx + hw * 0.55f, y), Fade(kEdge, (on ? 150 : 70) * fade / 100), th);
            }
            CentredText(dl, ImVec2(cx, cy + hh * 0.72f), hw * 0.5f, on ? Fade(255, 255, 255, 255) : Fade(pedal, 235 * fade / 100),
                        b.press == kAnalogRT ? "GAS" : "BRAKE");
            return;
        }
    }
    float icon = shape == Shape::Square ? hh * 0.85f : hh;
    DrawIcon({dl, c, icon, on ? Fade(255, 255, 255, 240) : Fade(kCream, 200 * fade / 100), th}, b.icon);
    if (b.icon == Icon::Text) {
        ImU32 text = on ? Fade(255, 255, 255, 255) : shape == Shape::Round ? Fade(colour, 235 * fade / 100)
                                                                             : Fade(kCream, 225 * fade / 100);
        float size = shape == Shape::Round ? hh * 1.05f : shape == Shape::Pill ? hh * 0.78f : hh * 0.8f;
        CentredText(dl, ImVec2(cx, cy - (shape == Shape::Tab ? hh * 0.08f : 0)), size, text, b.label);
    }
    if (!menu_caption.empty()) DrawCaption(dl, i, cx, cy, fade, menu_caption.c_str());
    else if (b.caption) DrawCaption(dl, i, cx, cy, fade, b.caption);
}

// the editor's boxes for the HUD's items, under the controls
void DrawHudBoxes(ImDrawList* dl, float th) {
    for (size_t i = 0; i < game::kHudItems; i++) {
        float cx, cy, hw, hh;
        HudRect(i, cx, cy, hw, hh);
        bool picked = int(i) == g_hud_selected;
        ImU32 edge = picked ? IM_COL32(255, 200, 60, 255) : IM_COL32(240, 228, 205, 200);
        dl->AddRectFilled(ImVec2(cx - hw, cy - hh), ImVec2(cx + hw, cy + hh), IM_COL32(20, 18, 14, 150), hh * 0.15f);
        dl->AddRect(ImVec2(cx - hw, cy - hh), ImVec2(cx + hw, cy + hh), edge, hh * 0.15f, 0, th * (picked ? 1.5f : 1.0f));
        CentredText(dl, ImVec2(cx, cy), std::min(hh * 0.3f, Height() * 0.036f), IM_COL32(255, 255, 255, 230),
                    app::Ui(kHudLabels[i]).c_str());
    }
}

// the editor's mark around a control
void DrawOutline(ImDrawList* dl, size_t i, ImU32 colour, float th) {
    float cx, cy, hw, hh;
    Centre(i, cx, cy);
    Extent(i, hw, hh);
    float k = th * 2;
    if (ShapeOf(i) == Shape::Round) dl->AddCircle(ImVec2(cx, cy), hh + k, colour, 48, th * 1.5f);
    else dl->AddRect(ImVec2(cx - hw - k, cy - hh - k), ImVec2(cx + hw + k, cy + hh + k), colour, hh * 0.4f, 0, th * 1.5f);
}

// the editor's bar, drawn as the controls are: Reset, - +, Hide, Cancel, Done in one dark panel, and what to do under it
// (0.2.0.devbug44, the player's picture: no page button; the page is the panel in use)
void DrawEditorBar(ImDrawList* dl, float th) {
    float h = Height();
    float first[4], last[4], hide[4], cancel[4];
    BarAt(0, 0, first, 0);
    BarAt(0, 0, last, kBarCount - 1);
    BarAt(0, 0, hide, kBarHide);
    BarAt(0, 0, cancel, kBarCancel);
    const float pad = h * 0.014f, panel_round = h * 0.035f;
    dl->AddRectFilled(ImVec2(first[0] - pad, first[1] - pad), ImVec2(last[2] + pad, last[3] + pad), IM_COL32(16, 14, 11, 228), panel_round);
    dl->AddRect(ImVec2(first[0] - pad, first[1] - pad), ImVec2(last[2] + pad, last[3] + pad), IM_COL32(110, 95, 70, 210), panel_round, 0, th * 0.8f);
    const float divider = (hide[2] + cancel[0]) / 2;  // between the editing buttons and the way out
    dl->AddLine(ImVec2(divider, first[1] + h * 0.012f), ImVec2(divider, first[3] - h * 0.012f), IM_COL32(120, 105, 80, 190), th * 0.8f);
    for (int i = 0; i < kBarCount; i++) {
        float r[4];
        BarAt(0, 0, r, i);
        bool done = i == kBarDone, cancel_button = i == kBarCancel;
        bool size = i == kBarSmaller || i == kBarBigger;
        // - and + wait for a control to be picked, Hide for one that can be hidden (none of the menus')
        bool hideable = (!MenuPreview() || MenuExtraOrStick(g_selected)) && Hideable(g_selected);
        int alpha = (size && g_selected < 0) || (i == kBarHide && !hideable) ? 90 : 240;
        const char* label = i == kBarHide && hideable && g_layout[size_t(g_selected)].hidden ? "SHOW" : kBarLabels[i];
        const float round = h * 0.022f;
        ImU32 fill = done ? IM_COL32(205, 152, 58, 240) : cancel_button ? IM_COL32(72, 20, 22, 235) : IM_COL32(38, 32, 24, 235);
        ImU32 edge = done ? IM_COL32(245, 205, 120, alpha) : cancel_button ? IM_COL32(170, 60, 58, alpha) : IM_COL32(120, 98, 64, alpha);
        ImU32 text = done ? IM_COL32(255, 244, 214, 255)
                     : cancel_button ? IM_COL32(244, 112, 100, alpha)
                     : i == kBarHide ? IM_COL32(205, 205, 200, alpha)
                                     : IM_COL32(244, 210, 130, alpha);
        dl->AddRectFilled(ImVec2(r[0], r[1]), ImVec2(r[2], r[3]), fill, round);
        dl->AddRect(ImVec2(r[0], r[1]), ImVec2(r[2], r[3]), edge, round, 0, th * 0.8f);
        CentredText(dl, ImVec2((r[0] + r[2]) / 2, (r[1] + r[3]) / 2), h * (size ? 0.06f : 0.042f), text, app::Ui(label).c_str());
    }
    if (!g_edit_xbox) {  // tombol ganti halaman, di bawah RESET
        const ImVec4 r = PageButtonRect();
        const float round = h * 0.022f;
        dl->AddRectFilled(ImVec2(r.x, r.y), ImVec2(r.z, r.w), IM_COL32(38, 32, 24, 235), round);
        dl->AddRect(ImVec2(r.x, r.y), ImVec2(r.z, r.w), IM_COL32(120, 98, 64, 240), round, 0, th * 0.8f);
        CentredText(dl, ImVec2((r.x + r.z) / 2, (r.y + r.w) / 2), h * 0.042f, IM_COL32(244, 210, 130, 240),
                    MenuPreview() ? "ANALOG" : "D-PAD");  // nama halaman tujuan
    }
    const std::string hint = app::Ui(MenuPreview() ? "MENU BUTTONS: DRAG TO MOVE, PINCH OR - + TO RESIZE. L R L2 R2 L3 R3 AND STICKS: PICK, THEN SHOW"
                                     : XboxPreview() ? "XBOX: DRAG CONTROLS TO MOVE, PINCH OR - + TO RESIZE"
                                                     : "MATCH: DRAG CONTROLS TO MOVE, PINCH OR - + TO RESIZE");
    const float size = h * 0.034f;
    const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, hint.c_str());
    const ImVec2 mid(Width() / 2, (kBarY + kBarH + 0.047f) * h);
    dl->AddRectFilled(ImVec2(mid.x - ts.x / 2 - h * 0.04f, mid.y - ts.y / 2 - h * 0.012f), ImVec2(mid.x + ts.x / 2 + h * 0.04f, mid.y + ts.y / 2 + h * 0.012f),
                      IM_COL32(16, 14, 11, 228), h * 0.025f);
    dl->AddRect(ImVec2(mid.x - ts.x / 2 - h * 0.04f, mid.y - ts.y / 2 - h * 0.012f), ImVec2(mid.x + ts.x / 2 + h * 0.04f, mid.y + ts.y / 2 + h * 0.012f),
                IM_COL32(110, 95, 70, 200), h * 0.025f, 0, th * 0.7f);
    CentredText(dl, mid, size, IM_COL32(244, 232, 205, 235), hint.c_str());
}


}  // namespace

// 0.6.39 (the player: "mirip 100%"): the game's own hint, cut from the player's screenshots (2400x1080, tools/hint_art.py): the
// patch is drawn at pixel (px, py) of such a screenshot, so on a screen whose bar has the same paper it joins the game's own
bool DrawHintPatch(ImDrawList* dl, const char* name, float px, float py) {
    const Art* a = FindArt(name);
    if (!a) return false;
    const Pic pic = Picture();
    const float pw = (name[2] == 'a' ? 262.0f : 246.0f) / 2400.0f * pic.w, ph = 60.0f / 1080.0f * pic.h;
    const ImVec2 p0(pic.x + px / 2400.0f * pic.w, pic.y + py / 1080.0f * pic.h);
    const ImVec2 p1(p0.x + pw, p0.y), p2(p0.x + pw, p0.y + ph), p3(p0.x, p0.y + ph);
    const bool down = std::any_of(g_fingers.begin(), g_fingers.end(), [&](const Finger& f) {
        return f.role == Role::SceneTap && f.x >= p0.x && f.x <= p2.x && f.y >= p0.y && f.y <= p2.y;
    });
    const ImU32 tint = down ? IM_COL32(205, 205, 205, 255) : IM_COL32(255, 255, 255, 255);
    dl->PrimReserve(6, 4);
    dl->PrimQuadUV(p0, p1, p2, p3, a->uv0, ImVec2(a->uv1.x, a->uv0.y), a->uv1, ImVec2(a->uv0.x, a->uv1.y), tint);
    return true;
}

// fallback below: the game's own hint "A <word>", drawn as near as the overlay can:
// (when the cut patch is missing)
// the game's own hint "A <word>", drawn as near as the overlay can: the green glossy A and the word in bold black, on the
// pale paper strip when the screen has none of its own (strip). TERUKUR by eye from the player's screenshots (2400x1080): the
// A badge about 50 px across (r 0.023 of the picture's height), the word starting 10 px right of it, about 0.037 high
void DrawHint(ImDrawList* dl, float cx, float cy, const char* word, bool strip, float strip_x0, float strip_x1) {
    const Pic pic = Picture();
    const float r = 0.0235f * pic.h;
    const ImVec2 c(pic.x + cx * pic.w, pic.y + cy * pic.h);
    const float size = 0.040f * pic.h;
    const std::string w = app::Ui(word);
    const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, w.c_str());
    const ImVec2 tl(c.x + r + 0.0042f * pic.w, c.y - ts.y / 2);
    const float x0 = pic.x + strip_x0 * pic.w, x1 = pic.x + strip_x1 * pic.w;
    const float y0 = c.y - 0.040f * pic.h, y1 = c.y + 0.040f * pic.h;
    const bool down = std::any_of(g_fingers.begin(), g_fingers.end(), [&](const Finger& f) {
        return f.role == Role::SceneTap && f.x >= x0 && f.x <= x1 && f.y >= y0 && f.y <= y1;
    });
    if (strip) {  // soft, uneven edge: a faint wider layer, the strip, a darker lower edge
        const float k = (y1 - y0) * 0.5f;
        dl->AddRectFilled(ImVec2(x0 - k * 0.25f, y0 - k * 0.12f), ImVec2(x1 + k * 0.25f, y1 + k * 0.12f), IM_COL32(236, 233, 214, 90), k * 0.2f);
        dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), down ? IM_COL32(214, 211, 190, 245) : IM_COL32(238, 235, 216, 245), k * 0.12f);
        dl->AddRectFilled(ImVec2(x0, y1 - k * 0.22f), ImVec2(x1, y1), IM_COL32(190, 186, 160, 120), k * 0.12f);
    } else if (down) {
        dl->AddCircleFilled(c, r * 1.5f, IM_COL32(255, 255, 255, 70));
    }
    // the badge: dark rim, green body, pale gloss on the upper half, the white letter
    dl->AddCircleFilled(c, r + 1.5f, IM_COL32(8, 70, 18, 255));
    dl->AddCircleFilled(c, r, IM_COL32(40, 165, 55, 255));
    dl->AddCircleFilled(ImVec2(c.x, c.y - r * 0.34f), r * 0.66f, IM_COL32(160, 240, 160, 85));
    CentredText(dl, ImVec2(c.x + 0.6f, c.y + 0.6f), r * 1.4f, IM_COL32(0, 50, 10, 200), "A");
    CentredText(dl, c, r * 1.4f, IM_COL32(255, 255, 255, 255), "A");
    // the word, bold by a second pass a pixel over, a faint pale halo as the game's has on its strip
    dl->AddText(ImGui::GetFont(), size, ImVec2(tl.x + 1.4f, tl.y + 1.2f), IM_COL32(255, 255, 255, 60), w.c_str());
    dl->AddText(ImGui::GetFont(), size, ImVec2(tl.x + 0.9f, tl.y), IM_COL32(18, 18, 18, 255), w.c_str());
    dl->AddText(ImGui::GetFont(), size, tl, IM_COL32(18, 18, 18, 255), w.c_str());
}

// 0.6.46: one strip; darker while a finger is on it
void DrawStrip(ImDrawList* dl, const char* art, bool right) {
    // 0.2.5: slot kosong di bar = gambar polos tanpa kertas; bar penuh = gambar bertepi kertas di luar bar
    const bool in_bar = std::string_view(art) == "h_select" && game::FeBarASlot() >= 0.0f;
    const Art* a = FindArt(in_bar ? "h_select_bar" : art);
    if (!a) return;
    const ImVec4 r = StripRect(art, right);
    const bool down = std::any_of(g_fingers.begin(), g_fingers.end(), [&](const Finger& f) {
        return f.role == Role::SceneTap && StripHit(art, right, f.x, f.y);
    });
    const ImU32 tint = down ? IM_COL32(180, 180, 180, 255) : IM_COL32(255, 255, 255, 255);
    dl->PrimReserve(6, 4);  // the font atlas is the list's texture, as for the other art
    dl->PrimQuadUV(ImVec2(r.x, r.y), ImVec2(r.z, r.y), ImVec2(r.z, r.w), ImVec2(r.x, r.w), a->uv0, ImVec2(a->uv1.x, a->uv0.y), a->uv1,
                   ImVec2(a->uv0.x, a->uv1.y), tint);
}

// 0.6.48: a picture of the atlas into a draw list (the settings panel's background); false when it did not load
// as DrawArtImage, a part of the image only (f0 to f1, fractions of it), tinted
bool DrawArtPart(ImDrawList* dl, const char* name, ImVec2 a, ImVec2 b, ImVec2 f0, ImVec2 f1, ImU32 tint) {
    const Art* art = FindArt(name);
    if (!art) return false;
    const ImVec2 d(art->uv1.x - art->uv0.x, art->uv1.y - art->uv0.y);
    dl->AddImage(ImGui::GetIO().Fonts->TexID, a, b, ImVec2(art->uv0.x + d.x * f0.x, art->uv0.y + d.y * f0.y),
                 ImVec2(art->uv0.x + d.x * f1.x, art->uv0.y + d.y * f1.y), tint);
    return true;
}

bool DrawArtImage(ImDrawList* dl, const char* name, ImVec2 a, ImVec2 b) {
    const Art* art = FindArt(name);
    if (!art) return false;
    dl->PrimReserve(6, 4);
    dl->PrimQuadUV(a, ImVec2(b.x, a.y), b, ImVec2(a.x, b.y), art->uv0, ImVec2(art->uv1.x, art->uv0.y), art->uv1,
                   ImVec2(art->uv0.x, art->uv1.y), IM_COL32_WHITE);
    return true;
}

void Draw() {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    bool editing = g_editing;
    float h = Height();
    float th = std::max(2.0f, h / 360.0f);
    const bool all = editing || Shown();  // the controls; with a pad plugged in and no touch only the gear stays
    if (!all && !GearShown()) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    // Match the settings panel typography throughout Edit Layout, including the editor bar and HUD labels.
    ImFont* editor_font = editing ? ui::BoldFont() : nullptr;
    if (editor_font) ImGui::PushFont(editor_font);
    if (editing) {
        // 0.2.5 (the player's request): a black background, not the game and the settings panel dimmed behind the controls
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(Width(), h), IM_COL32(0, 0, 0, 255));
        // XBOX editing is for controller buttons only; do not show draggable HUD bounding boxes
        // (speedometer, minimap, race info, EA Trax) over the pad layout.
        // HUD overlays are intentionally excluded from every Edit Layout mode.
    }
    // on the MENUS page the picked control's whole group is marked
    int picked_group = g_selected >= 0 ? MenuGroup(size_t(g_selected)) : -1;
    for (size_t i = 0; i < kButtonCount; i++) {
        const Button& b = kButtons[i];
        if (!ButtonShown(i) || (app::MenuOpen() && b.press != kPanel && !editing && !AdjustPreview(i))) continue;
        if (!all && b.press != kPanel) continue;
        float cx, cy;
        Centre(i, cx, cy);
        float r = Radius(i);
        bool hidden = (!MenuPreview() || MenuExtra(i)) && g_layout[i].hidden;  // the menus' D-pad and A B X Y are never hidden; L R L2 R2 L3 R3 can be (0.1.24)
        bool on = !editing && (g_pressed[i] || (kButtons[i].press == kAnalogY && SkillNow().held) ||
                               (kButtons[i].press == kAnalogLT && MatchPlayTouch() && TurboLevel()));  // SKILL: lit while touched
        int fade = hidden ? 40 : 100;  // a hidden control shows faint in the editor
        float layout_opacity = g_opacity;
        if ((!MenuPreview() || MenuExtra(i)) && !FeFace(i) && !FeDpad(i)) g_opacity *= g_layout[i].alpha;  // BUTTON OPACITY
        DrawControl(dl, i, on, fade, th);
        // turbo: panah arah geser, atas = kuning, kanan = merah; yang sedang aktif diperbesar
        if (!editing && kButtons[i].press == kAnalogLT && MatchPlayTouch()) {
            const uint8_t level = TurboLevel();
            for (int d = 1; d <= 2; d++) {
                const float ux = d == 2 ? 1.0f : 0.0f, uy = d == 1 ? -1.0f : 0.0f;
                const float grow = level == d ? 1.35f : 1.0f;
                const float base_r = r * 1.08f, tip_r = base_r + r * 0.28f * grow, half = r * 0.22f * grow;
                const ImVec2 tip(cx + ux * tip_r, cy + uy * tip_r);
                const ImVec2 b1(cx + ux * base_r - uy * half, cy + uy * base_r + ux * half);
                const ImVec2 b2(cx + ux * base_r + uy * half, cy + uy * base_r - ux * half);
                dl->AddTriangleFilled(tip, b1, b2, d == 1 ? IM_COL32(255, 210, 40, 235) : IM_COL32(235, 55, 45, 235));
                dl->AddTriangle(tip, b1, b2, IM_COL32(0, 0, 0, 170), std::max(1.0f, r * 0.03f));
            }
        }
        // 0.1.6: in a match the SKILL button (Y) swipes: four arrows just outside it, the one swiped lit (Dpad + L)
        if (kSportGestures && !editing && kButtons[i].press == kAnalogY && MatchPlayTouch()) {
            const SkillPad sk = SkillNow();
            const int dir = sk.dir;
            const ImVec2 at(cx, cy);
            const float ang[4] = {-kPi / 2, kPi / 2, kPi, 0};  // up, down, left, right (y down on the screen)
            for (int d = 0; d < 4; d++) {
                const float a = ang[d], ca = std::cos(a), sa = std::sin(a);
                // 0.2.0.devbug45 (request): smaller arrows INSIDE the icon's rim, as the analog stick's icon has them.
                const float tip_r = r * 0.90f, base_r = r * 0.76f, half = r * 0.075f;
                const ImVec2 tip(at.x + ca * tip_r, at.y + sa * tip_r);
                const ImVec2 b1(at.x + ca * base_r - sa * half, at.y + sa * base_r + ca * half);
                const ImVec2 b2(at.x + ca * base_r + sa * half, at.y + sa * base_r - ca * half);
                dl->AddTriangleFilled(tip, b1, b2, d == dir ? Fade(kSaffron, 255) : Fade(kCream, 225));
                dl->AddTriangle(tip, b1, b2, Fade(0, 0, 0, 150), std::max(1.0f, r * 0.025f));  // dark edge
            }
        }
        g_opacity = layout_opacity;
        if ((editing && (int(i) == g_selected || (picked_group >= 0 && MenuGroup(i) == picked_group) ||
                         (g_selected >= 0 && LayoutDpad(i) && LayoutDpad(size_t(g_selected))))) ||
            (!editing && AdjustPreview(i)))
            DrawOutline(dl, i, IM_COL32(255, 200, 60, 255), th);
        if (editing && hidden) {
            float k = r * 0.6f;
            dl->AddLine(ImVec2(cx - k, cy - k), ImVec2(cx + k, cy + k), IM_COL32(255, 80, 60, 220), th);
            dl->AddLine(ImVec2(cx - k, cy + k), ImVec2(cx + k, cy - k), IM_COL32(255, 80, 60, 220), th);
        }
    }
    // 0.6.29: a replay's touched prompt glows, so the press shows (the game's own icon is under it)
    if (!editing && ReplayButtonsOnly()) {
        const Pic pic = Picture();
        for (const Finger& f : g_fingers) {
            if (f.role != Role::Replay) continue;
            for (const ReplayZone& z : kReplayZones) {
                if (kButtons[f.button].press != z.press) continue;
                const float cy = pic.y + (z.press == kAnalogX ? 0.771f : 0.835f) * pic.h;
                const float cx = pic.x + 0.590f * pic.w;
                dl->AddCircleFilled(ImVec2(cx, cy), 0.034f * pic.h, IM_COL32(255, 255, 255, 110));
                dl->AddCircle(ImVec2(cx, cy), 0.034f * pic.h, IM_COL32(255, 255, 255, 230), 0, 2.0f);
            }
        }
    }
    // 0.1.6: SPRINT lights above the left stick while RT is held in a match (the stick's far reach or a pad's R)
    if (!editing && !app::MenuOpen() && g_sprint_label) {
        const std::string text = app::Ui("TURBO");
        const float size = h * 0.055f;
        const ImVec2 at(g_layout[kStick].x * Width(), g_layout[kStick].y * h - Radius(kStick) * 1.55f);
        CentredText(dl, ImVec2(at.x + th, at.y + th), size, IM_COL32(0, 0, 0, 190), text.c_str());
        CentredText(dl, at, size, IM_COL32(255, 200, 60, 255), text.c_str());
    }
    // 0.6.8: the title's hint, in place of the START pill: a slow pulse, low and centred
    if (!editing && !app::MenuOpen() && SceneNow() == game::Scene::Start && !game::TitleTextPatched() && game::TitleTouchReady()) {
        const float pulse = 0.65f + 0.35f * std::sin(float(NowMs() % 2000) / 2000.0f * 6.2831853f);
        const ImU32 shadow = IM_COL32(0, 0, 0, int(160 * pulse)), white = IM_COL32(255, 255, 255, int(255 * pulse));
        const std::string text = app::Ui("TOUCH TO CONTINUE");
        const ImVec2 at(Width() / 2, h * 0.88f);
        CentredText(dl, ImVec2(at.x + th, at.y + th), h * 0.05f, shadow, text.c_str());
        CentredText(dl, at, h * 0.05f, white, text.c_str());
    }
    if (MenuStripsShown()) {  // 0.6.46
        DrawStrip(dl, "h_select", true);
    }
    // devbug34: the sticks follow `all` like the buttons: with a pad plugged in and no touch for kShownMs they went on
    // showing (only the gear was meant to stay)
    if (editing || (!editing && all && !FeMenu() && !app::MenuOpen()))  // 0.1.24: juga di halaman D-PAD editor
        for (size_t s : {kStick, kRStick}) DrawStick(dl, th, s);
    else if (!editing && !FeMenu())  // the settings panel is open: the stick its BUTTON rows adjust shows
        for (size_t s : {kStick, kRStick})
            if (AdjustPreview(s)) DrawStick(dl, th, s);
    if (editing) {
        if (g_selected >= 0 && IsStick(size_t(g_selected))) {
            size_t s = size_t(g_selected);
            ImVec2 at(g_layout[s].x * Width(), g_layout[s].y * h);
            dl->AddCircle(at, Radius(s) + th * 2, IM_COL32(255, 200, 60, 255), 64, th * 1.5f);
        }
        DrawEditorBar(dl, th);
    }
    if (editor_font) ImGui::PopFont();
}

// ---- the layout's settings, for the game's options (Recomp Settings, TOUCH); game thread, each saved at once

namespace {

uint32_t Percent(float f) { return uint32_t(std::lround(f * 100.0f)); }

}  // namespace

uint32_t ControlsOpacity() {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    return Percent(g_opacity);
}

// 20% to 100% in steps of 5
void StepOpacity(int step) {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    g_opacity = float(std::clamp(int(Percent(g_opacity)) + step * 5, 20, 100)) / 100.0f;
    SaveLayout();
}

uint32_t ControlsSize() {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    return Percent(g_scale);
}

// 50% to 150% in steps of 5
void StepSize(int step) {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    g_scale = float(std::clamp(int(Percent(g_scale)) + step * 5, 50, 150)) / 100.0f;
    SaveLayout();
}

// ---- one control's settings (BUTTON rows): which control, its size, place, opacity and whether it shows. The layout
// editor does the same by drag; these are for exact values. game thread, each saved at once

namespace {

// every control of the layout but the settings gear and the car's RESET, which no layout shows
bool Adjustable(size_t i) {
    if (i >= kButtonCount) return true;
    int p = kButtons[i].press;
    if (XboxOnly(p) && g_look_match) return false;
    if (g_look_match && MatchGone(p)) return false;
    return p != kResetCar && p != kPanel;
}

Place& Adjusted() { return g_layout[g_adjust]; }

float DefaultRadius(size_t i) { return Defaults()[i].r; }

void AdjustChanged() {
    g_adjust_ms = NowMs();
    SaveLayout();
}

}  // namespace

std::string AdjustName() {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    if (g_adjust == kStick) return "LEFT STICK";
    if (g_adjust == kRStick) return g_look_match ? "SKILL" : "RIGHT STICK";
    std::string name = kButtons[g_adjust].label;
    for (char& c : name) c = char(std::toupper(uint8_t(c)));
    std::string_view id = kButtons[g_adjust].id;
    if (id.starts_with("dpad_")) name = "DPAD " + name;
    return name;
}

// the next or the previous control; the control shows over the panel from then on
void StepAdjust(int step) {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    for (size_t n = 0; n < kPlaces; n++) {
        g_adjust = (g_adjust + (step < 0 ? kPlaces - 1 : 1)) % kPlaces;
        if (Adjustable(g_adjust)) break;
    }
    g_adjust_ms = NowMs();
}

// its size as a share of the size the reset gives it, 25% to 400% in steps of 5 (the radius stays 0.02 to 0.25 screen heights)
uint32_t AdjustSize() {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    return Percent(Adjusted().r / DefaultRadius(g_adjust));
}

void StepAdjustSize(int step) {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    int pct = std::clamp(int(Percent(Adjusted().r / DefaultRadius(g_adjust))) + step * 5, 25, 400);
    Adjusted().r = std::clamp(DefaultRadius(g_adjust) * float(pct) / 100.0f, kMinRadius, kMaxRadius);
    AdjustChanged();
}

// its centre as a share of the screen's width (x) or height (y), 0% to 100% in steps of 1
uint32_t AdjustPosition(bool y) {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    return Percent(y ? Adjusted().y : Adjusted().x);
}

void StepAdjustPosition(bool y, int step) {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    float& v = y ? Adjusted().y : Adjusted().x;
    v = float(std::clamp(int(Percent(v)) + step, 0, 100)) / 100.0f;
    AdjustChanged();
}

// its own opacity on top of the layout's, 20% to 100% in steps of 5
uint32_t AdjustOpacity() {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    return Percent(Adjusted().alpha);
}

void StepAdjustOpacity(int step) {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    Adjusted().alpha = float(std::clamp(int(Percent(Adjusted().alpha)) + step * 5, 20, 100)) / 100.0f;
    AdjustChanged();
}

bool AdjustShown() {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    return !Adjusted().hidden;
}

void StepAdjustShown() {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    if (Hideable(int(g_adjust))) Adjusted().hidden = !Adjusted().hidden;
    AdjustChanged();
}

void LoadArt() {
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    SDL_Surface* loaded[std::size(g_art)] = {};
    for (size_t i = 0; i < std::size(g_art); i++) {
        std::string file = std::string("touch/") + g_art[i].name + ".png";  // the APK's assets
        // 0.2.7: cld_* (the defence picture's tiles) are the player's too; "cl_" alone missed them, so they were looked for in the APK
        const bool custom = std::string_view(g_art[i].name).starts_with("cl_") || std::string_view(g_art[i].name).starts_with("cld_");
        if (custom) file = (app::ExeDir() / "custom_theme" / (std::string(g_art[i].name) + ".png")).string();  // the player's own
        SDL_Surface* s = SDL_LoadPNG(file.c_str());
        if (s) {
            loaded[i] = SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32);
            SDL_DestroySurface(s);
        }
        if (!loaded[i]) {
            if (!custom) LOGW("touch: no art %s: %s", file.c_str(), SDL_GetError());  // a custom tile is missing until a picture is picked
            continue;
        }
        g_art[i].rect = atlas->AddCustomRectRegular(loaded[i]->w, loaded[i]->h);
        g_art[i].aspect = float(loaded[i]->h) / float(loaded[i]->w);
    }
    // built now, with the art: the backend uploads the atlas as it is. Its width is otherwise the glyphs' alone, too
    // narrow for the brake pedal
    atlas->TexDesiredWidth = 2048;
    unsigned char* pixels;
    int width, height;
    atlas->GetTexDataAsRGBA32(&pixels, &width, &height);
    for (size_t i = 0; i < std::size(g_art); i++) {
        SDL_Surface* s = loaded[i];
        if (!s) continue;
        const ImFontAtlasCustomRect* r = atlas->GetCustomRectByIndex(g_art[i].rect);
        for (int y = 0; y < s->h; y++)
            std::memcpy(pixels + (size_t(r->Y + y) * width + r->X) * 4, static_cast<uint8_t*>(s->pixels) + size_t(y) * s->pitch,
                        size_t(s->w) * 4);
        atlas->CalcCustomRectUV(r, &g_art[i].uv0, &g_art[i].uv1);
        SDL_DestroySurface(s);
    }
}

const char* StickModeName() {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    return g_fixed_sticks ? "FIXED" : "FLOATING";
}

// AUTO, ON, OFF: whether the match look follows the match (game::InMatch) or is forced
const char* MatchLookName() {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    return kMatchNames[g_match_mode.load()];
}

// AUTO or ALL: whether the controls fit the front end's scene (MENU BUTTONS)
const char* SceneButtonsName() {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    return g_scene_auto ? "AUTO" : "ALL";
}

// 2026-12-18: CONTROL TYPE dihapus dari panel; selalu MODERN (fungsi dipertahankan untuk host.h)
const char* ControlTypeName() { return "MODERN"; }

void StepControlType(int) {}

// 0.2.7: the row THEME shows only while CONTROL TYPE is MODERN (not XBOX, not TOUCH (COMING SOON))
bool ControlThemeShown() {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    return true;  // 2026-12-18: THEME selalu tampil (hanya MODERN)
}

bool ControlThemeCustom() {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    return g_theme.load() == kThemeCustom;
}

const char* ControlThemeName() {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    return kThemeNames[std::min<int>(g_theme.load(), kThemeCount - 1)];
}

void StepControlTheme(int step) {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    g_theme = uint8_t((int(g_theme.load()) + (step < 0 ? kThemeCount - 1 : 1)) % kThemeCount);
    SaveLayout();
}

void StepSceneButtons(int) {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    g_scene_auto = !g_scene_auto;
    g_fingers.clear();
    Recount();
    SaveLayout();
}

void StepMatchLook(int step) {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    // 0.1.17: hanya AUTO (0) dan OFF (2); ON (1) dibuang karena menampilkan ikon match di luar pertandingan
    (void)step;
    g_match_mode = uint8_t(g_match_mode.load() == 0 ? 2 : 0);
    SyncLook();
    SaveLayout();
}

const char* MatchRoleName() {
    switch (g_role_mode.load()) {
        case 1: return "HAS BALL";
        case 2: return "NO BALL";
        default: return g_defending ? "AUTO (NO BALL)" : "AUTO (HAS BALL)";
    }
}

void StepMatchRole(int step) {
    uint8_t m = uint8_t((int(g_role_mode.load()) + (step < 0 ? 2 : 1)) % 3);
    g_role_mode = m;
    g_defending = m == 2;  // AUTO starts from attack until the game shows otherwise
}

bool RoleAuto() { return g_role_mode.load() == 0; }

int MyTeam() { return g_my_team.load(); }  // no lock: read on the input thread every pad poll; set once by LoadLayout
float HudAspect() { return g_hud_aspect.load(); }
float HudSqueeze() {
    const float a = game::Aspect(), h = g_hud_aspect.load();
    return a > h * 1.005f ? h / a : 1.0f;
}  // 0.1.4: any thread (the renderer reads it every draw); set once by LoadLayout

void SetDefending(bool defending) {
    if (RoleAuto()) g_defending = defending;
}

void ResetRole() {
    if (RoleAuto()) g_defending = false;
}

void StepStickMode(int) {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    g_fixed_sticks = !g_fixed_sticks;
    SaveLayout();
}

// the controls over the screen to drag where they go, Done or Cancel in the bar at the top, Android's back cancels
void EditLayout() {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    // the touch that picked the row is the menu's, not the editor's
    g_fingers.clear();
    Recount();
    // 0.2.5 (the player's request): in a match the game stands still while the layout is edited. The settings panel opens
    // with the match still running behind it (the gear's Start is for racing games, Racing() is false here), so a Start is
    // given to the game now, unless its pause menu is up already
    if (game::InMatch() && game::PlayActive() && !game::MatchPaused()) g_edit_pause_until = NowMs() + 100;
    OpenEditor();
}

void PadUsed() { input::g_touch = false; }

// 0.1.7: a controller's Select (Back) press opens and closes the settings panel, like the gear
void PadSelect() {
    std::lock_guard lock(g_lock);
    EnsureLayout();
    if (g_editing) return;  // the layout editor has its own way out
    if (game::ReplayActive()) return;  // its own menu
    PressGear();
}

}  // namespace touch

namespace input {

bool TouchActive() { return g_touch; }

}  // namespace input
