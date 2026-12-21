// gpu_diag.log, lihat gpulog.h
#include "common/gpulog.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <mutex>

#include "common/aspect.h"
#include "common/options.h"
#include "common/version.h"

namespace {

constexpr long kMaxBytes = 4l * 1024 * 1024;
std::mutex g_mu;
std::FILE* g_f = nullptr;
bool g_started = false;  // sudah pernah dibuat di sesi ini: saklar mati lalu nyala menambah, tidak menimpa
long g_bytes = 0;
const auto g_t0 = std::chrono::steady_clock::now();

}  // namespace

namespace gpulog {

// 0.2.6: back for developers. Off unless developer mode is on (10 taps on "N Yoga P" in CREDITS) and GENERAL > GPU LOG is ON.
bool On() { return game::GpuLogOn(); }

void Line(const char* fmt, ...) {
    std::lock_guard<std::mutex> lock(g_mu);
    if (!On()) {
        if (g_f) std::fclose(g_f);
        g_f = nullptr;
        return;
    }
    if (!g_f) {
        namespace fs = std::filesystem;
#ifdef __ANDROID__
        const fs::path dir = "/storage/emulated/0/PrdnID/Burnout3/logs";
#else
        const fs::path dir = "logs";
#endif
        std::error_code ec;
        fs::create_directories(dir, ec);
        g_f = std::fopen((dir / "gpu_diag.log").c_str(), g_started ? "a" : "w");
        if (!g_f) return;
        if (!g_started) g_bytes += std::fprintf(g_f, "# gpu_diag.log (%s): beban GPU per 0,5 dtk; m=1 di pertandingan; kolom aspek = bentuk layar yang dipakai kamera lebar\n", APP_VERSION_FULL);
        g_started = true;
    }
    if (g_bytes > kMaxBytes) return;
    g_bytes += std::fprintf(g_f, "[%7.2f m=%d] ", std::chrono::duration<double>(std::chrono::steady_clock::now() - g_t0).count(),
                            game::InMatch() ? 1 : 0);
    va_list ap;
    va_start(ap, fmt);
    g_bytes += std::vfprintf(g_f, fmt, ap);
    va_end(ap);
    std::fputc('\n', g_f);
    std::fflush(g_f);
}

}  // namespace gpulog
