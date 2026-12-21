#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>

#include "app/app.h"
#include "common/options.h"

namespace game {

// the interface width setting (INTERFACE WIDTH, saved as aspect_ratio): the ratio in hundredths, 0 the whole screen;
// 133 is the Xbox picture as it was (4:3), the others stretch it to that shape, letterboxed on the screen
struct AspectChoice {
    uint32_t code;
    float ratio;
    const char* name;
};
inline constexpr AspectChoice kAspects[] = {
    {133, 4.0f / 3.0f, "ORIGINAL (4:3)"}, {178, 16.0f / 9.0f, "16:9"}, {200, 18.0f / 9.0f, "18:9"},
    {0, 0.0f, "FULL SCREEN"},
};

// the screen's shape, 4:3 at the narrowest
inline float ScreenAspect() {
    // asked per HUD point: the desktop mode lookup only runs when the resolution setting changes
    static std::atomic<uint64_t> key{~0ull};
    static std::atomic<float> aspect{16.0f / 9.0f};
    const app::Settings& s = app::Get();
    uint64_t k = uint64_t(s.width) << 32 | s.height;
    if (key.exchange(k) != k) {
        app::Mode m = app::Output();
        aspect = std::max(float(m.width) / std::max(m.height, 1u), 4.0f / 3.0f);
    }
    return aspect;
}

// the output's shape: the frame is shown that wide, letterboxed on the screen when it is not the screen's
inline float Aspect() {
    uint32_t code = Opt().aspect_ratio;
    for (const AspectChoice& a : kAspects)
        if (a.code == code && a.ratio > 0) return a.ratio;
    return ScreenAspect();
}

}  // namespace game
