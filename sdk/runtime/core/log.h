#pragma once
// 0.6.47 (the player's request): all logging is removed. The names stay so the call sites compile; nothing is evaluated,
// written to a file or sent anywhere
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <string>

namespace logx {
template <class... A> inline void Discard(const A&...) {}
constexpr bool Verbose() { return false; }
inline void Flush() {}
}  // namespace logx

#define LOG_OFF_(...) do { if (false) ::logx::Discard(__VA_ARGS__); } while (0)
#define LOGD(...) LOG_OFF_(__VA_ARGS__)
#define LOGI(...) LOG_OFF_(__VA_ARGS__)
#define LOGW(...) LOG_OFF_(__VA_ARGS__)
#define LOGE(...) LOG_OFF_(__VA_ARGS__)
#define LOGR(...) LOG_OFF_(__VA_ARGS__)
#define LOG_FIRST(n, ...) LOG_OFF_(__VA_ARGS__)
