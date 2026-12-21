// crash.log, sisi native (lihat crashlog.h). Penangan sinyal hanya memakai open/read/write, tanpa malloc dan stdio.
#ifdef __ANDROID__
#include "crashlog.h"

#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include "common/options.h"
#include "cpu/x86_context.h"
#include "host.h"
#include "kernel/kernel.h"

extern char g_x86_trap_note[];  // sdk/runtime/cpu/dispatch.cpp

namespace {

constexpr off_t kMaxBytes = 512 * 1024;
constexpr int kSignals[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGSYS};

char g_path[300], g_path2[300];
long g_gmtoff = 0;
uint32_t (*g_presents)() = nullptr;
struct sigaction g_old[NSIG];
std::atomic<int> g_busy{0};
int g_pipe[2] = {-1, -1};
alignas(16) char g_altstack[64 * 1024];
timespec g_start{};
std::mutex g_line_mu;

// teks tanpa alokasi, aman dipakai di penangan sinyal
struct Out {
    int fd;
    size_t n = 0;
    char b[1024];
    explicit Out(int f) : fd(f) {}
    void Flush() {
        size_t off = 0;
        while (off < n) {
            ssize_t w = write(fd, b + off, n - off);
            if (w <= 0) break;
            off += size_t(w);
        }
        n = 0;
    }
    void Put(char c) {
        if (n == sizeof b) Flush();
        b[n++] = c;
    }
    void Str(const char* s) {
        while (s && *s) Put(*s++);
    }
    void Dec(uint64_t v) {
        char t[24];
        int k = 0;
        do {
            t[k++] = char('0' + v % 10);
            v /= 10;
        } while (v);
        while (k) Put(t[--k]);
    }
    void Hex(uint64_t v) {
        Str("0x");
        char t[17];
        int k = 0;
        do {
            t[k++] = "0123456789abcdef"[v & 15];
            v >>= 4;
        } while (v);
        while (k) Put(t[--k]);
    }
    void Two(unsigned v) {
        Put(char('0' + v / 10 % 10));
        Put(char('0' + v % 10));
    }
    void Nl() { Put('\n'); }
};

void PutTime(Out& o) {
    timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    int64_t t = int64_t(ts.tv_sec) + g_gmtoff, days = t / 86400, rem = t % 86400;
    if (rem < 0) rem += 86400, days--;
    days += 719468;
    const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    const unsigned doe = unsigned(days - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = int64_t(yoe) + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) y++;
    o.Dec(uint64_t(y));
    o.Put('-');
    o.Two(m);
    o.Put('-');
    o.Two(d);
    o.Put(' ');
    o.Two(unsigned(rem / 3600));
    o.Put(':');
    o.Two(unsigned(rem / 60 % 60));
    o.Put(':');
    o.Two(unsigned(rem % 60));
}

// membaca memori yang mungkin tidak terpetakan: write() ke pipa memberi EFAULT, bukan sinyal
bool SafeRead(uintptr_t a, void* out, size_t n) {
    if (g_pipe[1] < 0 || n == 0 || n > 64 || !a) return false;
    ssize_t w = write(g_pipe[1], reinterpret_cast<const void*>(a), n);
    if (w != ssize_t(n)) {
        char drop[64];
        if (w > 0) (void)!read(g_pipe[0], drop, size_t(w));
        return false;
    }
    return read(g_pipe[0], out, n) == ssize_t(n);
}

// .devbug28: berkas laporan sendiri untuk tiap crash, crash_YYYY-MM-DD_HH-MM-SS_<pid>.log di folder crash.log.
// Aman di penangan sinyal (tanpa malloc dan stdio)
int OpenReport(const char* log) {
    Out name(-1);
    const char* slash = nullptr;
    for (const char* p = log; *p; p++)
        if (*p == '/') slash = p;
    if (!slash) return -1;
    for (const char* p = log; p <= slash; p++) name.Put(*p);
    name.Str("crash_");
    const size_t from = name.n;
    PutTime(name);
    for (size_t i = from; i < name.n; i++) {
        if (name.b[i] == ' ') name.b[i] = '_';
        if (name.b[i] == ':') name.b[i] = '-';
    }
    name.Put('_');
    name.Dec(uint64_t(getpid()));
    name.Str(".log");
    name.Put('\0');
    return open(name.b, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
}

// simpan 20 laporan terbaru saja
void PruneReports(const std::filesystem::path& dir) {
    std::error_code ec;
    std::vector<std::filesystem::path> found;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        const std::string n = e.path().filename().string();
        if (n.size() > 10 && n.rfind("crash_20", 0) == 0) found.push_back(e.path());
    }
    std::sort(found.begin(), found.end());
    for (size_t i = 0; i + 20 < found.size(); i++) std::filesystem::remove(found[i], ec);
}

int OpenLog() {
    int fd = open(g_path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0 && g_path2[0]) fd = open(g_path2, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
    return fd;
}

// satu lintasan /proc/self/maps: tiap alamat disebut dengan modulnya dan selisih dari awal modul (alamat yang sama
// dengan "offset di libmain.so" pada hang log lama; salinan libmain.so yang tidak di-strip menamainya)
void Modules(Out& o, const uintptr_t* addr, const char* const* tag, int n) {
    int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    char chunk[2048], line[400], mod[200] = {};
    size_t ll = 0;
    uintptr_t base = 0;
    bool done[40] = {};
    auto handle = [&](const char* ln) {
        const char* p = ln;
        auto hex = [&](uintptr_t& v) {
            v = 0;
            for (;; p++) {
                char c = *p;
                if (c >= '0' && c <= '9') v = v * 16 + uintptr_t(c - '0');
                else if (c >= 'a' && c <= 'f') v = v * 16 + uintptr_t(c - 'a' + 10);
                else break;
            }
        };
        uintptr_t s = 0, e = 0;
        hex(s);
        if (*p == '-') p++;
        hex(e);
        char perms[5] = {};
        while (*p == ' ') p++;
        for (int i = 0; i < 4 && p[i]; i++) perms[i] = p[i];
        for (int field = 0; field < 4; field++) {  // perms, offset, dev, inode
            while (*p && *p != ' ') p++;
            while (*p == ' ') p++;
        }
        if (*p) {
            if (std::strncmp(mod, p, sizeof mod - 1) != 0) {
                size_t k = 0;
                while (p[k] && k < sizeof mod - 1) mod[k] = p[k], k++;
                mod[k] = 0;
                base = s;
            }
        } else {
            mod[0] = 0;
            base = s;
        }
        for (int i = 0; i < n && i < 40; i++) {
            if (done[i] || addr[i] < s || addr[i] >= e) continue;
            done[i] = true;
            o.Str("  ");
            o.Str(tag[i]);
            o.Put(' ');
            o.Hex(addr[i]);
            o.Str(" = ");
            o.Str(mod[0] ? mod : "[anon]");
            o.Str(" +");
            o.Hex(addr[i] - base);
            o.Put(' ');
            o.Str(perms);
            Dl_info di{};  // offset dari awal libmain.so dan nama fungsi bila simbolnya ada
            if (dladdr(reinterpret_cast<void*>(addr[i]), &di) && di.dli_fbase) {
                o.Str(" lib+");
                o.Hex(addr[i] - reinterpret_cast<uintptr_t>(di.dli_fbase));
                if (di.dli_sname) {
                    o.Put(' ');
                    o.Str(di.dli_sname);
                }
            }
            o.Nl();
        }
    };
    ssize_t r;
    while ((r = read(fd, chunk, sizeof chunk)) > 0)
        for (ssize_t i = 0; i < r; i++) {
            if (chunk[i] == '\n') {
                line[ll] = 0;
                handle(line);
                ll = 0;
            } else if (ll < sizeof line - 1) {
                line[ll++] = chunk[i];
            }
        }
    close(fd);
    for (int i = 0; i < n && i < 40; i++)
        if (!done[i]) {
            o.Str("  ");
            o.Str(tag[i]);
            o.Put(' ');
            o.Hex(addr[i]);
            o.Str(" = (no mapping)\n");
        }
}

// baris yang diawali salah satu awalan dari sebuah berkas /proc (status, meminfo)
void ProcLines(Out& o, const char* path, const char* const* prefix, int np) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    char buf[4096];
    ssize_t r = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (r <= 0) return;
    buf[r] = 0;
    for (char* ln = buf; *ln;) {
        char* end = ln;
        while (*end && *end != '\n') end++;
        for (int i = 0; i < np; i++) {
            size_t k = std::strlen(prefix[i]);
            if (std::strncmp(ln, prefix[i], k) == 0) {
                o.Str("  ");
                for (char* c = ln; c < end; c++) o.Put(*c);
                o.Nl();
                break;
            }
        }
        ln = *end ? end + 1 : end;
    }
}

// kandidat alamat kembali tamu: nilai di tumpukan tamu yang jatuh di dalam kode game
void GuestStack(Out& o, kernel::Thread* t) {
    if (!t || !t->ctx) return;
    uint32_t esp = 0;
    if (!SafeRead(reinterpret_cast<uintptr_t>(&t->ctx->esp), &esp, sizeof esp)) return;
    o.Str("  guest thread ");
    o.Hex(t->id);
    o.Str(" esp=");
    o.Hex(esp);
    o.Str(" code addresses on its stack (sub_XXXXXXXX contains them):");
    int listed = 0;
    for (uint32_t i = 0; i < 128 && listed < 24; i++) {
        uint32_t v = 0;
        if (!SafeRead(reinterpret_cast<uintptr_t>(kernel::HostPtr(esp + i * 4)), &v, sizeof v)) break;
        if (v >= X86CodeBase && v < X86CodeEnd) {
            o.Put(' ');
            o.Hex(v);
            listed++;
        }
    }
    o.Nl();
}

const char* SigName(int s) {
    switch (s) {
        case SIGSEGV: return "SIGSEGV";
        case SIGBUS: return "SIGBUS";
        case SIGILL: return "SIGILL";
        case SIGFPE: return "SIGFPE";
        case SIGABRT: return "SIGABRT";
        case SIGSYS: return "SIGSYS";
        default: return "signal";
    }
}

void OnCrash(int sig, siginfo_t* info, void* uc_) {
    auto restore = [&] {
        sigaction(sig, &g_old[sig], nullptr);
        // sent by a thread (abort, tgkill): send it again once this handler returns; a fault happens again by itself
        if (!info || info->si_code <= 0) syscall(SYS_tgkill, getpid(), gettid(), sig);
    };
    if (g_busy.exchange(1)) {  // a second crash, in the handler or on another thread: no more work
        restore();
        return;
    }
    int fd = OpenReport(g_path);
    if (fd < 0 && g_path2[0]) fd = OpenReport(g_path2);
    if (fd >= 0) {  // penunjuk singkat di riwayat crash.log
        const int hist = OpenLog();
        if (hist >= 0) {
            Out h(hist);
            PutTime(h);
            h.Str(" NATIVE CRASH ");
            h.Str(SigName(sig));
            h.Str(", laporan di crash_*_");
            h.Dec(uint64_t(getpid()));
            h.Str(".log\n");
            h.Flush();
            close(hist);
        }
    } else {
        fd = OpenLog();
    }
    if (fd >= 0) {
        auto* uc = static_cast<ucontext_t*>(uc_);
        Out o(fd);
        o.Str("\n=== NATIVE CRASH ");
        PutTime(o);
        o.Str(" ===\nsignal ");
        o.Dec(uint64_t(sig));
        o.Put(' ');
        o.Str(SigName(sig));
        o.Str(" code=");
        o.Dec(uint64_t(info ? info->si_code : 0));
        o.Str(" fault_addr=");
        o.Hex(info ? reinterpret_cast<uintptr_t>(info->si_addr) : 0);
        char name[20] = {};
        prctl(PR_GET_NAME, reinterpret_cast<unsigned long>(name), 0, 0, 0);
        o.Str("\npid=");
        o.Dec(uint64_t(getpid()));
        o.Str(" tid=");
        o.Dec(uint64_t(gettid()));
        o.Str(" thread=");
        o.Str(name);
        timespec now{};
        clock_gettime(CLOCK_MONOTONIC, &now);
        o.Str(" uptime_s=");
        o.Dec(uint64_t(now.tv_sec - g_start.tv_sec));
        o.Str(" frames=");
        o.Dec(g_presents ? g_presents() : 0);
        o.Str(" foreground=");
        o.Dec(host::Foreground() ? 1 : 0);
        o.Str(" in_match=");
        o.Dec(game::InMatch() ? 1 : 0);
        o.Nl();
        uintptr_t addr[40];
        const char* tag[40];
        int n = 0;
        if (uc) {
            const uintptr_t sp = uc->uc_mcontext.sp, lr = uc->uc_mcontext.regs[30];
            uintptr_t fp = uc->uc_mcontext.regs[29];
            addr[n] = uc->uc_mcontext.pc, tag[n++] = "pc";
            addr[n] = lr, tag[n++] = "lr";
            for (int i = 0; i < 24 && fp > sp && fp < sp + (64u << 20) && !(fp & 7); i++) {
                uintptr_t rec[2];
                if (!SafeRead(fp, rec, sizeof rec)) break;
                addr[n] = rec[1], tag[n++] = "frame";
                if (rec[0] <= fp) break;
                fp = rec[0];
            }
            o.Str("sp=");
            o.Hex(sp);
            o.Nl();
        }
        o.Str("host frames (module +offset from its first mapping; use the unstripped libmain.so):\n");
        Modules(o, addr, tag, n);
        if (g_x86_trap_note[0]) {
            o.Str("trap:\n");
            o.Str(g_x86_trap_note);
        }
        o.Str("guest:\n");
        GuestStack(o, kernel::Current());
        o.Str("memory:\n");
        static const char* const kStatus[] = {"VmRSS", "VmHWM", "VmSwap", "Threads"};
        static const char* const kMem[] = {"MemAvailable", "SwapFree"};
        ProcLines(o, "/proc/self/status", kStatus, 4);
        ProcLines(o, "/proc/meminfo", kMem, 2);
        o.Str("=== END ===\n");
        o.Flush();
        close(fd);
    }
    restore();
}

}  // namespace

namespace crashlog {

void Install(const char* header, uint32_t (*presents)()) {
    namespace fs = std::filesystem;
    g_presents = presents;
    clock_gettime(CLOCK_MONOTONIC, &g_start);
    time_t t = time(nullptr);
    tm lt{};
    localtime_r(&t, &lt);
    g_gmtoff = lt.tm_gmtoff;
    std::error_code ec;
    fs::path dir = fs::path(host::kShared) / "logs";
    fs::create_directories(dir, ec);
    std::snprintf(g_path, sizeof g_path, "%s/crash.log", dir.c_str());
    if (const char* own = SDL_GetAndroidExternalStoragePath()) {
        fs::path d2 = fs::path(own) / "logs";
        fs::create_directories(d2, ec);
        std::snprintf(g_path2, sizeof g_path2, "%s/crash.log", d2.c_str());
    }
    for (const char* p : {g_path, g_path2}) {
        struct stat st{};
        if (p[0] && stat(p, &st) == 0 && st.st_size > kMaxBytes) {
            std::string old = std::string(p).substr(0, std::string(p).rfind('/')) + "/crash_old.log";
            std::rename(p, old.c_str());
        }
    }
    PruneReports(dir);
    if (const char* own = SDL_GetAndroidExternalStoragePath()) PruneReports(fs::path(own) / "logs");
    if (pipe2(g_pipe, O_NONBLOCK | O_CLOEXEC) != 0) g_pipe[0] = g_pipe[1] = -1;
    stack_t ss{};
    ss.ss_sp = g_altstack;
    ss.ss_size = sizeof g_altstack;
    sigaltstack(&ss, nullptr);
    for (int sig : kSignals) {
        struct sigaction sa{};
        sa.sa_sigaction = OnCrash;
        sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigemptyset(&sa.sa_mask);
        sigaction(sig, &sa, &g_old[sig]);
    }
    Line("native crash handler on, pid %d | %s", int(getpid()), header ? header : "");
}

void Line(const char* fmt, ...) {
    char msg[700];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    std::lock_guard<std::mutex> lk(g_line_mu);
    int fd = OpenLog();
    if (fd < 0) return;
    Out o(fd);
    PutTime(o);
    o.Str(" NATIVE ");
    o.Str(msg);
    o.Nl();
    o.Flush();
    close(fd);
}

void GuestThreads() {
    std::lock_guard<std::mutex> lk(g_line_mu);
    int fd = OpenLog();
    if (fd < 0) return;
    Out o(fd);
    for (const kernel::ThreadRef& t : kernel::Threads()) GuestStack(o, t.get());
    o.Flush();
    close(fd);
}

}  // namespace crashlog
#else
#include "crashlog.h"
namespace crashlog {
void Install(const char*, uint32_t (*)()) {}
void Line(const char*, ...) {}
void GuestThreads() {}
}  // namespace crashlog
#endif
