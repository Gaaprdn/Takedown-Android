// log diagnosis HUD pertandingan (lihat hudlog.h). Aman dipanggil dari thread mana pun.
#include "common/hudlog.h"

#include <algorithm>
#include <atomic>
#include <ctime>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "common/options.h"
#include "common/version.h"

// sdk/runtime/cpu/dispatch.cpp, kernel.h: calls per kernel export, counted only while this log is on
namespace kernel {
extern std::atomic<bool> g_count_calls;
extern std::atomic<uint32_t> g_call_counts[400];
const char* ExportName(uint32_t ordinal);
}  // namespace kernel

namespace {

constexpr long kMaxBytes = 16l * 1024 * 1024;
constexpr size_t kMaxSigs = 4000, kMaxOnce = 6000;

std::mutex g_mu;
std::atomic<uint64_t> g_gseq{0};          // [rev log-lengkap-11] NoteGuestDraw
uint32_t g_gprim[1024], g_gcnt[1024];
FILE* g_f = nullptr;
bool g_tried = false;
long g_bytes = 0;
std::chrono::steady_clock::time_point g_t0 = std::chrono::steady_clock::now(), g_last = g_t0;

struct Sig {
    uint32_t window = 0;                    // draw dalam jendela 2 detik ini
    uint32_t samples = 0;                   // contoh yang sudah ditulis
    std::vector<std::pair<const char*, uint32_t>> why;  // hasil dalam jendela ini
};
std::unordered_map<uint64_t, int> g_by_hash;
std::vector<Sig> g_sigs(1);  // id 0 = draw tanpa tanda tangan (berhenti sebelum tekstur terikat)
std::unordered_set<uint64_t> g_once;
std::unordered_map<uint64_t, int> g_used;  // Budget

// [rev log-lengkap-2] statistik jendela 2 detik
struct ReadStat {
    uint32_t n = 0, shown = 0;
    uint64_t bytes = 0, lo = ~0ull, hi = 0;
};
std::unordered_map<std::string, uint64_t> g_counts;           // Count()
std::unordered_map<std::string, ReadStat> g_reads;             // NtReadFile per file name (window)
std::unordered_map<std::string, uint32_t> g_locks;             // texture locks per "fmt WxH" (window)
std::unordered_map<uint32_t, uint32_t> g_lock_first;           // first locks per texture address (Line budget)
uint32_t g_prev_calls[400] = {};

double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - g_t0).count(); }

// dipanggil dengan g_mu terkunci
bool Open() {
    if (!game::Opt().hud_log) return false;
    if (g_f) return true;
    if (g_tried) return false;
    g_tried = true;
    namespace fs = std::filesystem;
#ifdef __ANDROID__
    fs::path dir = "/storage/emulated/0/PrdnID/Burnout3/logs";
#else
    fs::path dir = "logs";
#endif
    std::error_code ec;
    fs::create_directories(dir, ec);
    g_f = std::fopen((dir / "hud_diag.log").c_str(), "w");
    if (g_f) {
        std::fprintf(g_f, "# hud_diag.log (%s) [rev log-lengkap-28]: diagnosis HUD pertandingan dan baris `fe:` (pohon klip menu depan). Kirim file ini utuh.\n", APP_VERSION_FULL);
        std::fputs("# m=1 berarti game dianggap sedang di dalam pertandingan (DUGAAN: dari nama file yang dibuka).\n", g_f);
    }
    return g_f != nullptr;
}

void Write(const char* text) {
    if (!game::Opt().hud_log || !Open() || g_bytes > kMaxBytes) return;
    int n = std::fprintf(g_f, "%s\n", text);
    if (n > 0) g_bytes += n;
}

void VLine(const char* fmt, va_list ap) {
    if (!game::Opt().hud_log) return;
    char buf[900];
    int k = std::snprintf(buf, sizeof(buf), "[%7.2f m=%d] ", Now(), game::InMatch() ? 1 : 0);
    if (k < 0) return;
    std::vsnprintf(buf + k, sizeof(buf) - size_t(k), fmt, ap);
    std::lock_guard<std::mutex> lk(g_mu);
    Write(buf);
    if (g_f) std::fflush(g_f);
}

// with g_mu held: one line with the usual prefix
void EmitLocked(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void EmitLocked(const char* fmt, ...) {
    char buf[900];
    int k = std::snprintf(buf, sizeof(buf), "[%7.2f m=%d] ", Now(), game::InMatch() ? 1 : 0);
    if (k < 0) return;
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf + k, sizeof(buf) - size_t(k), fmt, ap);
    va_end(ap);
    Write(buf);
}

uint64_t HashStr(const char* s) {
    uint64_t h = 1469598103934665603ull;
    for (; *s; s++) h = (h ^ uint8_t(*s)) * 1099511628211ull;
    return h;
}

}  // namespace

namespace hudlog {

bool Replay() { return game::Opt().hud_log && game::ReplayHudUp(); }

uint64_t GuestDrawSeq() { return g_gseq.load(std::memory_order_relaxed); }

// [rev log-lengkap-15]
std::atomic<bool> g_layer_active{false};
bool LayerActive() { return g_layer_active.load(std::memory_order_relaxed); }
void SetLayerActive(bool on) { g_layer_active.store(on, std::memory_order_relaxed); }
void GuestDrawAt(uint64_t seq, uint32_t* prim, uint32_t* count) {
    *prim = g_gprim[seq & 1023];
    *count = g_gcnt[seq & 1023];
}

// 0.2.1 (official build): the HUD diagnosis log is off for good; no settings row turns it on and nothing is written
bool On() { return false; }

void Line(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    VLine(fmt, ap);
    va_end(ap);
}

void Block(const char* text) {
    if (!game::Opt().hud_log) return;
    std::lock_guard<std::mutex> lk(g_mu);
    Write(text);
    if (g_f) std::fflush(g_f);
}

void Once(const char* fmt, ...) {
    if (!game::Opt().hud_log) return;
    char buf[700];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    const uint64_t h = HashStr(buf);
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_once.size() >= kMaxOnce || !g_once.insert(h).second) return;
    }
    Line("%s", buf);
}

void Count(const char* key, uint32_t n) {
    if (!game::Opt().hud_log) return;
    std::lock_guard<std::mutex> lk(g_mu);
    g_counts[key] += n;
}

int Find(uint64_t hash) {
    if (!game::Opt().hud_log) return 0;
    std::lock_guard<std::mutex> lk(g_mu);
    auto it = g_by_hash.find(hash);
    return it == g_by_hash.end() ? -1 : it->second;
}

int Add(uint64_t hash, const char* text) {
    if (!game::Opt().hud_log) return 0;
    std::lock_guard<std::mutex> lk(g_mu);
    auto it = g_by_hash.find(hash);
    if (it != g_by_hash.end()) return it->second;
    if (g_sigs.size() >= kMaxSigs) return 0;
    const int id = int(g_sigs.size());
    g_sigs.emplace_back();
    g_by_hash[hash] = id;
    char buf[1000];
    std::snprintf(buf, sizeof(buf), "[%7.2f m=%d] S%d: %s", Now(), game::InMatch() ? 1 : 0, id, text);
    Write(buf);
    return id;
}

bool Budget(uint64_t key, int max) {
    if (!game::Opt().hud_log) return false;
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_used.size() > 20000) return false;
    return ++g_used[key] <= max;
}

void Hit(int sig, const char* reason) {
    if (!game::Opt().hud_log) return;
    std::lock_guard<std::mutex> lk(g_mu);
    if (sig < 0 || size_t(sig) >= g_sigs.size()) sig = 0;
    Sig& s = g_sigs[size_t(sig)];
    s.window++;
    for (auto& w : s.why)
        if (w.first == reason) {
            w.second++;
            return;
        }
    s.why.emplace_back(reason, 1u);
}

bool NeedSample(int sig) {
    if (!game::Opt().hud_log) return false;
    std::lock_guard<std::mutex> lk(g_mu);
    if (sig <= 0 || size_t(sig) >= g_sigs.size()) return false;
    return g_sigs[size_t(sig)].samples++ < 3;
}

void Tick(uint64_t frame) {
    {
        static bool prev_replay = false;
        const bool rp = Replay();
        if (rp != prev_replay) {
            prev_replay = rp;
            const std::time_t now = std::time(nullptr);
            std::tm tm{};
            localtime_r(&now, &tm);
            Line("replay -> %s at clock %02d:%02d:%02d", rp ? "ON" : "OFF", tm.tm_hour, tm.tm_min, tm.tm_sec);
        }
    }
    kernel::g_count_calls.store(game::Opt().hud_log, std::memory_order_relaxed);
    if (!game::Opt().hud_log) {
        // turned off: close the file and forget everything, so the next time it is turned on starts a new log
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_f || g_tried) {
            if (g_f) std::fclose(g_f);
            g_f = nullptr;
            g_tried = false;
            g_bytes = 0;
            g_by_hash.clear();
            g_sigs.assign(1, Sig{});
            g_once.clear();
            g_used.clear();
            g_counts.clear();
            g_reads.clear();
            g_locks.clear();
            g_lock_first.clear();
        }
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (now - g_last < std::chrono::seconds(2)) return;
    g_last = now;
    std::lock_guard<std::mutex> lk(g_mu);
    if (!Open()) return;
    std::string line;
    char tmp[160];
    std::snprintf(tmp, sizeof(tmp), "[%7.2f m=%d] frame=%llu draws:", Now(), game::InMatch() ? 1 : 0, (unsigned long long)frame);
    line = tmp;
    size_t shown = 0;
    for (size_t i = 0; i < g_sigs.size(); i++) {
        Sig& s = g_sigs[i];
        if (!s.window) continue;
        if (shown++ < 700) {
            std::snprintf(tmp, sizeof(tmp), " S%zu=%u(", i, s.window);
            line += tmp;
            for (size_t k = 0; k < s.why.size(); k++) {
                std::snprintf(tmp, sizeof(tmp), "%s%s:%u", k ? "," : "", s.why[k].first, s.why[k].second);
                line += tmp;
            }
            line += ")";
        }
        s.window = 0;
        s.why.clear();
    }
    if (shown > 700) line += " ...+" + std::to_string(shown - 700);
    Write(line.c_str());
    // [rev log-lengkap-2] the window's other statistics: one line each, only what is not empty
    if (!g_counts.empty()) {
        std::vector<std::pair<std::string, uint64_t>> v(g_counts.begin(), g_counts.end());
        std::sort(v.begin(), v.end());
        std::string s;
        for (auto& kv : v) s += " " + kv.first + "=" + std::to_string((unsigned long long)kv.second);
        EmitLocked("sum:%s", s.c_str());
        g_counts.clear();
    }
    {
        std::string s;
        size_t shown = 0;
        for (uint32_t i = 1; i < 400; i++) {
            const uint32_t cur = kernel::g_call_counts[i].load(std::memory_order_relaxed);
            const uint32_t d = cur - g_prev_calls[i];
            g_prev_calls[i] = cur;
            if (!d || shown >= 120) continue;
            shown++;
            s += " " + std::string(kernel::ExportName(i)) + "=" + std::to_string(d);
        }
        if (!s.empty()) EmitLocked("kcalls:%s", s.c_str());
    }
    if (!g_reads.empty()) {
        std::vector<std::pair<std::string, ReadStat>> v(g_reads.begin(), g_reads.end());
        std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second.bytes > b.second.bytes; });
        std::string s;
        for (size_t i = 0; i < v.size() && i < 16; i++) {
            std::snprintf(tmp, sizeof(tmp), " %s(n=%u bytes=%llu pos=%llu..%llu)", v[i].first.c_str(), v[i].second.n,
                          (unsigned long long)v[i].second.bytes, (unsigned long long)v[i].second.lo, (unsigned long long)v[i].second.hi);
            s += tmp;
        }
        EmitLocked("reads:%s", s.c_str());
        g_reads.clear();
    }
    if (!g_locks.empty()) {
        std::vector<std::pair<std::string, uint32_t>> v(g_locks.begin(), g_locks.end());
        std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        std::string s;
        for (size_t i = 0; i < v.size() && i < 20; i++) s += " " + v[i].first + " x" + std::to_string(v[i].second);
        EmitLocked("locks:%s", s.c_str());
        g_locks.clear();
    }
    if (g_f) std::fflush(g_f);
}

}  // namespace hudlog

namespace kernel {
// files.cpp (SDK, weak): status tiap file yang dibuka game: 1 ada, 0 TIDAK ADA, 2 tanpa pemetaan
bool SkipFile(const std::string& name) {
    if (!game::Opt().skip_movies) return false;
    std::string s = name;
    for (char& c : s) c = c >= 'A' && c <= 'Z' ? char(c + 32) : c == '/' ? '\\' : c;
    // hanya movie pembuka di ovid\; latar menu (tracks\_FEMain.xmv) tetap diputar
    const bool skip = s.find("\\ovid\\") != std::string::npos && s.size() > 4 && s.compare(s.size() - 4, 4, ".xmv") == 0;
    if (skip) hudlog::Once("skip movie %s", name.c_str());
    return skip;
}

void NoteFileState(const std::string& name, int state) {
    static const char* const kText[] = {"MISSING", "found", "UNMAPPED"};
    hudlog::Once("open %s -> %s", name.c_str(), kText[state >= 0 && state <= 2 ? state : 2]);
}

// files.cpp (SDK, weak): each NtReadFile of the title while the log is on. Per 2 s window by file name, and the first
// reads of each file one by one (position and size show which parts of ingame.big, fonts.big, locale.big are used)
void NoteFileRead(const std::string& name, uint64_t pos, uint32_t len, uint32_t got) {
    if (!game::Opt().hud_log) return;
    size_t cut = name.find_last_of("\\/");
    const std::string base = cut == std::string::npos ? name : name.substr(cut + 1);
    std::lock_guard<std::mutex> lk(g_mu);
    ReadStat& r = g_reads[base];
    r.n++;
    r.bytes += got;
    r.lo = std::min<uint64_t>(r.lo, pos);
    r.hi = std::max<uint64_t>(r.hi, pos + got);
    static std::unordered_map<std::string, uint32_t> first;
    if (first[base]++ < 12) EmitLocked("read %s pos=%llu len=%u got=%u", base.c_str(), (unsigned long long)pos, len, got);
}

// d3d8.cpp (SDK, weak): one call per draw the title issues (only with HUD LOG on). [rev log-lengkap-11]
void NoteGuestDraw(uint32_t prim, uint32_t count) {
    const uint64_t n = g_gseq.fetch_add(1, std::memory_order_relaxed);
    g_gprim[n & 1023] = prim;
    g_gcnt[n & 1023] = count;
}

// xboxkrnl.cpp (SDK, weak): what the title asks the console for (language, video flags ...), once per distinct answer
void NoteKernelValue(const char* what, uint32_t a, uint32_t b) { hudlog::Once("kernel: %s a=%X b=%X", what, a, b); }

// d3d8.cpp (SDK, weak): the title locks a texture to write into it (Lock2DSurface). Counted per format and size; the
// first locks of each texture are listed. A P8 strip locked in a match = the game writes text.
void NoteTextureLock(uint32_t data, uint32_t format, uint32_t w, uint32_t h, uint32_t flags) {
    if (!game::Opt().hud_log) return;
    char key[40];
    std::snprintf(key, sizeof(key), "fmt%02X %ux%u", format, w, h);
    std::lock_guard<std::mutex> lk(g_mu);
    g_locks[key]++;
    if (g_lock_first[data]++ < 3) EmitLocked("lock tex %08X fmt=%02X %ux%u flags=%X", data, format, w, h, flags);
}

}  // namespace kernel
