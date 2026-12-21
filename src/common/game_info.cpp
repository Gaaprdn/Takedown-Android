#include "common/fe_mouse.h"
#include <toml++/toml.hpp>

#include "app/app.h"
#include "audio/output.h"
#include "common/menu.h"
#include "common/mouse_keyboard.h"
#include "common/options.h"
#include "common/pad_binds.h"

namespace game {

namespace {

// port 0 has the touch controls, the keyboard and mouse; the game sees no input while the panel is open
void Pad(int port, input::Pad& pad) {
    input::SeenPad(pad);
    if (port == 0) pad.connected = true;
    const bool panel = app::MenuOpen();
    if (!panel && port == 0) input::Keyboard(pad);
    const bool consumed = OptionsMenuPad(port, pad);
    const bool camera = !panel && (CinematicPad(port, pad) | ReplayPad(port, pad));  // both see the pad
    if (panel || consumed || camera)
        pad = input::Pad{.connected = pad.connected};
}

// no vibration while the keyboard and mouse are in use
void Rumble(int port, uint16_t& left, uint16_t& right) {
    if (port != 0 || !input::KeyboardActive()) return;
    left = 0;
    right = 0;
}

// what the options list cannot hold
void Load(const void* table) {
    const toml::table& t = *static_cast<const toml::table*>(table);
    Options& o = Opt();
    std::string language = t["language"].value_or(o.language);
    // a language no longer offered (French, German, Italian, Spanish) goes back to English
    if (KnownLanguage(language) && LanguageAvailable(language)) o.language = language;
    if (const toml::table* keys = t["keys"].as_table())
        for (auto&& [id, value] : *keys)
            if (auto v = value.value<std::string>()) o.keys[std::string(id.str())] = *v;
    if (const toml::table* pad = t["pad"].as_table())
        for (auto&& [id, value] : *pad)
            if (auto v = value.value<std::string>()) o.pad[std::string(id.str())] = *v;
}

// after the settings load, before boot
void Init() {
    BootLanguage();  // latched before the options can change the setting
    input::LoadBindings();
    input::LoadPadBindings();
    audio::SetOutputMode(Opt().audio_output);
}

void Save(void* table) {
    toml::table& t = *static_cast<toml::table*>(table);
    const Options& o = Opt();
    t.insert("language", o.language);
    toml::table keys;
    for (const auto& [id, value] : o.keys) keys.insert(id, value);
    t.insert("keys", keys);
    toml::table pad;
    for (const auto& [id, value] : o.pad) pad.insert(id, value);
    t.insert("pad", pad);
}

}  // namespace

Options& Opt() {
    static Options o;
    return o;
}

const std::string& BootLanguage() {
    static const std::string language = Opt().language;
    return language;
}

}  // namespace game

const app::GameInfo app::kGame = {
    .title = L"B3 Takedown",
    .short_title = L"B3 Takedown",
    .name = L"Burnout 3",
    .log = "burnout3",
    .settings = "burnout3.toml",
    .splash = nullptr,
    .missing = L"Put the game in the PrdnID/Burnout3 folder on the phone's storage: its disc image (.iso), or default.xbe "
               L"with the disc's data folder beside it.",
    .images = {{"default.xbe", "Burnout 3"}},
    .options = {{"fps_overlay", nullptr, &game::Opt().fps_overlay},
                {"graphics_quality", nullptr, &game::Opt().graphics_quality},
                {"gfx_bloom", &game::Opt().gfx_bloom, nullptr},
                {"gfx_shadows", &game::Opt().gfx_shadows, nullptr},
                {"gfx_reflections", &game::Opt().gfx_reflections, nullptr},
                {"gfx_waterdrops", &game::Opt().gfx_waterdrops, nullptr},
                {"gfx_fxaa", &game::Opt().gfx_fxaa, nullptr},
                {"gfx_secondary_full", &game::Opt().gfx_secondary_full, nullptr},
                {"gfx_tex_full", &game::Opt().gfx_tex_full, nullptr},
                {"gfx_tex_detail", nullptr, &game::Opt().gfx_tex_detail},
                {"gfx_aniso", nullptr, &game::Opt().gfx_aniso},
                {"music_restored", &game::Opt().music_restored, nullptr},
                {"cheat_nos", &game::Opt().cheat_nos, nullptr},
                {"cheat_speedbreaker", &game::Opt().cheat_speedbreaker, nullptr},
                {"cheat_cash", &game::Opt().cheat_cash, nullptr},
                {"cheat_no_police", &game::Opt().cheat_no_police, nullptr},
                {"cheat_unlock_all", &game::Opt().cheat_unlock_all, nullptr},
                {"cheat_drag_shift", &game::Opt().cheat_drag_shift, nullptr},
                {"cheat_no_traffic", &game::Opt().cheat_no_traffic, nullptr},
                {"skip_movies", &game::Opt().skip_movies, nullptr},
                // 0.2.1: hud_log is not read from burnout3.toml (it stays off). 0.2.6: gpu_log and perf_log come back, but only
                // count while dev_mode is on (10 taps on "N Yoga P" in CREDITS); see GpuLogOn()/PerfLogOn() in options.h
                {"dev_mode", &game::Opt().dev_mode, nullptr},
                {"gpu_log", &game::Opt().gpu_log, nullptr},
                {"perf_log", &game::Opt().perf_log, nullptr},
                {"audio_output", nullptr, &game::Opt().audio_output},
                {"aspect_ratio", nullptr, &game::Opt().aspect_ratio},
                {"color_style", nullptr, &game::Opt().color_style},
                {"res_level", nullptr, &game::Opt().res_level}},
    .load = game::Load,
    .save = game::Save,
    .init = game::Init,
    .loaded = nullptr,
    .window = nullptr,
    .message = nullptr,
    .ui = app::DrawUi,
    .pad = game::Pad,
    .rumble = game::Rumble,
};
