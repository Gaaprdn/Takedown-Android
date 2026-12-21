#pragma once
// Android phones have a few fast cores and several slow ones (a Pixel 7a: 2 X1, 2 A78, 4 A55). The game's own thread and
// the render thread are the ones the frame waits for, and the scheduler may leave them on a slow core, or both on the
// same one. PreferFastCores keeps the calling thread off the slowest tier, gives the title thread the fastest cores and
// the render thread the next ones, and raises its priority. The two threads are also handed to Android's performance
// hint session (ADPF, API 33+), which lets the phone clock the cores up for them and keep them there under load.
// Elsewhere all of it does nothing.
#ifdef __ANDROID__
#include <dlfcn.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <mutex>

#include "core/log.h"

namespace cpu {

enum class Role { Title, Render };

struct Tiers {
    cpu_set_t fast;  // top speed at least 70% of the fastest core's
    cpu_set_t top;   // top speed at least 95% of the fastest core's
    cpu_set_t mid;   // fast but not top
    bool have_fast = false, have_top = false, have_mid = false;
};

// read once; nothing is set when the phone's cores are alike or their speeds cannot be read
inline const Tiers& CoreTiers() {
    static const Tiers tiers = [] {
        Tiers t;
        CPU_ZERO(&t.fast);
        CPU_ZERO(&t.top);
        CPU_ZERO(&t.mid);
        long n = sysconf(_SC_NPROCESSORS_CONF);
        if (n < 2 || n > CPU_SETSIZE) return t;
        long khz[CPU_SETSIZE] = {};
        long top = 0;
        for (long i = 0; i < n; i++) {
            char path[96];
            std::snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%ld/cpufreq/cpuinfo_max_freq", i);
            if (std::FILE* f = std::fopen(path, "r")) {
                if (std::fscanf(f, "%ld", &khz[i]) != 1) khz[i] = 0;
                std::fclose(f);
            }
            if (khz[i] > top) top = khz[i];
        }
        if (top <= 0) return t;
        long fast = 0, high = 0;
        for (long i = 0; i < n; i++) {
            if (khz[i] <= 0 || khz[i] * 10 < top * 7) continue;
            CPU_SET(int(i), &t.fast);
            fast++;
            if (khz[i] * 100 >= top * 95) {
                CPU_SET(int(i), &t.top);
                high++;
            } else {
                CPU_SET(int(i), &t.mid);
            }
        }
        // alike cores (nothing to avoid), or too few fast ones to leave the thread room
        if (fast < 2 || fast == n) return t;
        t.have_fast = true;
        t.have_top = high >= 2 && high < fast;
        t.have_mid = t.have_top && fast - high >= 2;
        return t;
    }();
    return tiers;
}

// ---- Android's performance hint session (libandroid, API 33): looked up at run time, as minSdk is 29
namespace hint {
using GetManager = void* (*)();
using CreateSession = void* (*)(void*, const int32_t*, size_t, int64_t);
using ReportDuration = int (*)(void*, int64_t);

struct State {
    std::mutex lock;
    int32_t tids[2] = {};
    int count = 0;
    void* session = nullptr;
    ReportDuration report = nullptr;
};
inline State& S() {
    static State s;
    return s;
}

// target di bawah frame 60 Hz (16,67 ms): menyisakan ruang saat adegan mendadak padat (0.2.2)
constexpr int64_t kTargetNs = 12500000;

// a thread joins the session; with both of the frame's threads in, it is made
inline void Join() {
    State& s = S();
    std::lock_guard<std::mutex> g(s.lock);
    if (s.count >= 2 || s.session) return;
    s.tids[s.count++] = int32_t(syscall(SYS_gettid));
    if (s.count < 2) return;
    void* lib = dlopen("libandroid.so", RTLD_NOW);
    if (!lib) return;
    auto get = reinterpret_cast<GetManager>(dlsym(lib, "APerformanceHint_getManager"));
    auto create = reinterpret_cast<CreateSession>(dlsym(lib, "APerformanceHint_createSession"));
    auto report = reinterpret_cast<ReportDuration>(dlsym(lib, "APerformanceHint_reportActualWorkDuration"));
    if (!get || !create || !report) return;
    void* manager = get();
    if (!manager) return;
    s.session = create(manager, s.tids, 2, kTargetNs);
    s.report = s.session ? report : nullptr;
    LOGR("adpf: session %s, target %.1f ms", s.session ? "created" : "refused", double(kTargetNs) / 1e6);
}

// waktu kerja thread terlama (title atau render) untuk satu frame; dipanggil thread title, sekali per frame
inline void ReportFrame(int64_t work_ns) {
    State& s = S();
    if (s.session && s.report && work_ns > 0) s.report(s.session, work_ns);
}
}  // namespace hint

inline void PreferFastCores(Role role = Role::Title) {
    const Tiers& t = CoreTiers();
    if (t.have_fast) {
        // the title thread on the fastest cores, the render thread on the next ones so the two do not share a core
        const cpu_set_t* set = &t.fast;
        if (role == Role::Title && t.have_top) set = &t.top;
        else if (role == Role::Render && t.have_mid) set = &t.mid;
        sched_setaffinity(0, sizeof(cpu_set_t), set);
    }
    // the nice an app is allowed to give its own threads (Process.THREAD_PRIORITY_URGENT_DISPLAY); refused is fine
    setpriority(PRIO_PROCESS, pid_t(syscall(SYS_gettid)), -8);
    hint::Join();
}

inline void ReportFrame(int64_t work_ns) { hint::ReportFrame(work_ns); }

}  // namespace cpu
#else
#include <cstdint>
namespace cpu {
enum class Role { Title, Render };
inline void PreferFastCores(Role = Role::Title) {}
inline void ReportFrame(int64_t) {}
}  // namespace cpu
#endif
