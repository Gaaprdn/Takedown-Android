// mixer output through an SDL audio stream (AAudio underneath): the 5.1 mix folded to the stereo pair Android plays
#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

#include "audio/output.h"
#include "common/hudlog.h"
#include "common/music.h"
#include "common/replay_audio.h"
#include "common/video.h"
#include "core/log.h"
#include "host.h"

namespace audio {

namespace {

constexpr float kCentreFold = 0.707f;
constexpr uint32_t kBlock = kRate / 100;  // frames the mixer renders a call: 10 ms

std::atomic<uint32_t> g_mode{kOutputAuto};
std::atomic<bool> g_paused{false};
SDL_AudioStream* g_stream = nullptr;
std::mutex g_stream_m;                 // g_stream: SetPaused dan pengawas
std::atomic<uint64_t> g_last_feed{0};  // SDL_GetTicks saat SDL terakhir meminta audio

struct Pump {
    std::function<void(float*, uint32_t)> render;
    std::vector<float> mix = std::vector<float>(kBlock * kChannels);
    std::vector<float> out;  // stereo frames rendered, not yet handed to SDL
    float peak_game = 0.0f;  // tahap 5: loudest sample of the game's mix (before music) in this window
    float peak_out = 0.0f;   // the same for what goes to SDL
    uint32_t blocks = 0;
};

// L = FL + kCentreFold C + BL and R = FR + kCentreFold C + BR without the sub; mono hears the average of the two
void Fold(const float* in, uint32_t frames, bool mono, std::vector<float>& out) {
    for (uint32_t i = 0; i < frames; i++) {
        const float* f = in + size_t(i) * kChannels;
        float c = f[Centre] * kCentreFold;
        float l = f[FrontLeft] + c + f[BackLeft];
        float r = f[FrontRight] + c + f[BackRight];
        if (mono) l = r = (l + r) * 0.5f;
        out.push_back(l);
        out.push_back(r);
    }
}

void SDLCALL Feed(void* user, SDL_AudioStream* stream, int additional, int) {
    auto& p = *static_cast<Pump*>(user);
    g_last_feed = SDL_GetTicks();
    constexpr int kFrameBytes = 2 * sizeof(float);
    size_t want = size_t(std::max(additional, 0) / kFrameBytes) * 2;
    while (p.out.size() < want) {
        p.render(p.mix.data(), kBlock);
        for (float v : p.mix) p.peak_game = std::max(p.peak_game, v < 0 ? -v : v);
        game::ReplayAudio(p.mix.data(), kBlock);  // recorded for a replay, or a replay's sound in its place
        music::Mix(p.mix.data(), kBlock);
        Fold(p.mix.data(), kBlock, g_mode == kOutputMono, p.out);
        video::Audio(p.out.data() + p.out.size() - kBlock * 2, kBlock, kRate);  // a cinematic video's sound, as heard
        for (size_t i = p.out.size() - kBlock * 2; i < p.out.size(); i++)
            p.peak_out = std::max(p.peak_out, p.out[i] < 0 ? -p.out[i] : p.out[i]);
        if (++p.blocks == 200) {  // 200 x 10 ms
            hudlog::Line("audio: puncak game=%.3f keluar=%.3f", p.peak_game, p.peak_out);
            p.peak_game = p.peak_out = 0.0f;
            p.blocks = 0;
        }
    }
    if (!want) return;
    SDL_PutAudioStreamData(stream, p.out.data(), int(want * sizeof(float)));
    p.out.erase(p.out.begin(), p.out.begin() + std::ptrdiff_t(want));
}

// 0.2.3: sesudah aplikasi dibuka lagi Android bisa memutus stream AAudio ("stream was probably stolen"). Tanpa audio jam
// film tidak jalan dan game menunggu selamanya. Bila aplikasi di depan, tidak dijeda, dan SDL tidak meminta audio selama
// 1,5 detik, stream dibuka ulang. Mixer (pump) yang sama dipakai lagi.
void Watch(Pump* pump, SDL_AudioSpec spec) {
    for (;;) {
        SDL_Delay(500);
        std::lock_guard lock(g_stream_m);
        if (g_paused || !host::Foreground()) {
            g_last_feed = SDL_GetTicks();
            continue;
        }
        if (SDL_GetTicks() - g_last_feed < 1500) continue;
        LOGI("audio: stream stopped, reopening");
        if (g_stream) SDL_DestroyAudioStream(g_stream);
        g_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, Feed, pump);
        if (g_stream) SDL_ResumeAudioStreamDevice(g_stream);
        else LOGE("audio: reopen failed: %s", SDL_GetError());
        g_last_feed = SDL_GetTicks();
    }
}

}  // namespace

// a 5.1 mix only when the player asks for it: phones and tablets play stereo
bool IsSurround() { return g_mode == kOutputSurround; }

bool IsMono() { return g_mode == kOutputMono; }

void SetOutputMode(uint32_t mode) {
    if (g_mode.exchange(mode) != mode) LOGI("audio: output %u", mode);
}

void SetPaused(bool paused) {
    std::lock_guard lock(g_stream_m);
    if (g_paused.exchange(paused) == paused || !g_stream) return;
    if (paused) SDL_PauseAudioStreamDevice(g_stream);
    else SDL_ResumeAudioStreamDevice(g_stream);
}

void StartOutput(std::function<void(float*, uint32_t)> render) {
    if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        LOGE("audio: SDL audio unavailable, no sound: %s", SDL_GetError());
        return;
    }
    SDL_AudioSpec spec{SDL_AUDIO_F32, 2, int(kRate)};
    auto* pump = new Pump{std::move(render)};
    g_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, Feed, pump);
    if (!g_stream) {
        LOGE("audio: no output device, no sound: %s", SDL_GetError());
        delete pump;
        return;
    }
    LOGI("audio: %s output through %s", IsSurround() ? "5.1 folded to stereo" : "stereo", SDL_GetCurrentAudioDriver());
    if (!g_paused) SDL_ResumeAudioStreamDevice(g_stream);
    g_last_feed = SDL_GetTicks();
    std::thread(Watch, pump, spec).detach();
}

}  // namespace audio
