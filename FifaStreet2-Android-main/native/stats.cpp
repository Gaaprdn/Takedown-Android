// The performance overlay's numbers (src/common/menu.cpp): CPU and GPU load and the temperatures. An app may not
// read every source Android has, and which it may differs by maker and version: each number falls back to what it
// can read, and is -1 when nothing tells it
#ifdef __ANDROID__
#include <jni.h>
#include <sys/system_properties.h>
#endif
#include <dirent.h>
#include <unistd.h>

#include <SDL3/SDL.h>
#ifdef __ANDROID__
#include <SDL3/SDL_system.h>
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <mutex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "core/log.h"

namespace host {

float VulkanGpuLoad();  // native/vulkan.cpp: the frames' GPU time, from timestamps

namespace {

std::atomic<float> g_cpu{-1}, g_gpu{-1}, g_cpu_temp{-1}, g_gpu_temp{-1}, g_battery_temp{-1};

bool ReadFile(const char* path, char* buf, size_t n) {
    FILE* f = std::fopen(path, "r");
    if (!f) return false;
    size_t got = std::fread(buf, 1, n - 1, f);
    std::fclose(f);
    buf[got] = 0;
    return got > 0;
}

// ---- CPU load: the whole device's from /proc/stat, which Android 8 and later deny apps; else this process's share
// of all the cores, from its own /proc/self/stat

struct CpuSample {
    uint64_t busy = 0, total = 0;
};

bool SystemCpu(CpuSample& s) {
    char buf[256];
    if (!ReadFile("/proc/stat", buf, sizeof(buf))) return false;
    unsigned long long v[8] = {};
    if (std::sscanf(buf, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5],
                    &v[6], &v[7]) < 4)
        return false;
    s.total = 0;
    for (unsigned long long x : v) s.total += x;
    s.busy = s.total - v[3] - v[4];  // idle and iowait
    return true;
}

// in clock ticks; total is the wall time in ticks times the cores
bool ProcessCpu(CpuSample& s) {
    char buf[1024];
    if (!ReadFile("/proc/self/stat", buf, sizeof(buf))) return false;
    // the name in parentheses may hold spaces: the fields count from its closing one, utime and stime are 14 and 15
    const char* p = std::strrchr(buf, ')');
    if (!p) return false;
    unsigned long long utime = 0, stime = 0;
    if (std::sscanf(p + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &utime, &stime) != 2) return false;
    static const long ticks = sysconf(_SC_CLK_TCK);
    static const long cores = std::max(1L, sysconf(_SC_NPROCESSORS_CONF));
    double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    s.busy = utime + stime;
    s.total = uint64_t(now * double(ticks) * double(cores));
    return true;
}

// ---- GPU load: Adreno's own counter when the app may read it, else the frames' time from Vulkan's timestamps

float AdrenoBusy() {
    char buf[32];
    if (!ReadFile("/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage", buf, sizeof(buf))) return -1;
    int v = 0;
    return std::sscanf(buf, "%d", &v) == 1 ? float(std::clamp(v, 0, 100)) : -1;
}

// ---- temperatures: the hottest CPU and GPU sensors of the thermal zones, which newer Android versions deny apps;
// the battery's from the activity always

struct Zones {
    std::vector<std::string> cpu, gpu;
};

Zones FindZones() {
    Zones z;
    for (int i = 0; i < 128; i++) {
        char path[64], type[64];
        std::snprintf(path, sizeof(path), "/sys/class/thermal/thermal_zone%d/type", i);
        if (!ReadFile(path, type, sizeof(type))) continue;
        std::string t = type;
        std::snprintf(path, sizeof(path), "/sys/class/thermal/thermal_zone%d/temp", i);
        // Qualcomm's cpu-1-0-0 and cpuss-0, gpuss-0; MediaTek's and Exynos' cpu and gpu zones by those names
        if (t.rfind("cpu", 0) == 0 || t.find("cpu_") != std::string::npos) z.cpu.push_back(path);
        else if (t.find("gpu") != std::string::npos) z.gpu.push_back(path);
    }
    return z;
}

// degrees, -1 when none reads; zones give millidegrees, a few whole degrees
float Hottest(const std::vector<std::string>& paths) {
    float hot = -1;
    char buf[32];
    for (const std::string& p : paths) {
        if (!ReadFile(p.c_str(), buf, sizeof(buf))) continue;
        long v = std::strtol(buf, nullptr, 10);
        float c = std::abs(v) >= 1000 ? float(v) / 1000.0f : float(v);
        if (c > 0 && c < 150) hot = std::max(hot, c);
    }
    return hot;
}

float BatteryTemperature() {
#ifndef __ANDROID__
    return -1;  // a PC: no battery worth showing
#else
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) return -1;
    jclass cls = env->GetObjectClass(activity);
    jmethodID m = env->GetMethodID(cls, "batteryTemperature", "()I");
    jint tenths = m ? env->CallIntMethod(activity, m) : -1;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        tenths = -1;
    }
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
    return tenths > 0 ? float(tenths) / 10.0f : -1;
#endif
}

}  // namespace

// once a second at most, from the overlay's thread and the perf log's (the title thread): one at a time
void SamplePerf() {
    using clock = std::chrono::steady_clock;
    static std::mutex lock;
    std::lock_guard<std::mutex> guard(lock);
    static clock::time_point last;
    static CpuSample prev;
    static bool system_cpu = SystemCpu(prev) || !ProcessCpu(prev);
    static Zones zones = FindZones();
    // tried once: a denied read is logged by SELinux each time
    static bool kgsl = AdrenoBusy() >= 0;
    static bool logged = false;
    auto now = clock::now();
    if (now - last < std::chrono::seconds(1)) return;
    last = now;

    CpuSample s;
    if (system_cpu ? SystemCpu(s) : ProcessCpu(s)) {
        if (s.total > prev.total)
            g_cpu = std::clamp(100.0f * float(s.busy - prev.busy) / float(s.total - prev.total), 0.0f, 100.0f);
        prev = s;
    }
    float adreno = kgsl ? AdrenoBusy() : -1;
    g_gpu = adreno >= 0 ? adreno : VulkanGpuLoad();
    g_cpu_temp = Hottest(zones.cpu);
    g_gpu_temp = Hottest(zones.gpu);
    g_battery_temp = BatteryTemperature();
    if (!logged) {
        logged = true;
        LOGR("perf: CPU load from %s, GPU load from %s, %zu CPU and %zu GPU thermal zones (%s), battery %.1f C",
             system_cpu ? "/proc/stat" : "this process", kgsl ? "kgsl" : "Vulkan timestamps", zones.cpu.size(),
             zones.gpu.size(), g_cpu_temp >= 0 ? "readable" : "unreadable", g_battery_temp.load());
    }
}

float CpuLoad() { return g_cpu; }
float GpuLoad() { return g_gpu; }
float CpuTemp() { return g_cpu_temp; }
float GpuTemp() { return g_gpu_temp; }
float BatteryTemp() { return g_battery_temp; }

// 0.2.0.devbug22: the phone's name for the FPS overlay: the market name when the system has one, else the model;
// a maker's name goes in front unless the name has it already. 0.2.10: Google too ("Google Pixel 7", as the player's reference pictures)
const char* DeviceName() {
    static const std::string name = [] {
#ifdef __ANDROID__
        auto prop = [](const char* key) {
            char value[PROP_VALUE_MAX] = {0};
            __system_property_get(key, value);
            return std::string(value);
        };
        std::string model = prop("ro.product.marketname");
        if (model.empty()) model = prop("ro.product.model");
        std::string maker = prop("ro.product.manufacturer");
        auto lower = [](std::string v) {
            for (char& c : v) c = char(std::tolower((unsigned char)c));
            return v;
        };
        const std::string lm = lower(maker);
        if (model.empty()) return maker.empty() ? std::string("Android") : maker;
        if (maker.empty() || lower(model).find(lm) != std::string::npos) return model;
        maker[0] = char(std::toupper((unsigned char)maker[0]));
        return maker + " " + model;
#else
        return std::string("PC");
#endif
    }();
    return name.c_str();
}

// ---- PERFORMANCE LOG's extras (src/d3d/d3d8.cpp), once a second from the title thread

namespace {
// an int from a method of the activity, -1 where it cannot be asked
int ActivityInt(const char* name) {
#ifndef __ANDROID__
    (void)name;
    return -1;
#else
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) return -1;
    jclass cls = env->GetObjectClass(activity);
    jmethodID m = env->GetMethodID(cls, name, "()I");
    jint v = m ? env->CallIntMethod(activity, m) : -1;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        v = -1;
    }
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
    return v;
#endif
}
}  // namespace

// each core's clock now and its highest, in MHz; -1 where the device does not let an app read them (SELinux on some
// makers). Returns the number of cores. Tells a throttled phone from a busy one
int CpuFreqs(int (&cur)[16], int (&max)[16]) {
    static const int cores = int(std::clamp(sysconf(_SC_NPROCESSORS_CONF), 1L, 16L));
    // tried once: a denied read is logged by SELinux each time
    static const bool readable = [] {
        char b[32];
        return ReadFile("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", b, sizeof(b));
    }();
    static int max_mhz[16];
    static bool max_read = false;
    for (int i = 0; i < 16; i++) cur[i] = max[i] = -1;
    if (!readable) return cores;
    auto mhz = [](int core, const char* file) {
        char path[96], buf[32];
        std::snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/cpufreq/%s", core, file);
        return ReadFile(path, buf, sizeof(buf)) ? int(std::strtol(buf, nullptr, 10) / 1000) : -1;
    };
    if (!max_read) {
        max_read = true;
        for (int i = 0; i < cores; i++) max_mhz[i] = mhz(i, "cpuinfo_max_freq");
    }
    for (int i = 0; i < cores; i++) {
        cur[i] = mhz(i, "scaling_cur_freq");
        max[i] = max_mhz[i];
    }
    return cores;
}

// this process's resident and swapped memory and the system's available RAM, in MB, 0 where not readable
void ProcessMemory(uint64_t& rss_mb, uint64_t& swap_mb, uint64_t& avail_mb) {
    rss_mb = swap_mb = avail_mb = 0;
    char line[128];
    if (FILE* f = std::fopen("/proc/self/status", "r")) {
        unsigned long long kb = 0;
        while (std::fgets(line, sizeof(line), f)) {
            if (std::sscanf(line, "VmRSS: %llu kB", &kb) == 1) rss_mb = kb >> 10;
            else if (std::sscanf(line, "VmSwap: %llu kB", &kb) == 1) swap_mb = kb >> 10;
        }
        std::fclose(f);
    }
    if (FILE* f = std::fopen("/proc/meminfo", "r")) {
        unsigned long long kb = 0;
        while (std::fgets(line, sizeof(line), f))
            if (std::sscanf(line, "MemAvailable: %llu kB", &kb) == 1) {
                avail_mb = kb >> 10;
                break;
            }
        std::fclose(f);
    }
}

// The busiest threads of this process since the last call, as "proc=312% name:85%@6 ..." (percent of one core, and the
// core each last ran on), from /proc/self/task, which an app may always read. wall_s is the time since the last call;
// top 0 only takes the baseline
std::string TopThreads(double wall_s, int top) {
    static std::mutex lock;
    std::lock_guard<std::mutex> guard(lock);
    static std::map<int, uint64_t> prev;
    static const double hz = double(std::max(1L, sysconf(_SC_CLK_TCK)));
    struct Row {
        double pct;
        int cpu;
        std::string name;
    };
    std::vector<Row> rows;
    std::map<int, uint64_t> now;
    double total = 0;
    if (DIR* d = opendir("/proc/self/task")) {
        while (dirent* e = readdir(d)) {
            int tid = std::atoi(e->d_name);
            if (tid <= 0) continue;
            char path[64], buf[1024];
            std::snprintf(path, sizeof(path), "/proc/self/task/%d/stat", tid);
            if (!ReadFile(path, buf, sizeof(buf))) continue;
            const char* open = std::strchr(buf, '(');
            const char* close = std::strrchr(buf, ')');
            if (!open || !close || close < open) continue;
            // the fields count from the closing parenthesis: utime and stime are 14 and 15, the last core 39
            std::istringstream in(close + 1);
            std::vector<std::string> t;
            for (std::string w; in >> w;) t.push_back(w);
            if (t.size() < 37) continue;
            uint64_t ticks = std::strtoull(t[11].c_str(), nullptr, 10) + std::strtoull(t[12].c_str(), nullptr, 10);
            now[tid] = ticks;
            auto it = prev.find(tid);
            if (it == prev.end() || ticks < it->second || wall_s <= 0) continue;
            double pct = 100.0 * double(ticks - it->second) / (hz * wall_s);
            total += pct;
            std::string name(open + 1, close);
            for (char& c : name)
                if (c == ' ') c = '_';
            rows.push_back({pct, std::atoi(t[36].c_str()), name + "(" + std::to_string(tid) + ")"});
        }
        closedir(d);
    }
    prev.swap(now);
    if (top <= 0) return "";
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.pct > b.pct; });
    char head[32];
    std::snprintf(head, sizeof(head), "proc=%.0f%%", total);
    std::string out = head;
    for (int i = 0; i < int(rows.size()) && i < top && rows[i].pct >= 1.0; i++) {
        char part[96];
        std::snprintf(part, sizeof(part), " %s:%.0f%%@%d", rows[i].name.c_str(), rows[i].pct, rows[i].cpu);
        out += part;
    }
    return out;
}

// the system's thermal status (0 none ... 6 shutdown) and headroom in percent (100 is where it throttles), -1 unknown
void ThermalState(int& status, int& headroom_pct) {
    status = ActivityInt("thermalStatus");
    headroom_pct = ActivityInt("thermalHeadroomPercent");
}

}  // namespace host
