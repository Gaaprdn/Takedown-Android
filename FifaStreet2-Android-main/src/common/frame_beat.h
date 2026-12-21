#pragma once
// Satu jam untuk frame (tahap 2, 0.2.1): pacer (app::Pace / PaceAt) mengumumkan tiap batas frame, dan thread
// "vertical blank" serta D3DDevice_BlockUntilVerticalBlank mengikutinya. Sebelumnya ketiganya punya jam 60 Hz sendiri
// yang fasenya bergeser, sehingga tiap beberapa detik satu frame tampil dua kali atau satu blank lewat tanpa swap.
// Hanya aktif bila periode pacer dekat 60 Hz; di luar itu (batas 30, 90, tanpa batas) blank berjalan sendiri seperti dulu.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace game {

struct FrameBeat {
    std::mutex m;
    std::condition_variable cv;
    std::atomic<uint64_t> count{0};
    std::atomic<int64_t> last_ns{0};  // waktu beat terakhir (steady_clock), 0 = belum ada
};

inline FrameBeat& Beat() {
    static FrameBeat b;
    return b;
}

inline int64_t BeatNowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// dipanggil pacer tepat setelah batas frame; periode di luar 14,5 sampai 19,5 ms tidak diumumkan
inline void BeatPublish(std::chrono::nanoseconds period) {
    if (period < std::chrono::microseconds(14500) || period > std::chrono::microseconds(19500)) return;
    FrameBeat& b = Beat();
    b.last_ns.store(BeatNowNs(), std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(b.m);
        b.count.fetch_add(1, std::memory_order_relaxed);
    }
    b.cv.notify_all();
}

// pacer masih mengumumkan (beat terakhir kurang dari 60 ms lalu)
inline bool BeatLive() {
    int64_t last = Beat().last_ns.load(std::memory_order_relaxed);
    return last != 0 && BeatNowNs() - last < 60000000;
}

// tunggu beat yang belum dilihat sampai batas waktu; true bila ada beat baru, seen diperbarui
inline bool BeatWait(uint64_t& seen, std::chrono::steady_clock::time_point deadline) {
    FrameBeat& b = Beat();
    std::unique_lock<std::mutex> lock(b.m);
    b.cv.wait_until(lock, deadline, [&] { return b.count.load(std::memory_order_relaxed) != seen; });
    uint64_t c = b.count.load(std::memory_order_relaxed);
    bool fresh = c != seen;
    seen = c;
    return fresh;
}

}  // namespace game
