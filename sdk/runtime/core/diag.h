#pragma once
#include <atomic>
#include <cstdlib>
#include <filesystem>

// diagnostics switched on by environment variables, read once
namespace diag {

// the settings' PERFORMANCE LOG switch (SetPerf), flipped while the game runs
inline std::atomic<bool>& PerfOption() {
    static std::atomic<bool> on{false};
    return on;
}
inline void SetPerf(bool on) { PerfOption().store(on, std::memory_order_relaxed); }

// XBE_PERF set (or a file named perf in the app's folder), or the PERFORMANCE LOG setting on: perf log lines once a
// second and the read-backs named
inline bool Perf() {
    static const bool env = std::getenv("XBE_PERF") != nullptr;
    return env || PerfOption().load(std::memory_order_relaxed);
}

// XBE_CAPTURE_DIR: where F3 saves a frame, empty: F3 does not capture
inline const std::filesystem::path& CaptureDir() {
    static const std::filesystem::path dir = [] {
#ifdef _WIN32
        const wchar_t* v = _wgetenv(L"XBE_CAPTURE_DIR");
#else
        const char* v = std::getenv("XBE_CAPTURE_DIR");
#endif
        return v ? std::filesystem::path(v) : std::filesystem::path();
    }();
    return dir;
}

}  // namespace diag
