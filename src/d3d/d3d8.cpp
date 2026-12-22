// Direct3D 8 (XDK 5849) entry points the title calls, implemented on the host renderer.
// Resource creation, locking and the XG helpers stay recompiled: they only manage memory.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "app/app.h"
#include "common/menu.h"
#include "common/fe_mouse.h"
#include "common/frame_beat.h"
#include "common/hudlog.h"
#include "common/game_font.h"
#include "common/options.h"
#include "core/cpu.h"
#include "core/diag.h"
#include "d3d/gpu_frame.h"
#include "gpu/backend.h"
#include "gpu/texture.h"
#include "gpu/vertex.h"
#include "xdk/d3d8.h"
#include "xdk/hle.h"
#include "xdk/layout.h"

// native/stats.cpp: CPU and GPU load in percent and temperatures in degrees, -1 where the device does not tell
namespace host {
void SamplePerf();
float CpuLoad();
float GpuLoad();
float CpuTemp();
float GpuTemp();
float BatteryTemp();
// PERFORMANCE LOG's extras, from the same file
int CpuFreqs(int (&cur)[16], int (&max)[16]);
void ProcessMemory(uint64_t& rss_mb, uint64_t& swap_mb, uint64_t& avail_mb);
std::string TopThreads(double wall_s, int top);
void ThermalState(int& status, int& headroom_pct);
}  // namespace host

using namespace kernel;

// [rev log-lengkap-14] hook HUD LOG yang dulu hanya ada di sdk/runtime/xdk/d3d8.cpp. CMakeLists.txt MENGECUALIKAN berkas SDK itu
// (diganti berkas ini), jadi NoteGuestDraw/NoteTextureLock tidak pernah dipanggil di build devbug7-13 dan penghitung
// "draw per lapisan" (lay_draws, drain_draws_prev) selalu 0. Dipindah ke sini; weak, jadi build tanpa hudlog.cpp tetap jalan.
namespace kernel {
__attribute__((weak)) void NoteTextureLock(uint32_t data, uint32_t format, uint32_t w, uint32_t h, uint32_t flags);
__attribute__((weak)) void NoteGuestDraw(uint32_t prim, uint32_t count);
}  // namespace kernel

// configs written before the SDK knew the name
#ifndef SYM_D3DDevice_BeginPush
#define SYM_D3DDevice_BeginPush FFFFFE00
#define HAS_D3DDevice_BeginPush 0
#endif
#ifndef SYM_D3DDevice_EndPush
#define SYM_D3DDevice_EndPush FFFFFE01
#define HAS_D3DDevice_EndPush 0
#endif
#ifndef SYM_D3DDevice_SetPalette
#define SYM_D3DDevice_SetPalette FFFFFE02
#define HAS_D3DDevice_SetPalette 0
#endif

namespace d3d {
uint32_t g_force_trace = 0;  // diagnosa film: hook memaksa trace SEMUA draw selama N frame berikutnya
void ForceTrace(uint32_t frames) { g_force_trace = frames; }

namespace {

// A/B switch: 0 draws on the title's thread, as before
#ifndef XBE_RENDER_THREAD
#define XBE_RENDER_THREAD 1
#endif
constexpr bool kRenderThread = XBE_RENDER_THREAD;

// D3D globals of this build
constexpr uint32_t kDevice = SYM(D3D_Device);        // the static CDevice, g_pDevice points at it
constexpr uint32_t kDevicePtr = SYM(D3D_pDevice);
constexpr uint32_t kIndexData = SYM(D3D_IndexData);  // index data base the inline draws read
constexpr uint32_t kDirtyFlags = SYM(D3D_DirtyFlags);
constexpr uint32_t kTextureState = SYM(D3D_DeferredTextureState);  // [4][32]
constexpr uint32_t kRenderState = SYM(D3D_RenderState);            // [166]
constexpr uint32_t kStreams = SYM(D3D_Streams);                    // [16] stride, offset, buffer
constexpr uint32_t kSimpleEncode = SYM(D3D_SimpleRenderStateEncode);

// CDevice fields mirrored so the recompiled getters and resource code see what the XDK would
constexpr uint32_t kDevPush = XDK_CDevice_Push;
constexpr uint32_t kDevThreshold = XDK_CDevice_PushThreshold;
constexpr uint32_t kDevBaseVertex = XDK_CDevice_BaseVertex;
constexpr uint32_t kDevIndexBuffer = XDK_CDevice_IndexBuffer;
constexpr uint32_t kDevTextures = XDK_CDevice_Textures;
constexpr uint32_t kDevRenderTarget = XDK_CDevice_RenderTarget;
constexpr uint32_t kDevDepth = XDK_CDevice_Depth;
constexpr uint32_t kDevSwapCount = XDK_CDevice_SwapCount;
constexpr uint32_t kDevBackBuffer = XDK_CDevice_BackBuffer;
constexpr uint32_t kDevFrontBuffer = XDK_CDevice_FrontBuffer;
constexpr uint32_t kDevZScale = XDK_CDevice_ZScale;
constexpr uint32_t kDevSuperX = XDK_CDevice_SuperSampleX;
constexpr uint32_t kDevSuperY = XDK_CDevice_SuperSampleY;
constexpr uint32_t kDevTransforms = XDK_CDevice_Transforms;
constexpr uint32_t kDevPalettes = XDK_CDevice_Palettes;
constexpr uint32_t kStageStates = XDK_TextureState_Stage;
constexpr uint32_t kStreamSize = XDK_Stream_Size;

// D3DResource, D3DPixelContainer and D3DSurface fields
constexpr uint32_t kResCommon = 0;  // reference counts and type
constexpr uint32_t kResData = 4;
constexpr uint32_t kResLock = 8;
constexpr uint32_t kContainerFormat = 12;
constexpr uint32_t kContainerSize = 16;
constexpr uint32_t kSurfaceParent = 0x14;
constexpr uint32_t kSurfaceBytes = 24;
constexpr uint32_t kHeaderBytes = 20;  // a header without the surface parent

// Common: the device's references in bits 19 to 22, the type in bits 16 to 18
constexpr uint32_t kInternalRefs = 0x780000;
constexpr uint32_t kTitleRefs = 0xFFFF;  // the title's references
constexpr uint32_t kInternalRef = 0x80000;
constexpr uint32_t kTypeMask = 0x70000;
constexpr uint32_t kTypeTexture = 0x40000;
constexpr uint32_t kTypeSurface = 0x50000;

constexpr uint32_t kVsConstants = 192;  // hardware vertex constant registers
constexpr uint32_t kPsConstants = 16;

gpu::State g_state;
std::unique_ptr<gpu::Backend> g_backend;
std::recursive_mutex g_lock;

std::unordered_map<uint32_t, std::shared_ptr<gpu::VertexShader>> g_vs;
std::unordered_map<uint32_t, std::shared_ptr<gpu::PixelShader>> g_ps;
std::array<uint32_t, 3> g_buffers{};  // front, back surfaces
std::array<bool, 3> g_buffers_titles{};  // the title's own surfaces, from its present parameters: never freed here
uint32_t g_buffer_count = 2;
uint32_t g_depth = 0;
bool g_depth_titles = false;
uint32_t g_scratch_push = 0;
uint32_t g_scratch_size = 0;
uint32_t g_walk = 0;  // first scratch command not read yet

uint32_t Dev(uint32_t off) { return R32(kDevice + off); }

// verbose builds: what each render target took between swaps, logged every 120 frames
struct TargetStat {
    uint32_t size = 0, format = 0, depth = 0, draws = 0, programmable = 0, clears = 0, prims = 0;
};
std::map<uint32_t, TargetStat> g_target_stats;
bool g_trace = false;  // verbose builds: every D3D call of this frame is logged
#define TRACE(...)     do {         if (g_trace) LOGI("trace: " __VA_ARGS__);     } while (0)
std::map<uint32_t, uint32_t> g_walked;  // verbose builds: methods walked by first method, dwords
void CountTarget(bool clear, uint32_t prims = 0) {
    if (!logx::Verbose()) return;
    if (!clear)
        TRACE("draw %u vertices rt %08X zs %08X vp %u %u %u %u vs %08X tex0 %08X (data %08X fmt %08X size %08X) "
              "zenable %u stencil %u blend %u", prims, g_state.rt.data, g_state.zs.data, g_state.viewport.x, g_state.viewport.y,
              g_state.viewport.w, g_state.viewport.h, g_state.vs_handle, g_state.textures[0],
              g_state.textures[0] ? R32(g_state.textures[0] + kResData) : 0,
              g_state.textures[0] ? R32(g_state.textures[0] + kContainerFormat) : 0,
              g_state.textures[0] ? R32(g_state.textures[0] + kContainerSize) : 0,
              R32(kRenderState + gpu::kRsZEnable * 4), R32(kRenderState + gpu::kRsStencilEnable * 4), g_state.simple.size() > 0x304 / 4 ? g_state.simple[0x304 / 4] : 0);
    if (!clear)
        TRACE("  blend %X src %X dst %X mask %08X zfunc %X zwrite %X tex1 %08X tex2 %08X tex3 %08X ps %08X",
              g_state.simple[gpu::kMBlendEnable >> 2], g_state.simple[gpu::kMSrcBlend >> 2], g_state.simple[gpu::kMDestBlend >> 2],
              g_state.simple[gpu::kMColorWriteEnable >> 2], g_state.simple[gpu::kMZFunc >> 2], g_state.simple[gpu::kMZWriteEnable >> 2],
              g_state.textures[1], g_state.textures[2], g_state.textures[3], g_state.ps ? g_state.ps->handle : 0);
    // diagnosa film hitam: ukuran dan isi tekstur 0 (hash 16 KB pertama berubah tiap frame kalau film benar-benar masuk)
    if (!clear && g_trace && g_state.textures[0]) {
        uint32_t tf = R32(g_state.textures[0] + kContainerFormat);
        uint32_t tva = mem::VirtualFromPhysical(R32(g_state.textures[0] + kResData));
        if (tva) {
            const uint8_t* tp = static_cast<const uint8_t*>(HostPtr(tva));
            uint64_t th = 1469598103934665603ull;
            for (uint32_t i = 0; i < 16384; i++) th = (th ^ tp[i]) * 1099511628211ull;
            LOGI("trace:   tex0 colorfmt %02X dims %ux%u mips %u hash %016llX bytes %02X %02X %02X %02X %02X %02X %02X %02X",
                 (tf >> 8) & 0xFF, 1u << ((tf >> 20) & 0xF), 1u << ((tf >> 24) & 0xF), (tf >> 16) & 0xF,
                 static_cast<unsigned long long>(th), tp[0], tp[1], tp[2], tp[3], tp[4], tp[5], tp[6], tp[7]);
        }
    }
    TargetStat& t = g_target_stats[g_state.rt.data];
    t.size = g_state.rt.size;
    t.format = g_state.rt.format;
    t.depth = g_state.zs.data;
    if (clear) {
        t.clears++;
        return;
    }
    t.draws++;
    t.prims += prims;
    if (g_state.vs_handle & 1) t.programmable++;
}
void LogTargets(uint32_t frame) {
    if (!logx::Verbose() || frame % 120) return;
    for (auto& [data, t] : g_target_stats)
        LOGI("frame %u: target %08X size %08X format %08X depth %08X: %u draws (%u shaded, %u vertices), %u clears",
             frame, data, t.size, t.format, t.depth, t.draws, t.programmable, t.prims, t.clears);
    g_target_stats.clear();
}
void SetDev(uint32_t off, uint32_t v) { W32(kDevice + off, v); }

// The device's own references: a count in bits 19 to 22 of the resource's first dword. A surface's first one
// also holds its parent. The library's functions do it when the image has them, inlined ones are done here.
void AddRef(X86Context& ctx, uint32_t res) {
    if (!res) return;
#if HAS_D3D_InternalAddRef
    GUEST_CALL(D3D_InternalAddRef, ctx, {res});
#else
    (void)ctx;
    uint32_t common = R32(res + kResCommon);
    bool surface = (common & kTypeMask) == kTypeSurface;
    if (!(common & kInternalRefs) && surface) {
        if (uint32_t parent = R32(res + kSurfaceParent)) W32(parent, R32(parent) + kInternalRef);
    }
    W32(res, R32(res) + kInternalRef);
#endif
}
void Release(X86Context& ctx, uint32_t res) {
    if (!res) return;
#if HAS_D3D_InternalRelease
    GUEST_CALL(D3D_InternalRelease, ctx, {res});
#else
    (void)ctx;
    // the library frees a resource nothing holds any more; without its function the memory stays
    auto drop = [](uint32_t r) {
        W32(r, R32(r) - kInternalRef);
        bool unheld = !(R32(r) & (kInternalRefs | kTitleRefs));
        if (unheld) LOG_FIRST(8, "d3d: resource %08X is not freed, the image has no D3D_InternalRelease", r);
    };
    uint32_t common = R32(res + kResCommon);
    bool surface = (common & kTypeMask) == kTypeSurface;
    if ((common & kInternalRefs) == kInternalRef && surface) {
        if (uint32_t parent = R32(res + kSurfaceParent)) drop(parent);
    }
    drop(res);
#endif
}

void Walk(uint32_t end);

// Hardware commands a caller still pushes go to a scratch buffer, rewound at every request once Walk has read it
uint32_t ScratchPush(uint32_t bytes = 0) {
    Walk(Dev(kDevPush));
    uint32_t need = std::max<uint32_t>(0x10000, (bytes + 0x1FFF) & ~0xFFFu);
    if (need > g_scratch_size) {
        if (g_scratch_push) mem::FreeContiguous(g_scratch_push);
        g_scratch_push = mem::AllocContiguous(need, 0, 0xFFFFFFFF, 0x1000);
        g_scratch_size = need;
    }
    SetDev(kDevPush, g_scratch_push);
    SetDev(kDevThreshold, g_scratch_push + g_scratch_size - 0x1000);
    g_walk = g_scratch_push;
    return g_scratch_push;
}

gpu::Surface SurfaceOf(uint32_t header) {
    gpu::Surface s;
    s.header = header;
    if (header) {
        s.data = R32(header + kResData);
        s.format = R32(header + kContainerFormat);
        s.size = R32(header + kContainerSize);
    }
    return s;
}

uint32_t NewSurface(uint32_t w, uint32_t h, uint32_t fmt, uint32_t bpp) {
    uint32_t pitch = (w * bpp + 63) & ~63u;
    uint32_t data = mem::AllocContiguous(pitch * h, 0, 0xFFFFFFFF, 0x1000);
    uint32_t hdr = mem::AllocSystem(kSurfaceBytes);
    W32(hdr + kResCommon, 0x000D0001);  // surface, one reference, one internal reference held by the device
    W32(hdr + kResData, mem::PhysicalFromVirtual(data));
    W32(hdr + kResLock, 0);
    W32(hdr + kContainerFormat, 0x00010021 | (fmt << 8));  // dma A, 2D, one level
    W32(hdr + kContainerSize, (w - 1) | (h - 1) << 12 | (pitch / 64 - 1) << 24);
    W32(hdr + kSurfaceParent, 0);
    return hdr;
}

void SyncDeferred() {
    // what the title pushed itself since, the inline SetVertexShaderConstant's constants among it, applies first
    Walk(Dev(kDevPush));
    // deferred states live in the title's memory, the inline SetRenderState and SetTextureStageState write them
    for (uint32_t i = gpu::kRsDeferredFirst; i < gpu::kRsComplexFirst; i++) g_state.rs[i] = R32(kRenderState + i * 4);
    for (int s = 0; s < 4; s++) {
        uint32_t stage = kTextureState + s * kStageStates * 4;
        for (uint32_t i = 0; i < gpu::kTssBumpEnvMat00; i++) g_state.tss[s][i] = R32(stage + i * 4);
    }
}

float ZScale(const gpu::Surface& zs) {
    uint32_t f = zs.header ? (zs.format >> 8) & 0xFF : 0x2E;
    return f == 0x2C || f == 0x30 ? 65535.0f : 16777215.0f;
}

float g_view_scale = 1.0f;
uint32_t g_pp_raw[14] = {};  // [0.1.10] D3DPRESENT_PARAMETERS mentah, untuk log quad
bool g_own_constants = false;  // D3DSCM_NORESERVEDCONSTANTS: c-38 and c-37 are the title's

// c-38 and c-37 hold the viewport scale and offset, as D3D_GetViewportOffsetAndScale computes them
constexpr uint32_t kViewportScale = 58;
constexpr uint32_t kViewportOffset = 59;

void UpdateViewportConstants() {
    auto& v = g_state.viewport;
    g_state.zscale = ZScale(g_state.zs);
    float hw = v.w * 0.5f;
    float hh = v.h * 0.5f;
    if (!g_own_constants) {
        g_state.vsc[kViewportScale] = {hw * g_view_scale, -hh * g_view_scale, (v.max_z - v.min_z) * g_state.zscale, 0};
        float x = v.x + g_state.ss_offset_x + hw;
        float y = v.y + g_state.ss_offset_y + hh;
        g_state.vsc[kViewportOffset] = {x, y, v.min_z * g_state.zscale, 0};
    }
    // the viewport as the library's SetViewport stores it, for GetViewport and inlined readers
    uint32_t p = kDevice + XDK_CDevice_Viewport;
    W32(p, v.x);
    W32(p + 4, v.y);
    W32(p + 8, v.w);
    W32(p + 12, v.h);
    std::memcpy(HostPtr(p + 16), &v.min_z, 4);
    std::memcpy(HostPtr(p + 20), &v.max_z, 4);
}

void SetComplex(uint32_t rs, uint32_t v) {
    g_state.rs[rs] = v;
    W32(kRenderState + rs * 4, v);
}

// The library's default render and texture stage states; its pushes land in the scratch buffer
void ApplyDefaultStates(X86Context& ctx) {
#if HAS_D3D_InitDefaultState
    GUEST_CALL(D3D_InitDefaultState, ctx, {});
#else
    (void)ctx;
    LOG_FIRST(1, "d3d: the image has no D3D_InitDefaultState, default states were not applied");
#endif
}

}  // namespace

}  // namespace d3d

using namespace d3d;

// device

namespace {
// D3DPRESENT_PARAMETERS fields
constexpr uint32_t kPpWidth = 0;
constexpr uint32_t kPpHeight = 4;
constexpr uint32_t kPpFormat = 8;
constexpr uint32_t kPpCount = 12;
constexpr uint32_t kPpAutoDepth = 0x20;
constexpr uint32_t kPpDepthFormat = 0x24;
constexpr uint32_t kPpFlags = 0x28;
constexpr uint32_t kPpInterval = 0x30;
constexpr uint32_t kPpBufferSurfaces = 0x34;  // [3]: the title's own frame buffers, 0 for the library's
constexpr uint32_t kPpDepthSurface = 0x40;

struct PresentParams {
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint32_t count;
    uint32_t auto_depth;
    uint32_t depth_format;
    uint32_t interval;
    std::array<uint32_t, 3> surfaces;
    uint32_t depth_surface;
};

PresentParams ReadPresentParams(uint32_t pp) {
    PresentParams p;
    p.width = R32(pp + kPpWidth);
    p.height = R32(pp + kPpHeight);
    p.format = R32(pp + kPpFormat);
    p.count = std::max<uint32_t>(R32(pp + kPpCount), 1);
    p.auto_depth = R32(pp + kPpAutoDepth);
    p.depth_format = R32(pp + kPpDepthFormat);
    p.interval = R32(pp + kPpInterval);
    if (!p.width) p.width = 640;
    if (!p.height) p.height = 480;
    for (uint32_t i = 0; i < 3; i++) p.surfaces[i] = R32(pp + kPpBufferSurfaces + i * 4);
    p.depth_surface = R32(pp + kPpDepthSurface);
    return p;
}

PresentParams g_present{};  // the frame buffers' parameters

// a surface NewSurface made, its memory given back; a copy of a title's frame buffer header gives back the header alone
void FreeSurface(uint32_t hdr, bool titles = false) {
    if (!hdr) return;
    if (!titles) mem::FreeContiguous(mem::VirtualFromPhysical(R32(hdr + kResData)));
    mem::FreeSystem(hdr);
}

// The title's own frame buffers (the game's): the library copies each header the present parameters give into
// a record of its own (0x3789D0), the back buffer first, and Swap turns those copies over. The title's headers are
// its own business: the game trades their memory itself before each Swap (0x0C8DA3), for the textures its
// visual treatment reads, and turning them here as well undid that every frame.
void CopyTitleBuffers(const PresentParams& p) {
    for (uint32_t i = 0; i < g_buffer_count; i++) {
        // the library's list is back buffers then the front; here the front is first
        uint32_t src = p.surfaces[i == 0 ? g_buffer_count - 1 : i - 1];
        if (!g_buffers[i]) g_buffers[i] = mem::AllocSystem(kSurfaceBytes);
        // the title's memory in a record of the frame's shape, as NewSurface makes one: the swap turns the memory
        // over, and a record keeping a wider header's size (the game's first buffer says 1280x480) would reach
        // past a 640x480 buffer it is turned onto
        uint32_t h = g_buffers[i], pitch = (p.width * 4 + 63) & ~63u;
        W32(h + kResCommon, 0x000D0001);  // surface, one reference, one internal reference held by the device
        W32(h + kResData, R32(src + kResData));
        W32(h + kResLock, 0);
        W32(h + kContainerFormat, 0x00010021 | (gpu::LinearColorFormat(p.format) << 8));
        W32(h + kContainerSize, (p.width - 1) | (p.height - 1) << 12 | (pitch / 64 - 1) << 24);
        W32(h + kSurfaceParent, 0);
        g_buffers_titles[i] = true;
    }
}

void CreateBuffers(const PresentParams& p) {
    g_present = p;
    uint32_t color_fmt = gpu::LinearColorFormat(p.format);
    g_buffer_count = std::min<uint32_t>(p.count + 1, 3);
    bool titles = true;
    for (uint32_t i = 0; i < g_buffer_count; i++) titles = titles && p.surfaces[i];
    if (titles) {
        CopyTitleBuffers(p);
    } else {
        for (uint32_t i = 0; i < g_buffer_count; i++) {
            g_buffers_titles[i] = false;
            g_buffers[i] = NewSurface(p.width, p.height, color_fmt, 4);
        }
    }
    // a title's depth buffer is used as it is: the library keeps its pointer
    g_depth = 0;
    g_depth_titles = p.depth_surface != 0;
    if (p.depth_surface) {
        g_depth = p.depth_surface;
    } else if (p.auto_depth) {
        uint32_t zf = gpu::LinearDepthFormat(p.depth_format);
        g_depth = NewSurface(p.width, p.height, zf, zf == 0x30 || zf == 0x31 ? 2 : 4);  // 0x30 LIN_D16, 0x31 LIN_F16
    }
}

void EnsureBackend(uint32_t w, uint32_t h) {
    if (g_backend) return;
    g_backend = gpu::CreateBackend();
    if (!g_backend->Init(w, h)) LOGE("d3d: renderer init failed");
    if (kRenderThread) g_backend = gpu::CreateThreadedBackend(std::move(g_backend));
}

// the device fields the recompiled getters read: targets, super sampling and depth scale
void ApplyDeviceTargets() {
    SetDev(kDevRenderTarget, g_buffers[1]);
    SetDev(kDevDepth, g_depth);
    SetDev(kDevBackBuffer, g_buffers[1]);
    SetDev(kDevFrontBuffer, g_buffers[1]);
    float one = 1.0f;
    uint32_t depth_format = g_depth ? R32(g_depth + kContainerFormat) >> 8 & 0xFF : 0;
    float zs = depth_format == 0x30 ? 65535.0f : 16777215.0f;
    std::memcpy(HostPtr(kDevice + kDevSuperX), &one, 4);
    std::memcpy(HostPtr(kDevice + kDevSuperY), &one, 4);
    std::memcpy(HostPtr(kDevice + kDevZScale), &zs, 4);
}

// what the library's vertical blank interrupt leaves for the title: count, event, callback
void VerticalBlank(X86Context& ctx) {
    using clock = std::chrono::steady_clock;
    uint32_t info = mem::AllocSystem(12), shown = 0;
    uint64_t seen_beat = game::Beat().count.load(std::memory_order_relaxed);
    auto next = clock::now();
    for (;;) {
        // films pace on the count: it stands still through a focus pause
        while (game::g_focus_paused) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            next = clock::now();
        }
        if (game::BeatLive()) {
            // the pacer's frame boundary is the blank: one blank per presented frame, on the clock the display follows;
            // no beat for 21 ms (a stall, a load) and the blank comes anyway, so the count keeps real time
            game::BeatWait(seen_beat, clock::now() + std::chrono::milliseconds(21));
            next = clock::now();
        } else {
            seen_beat = game::Beat().count.load(std::memory_order_relaxed);
            next = std::max(next + std::chrono::microseconds(16667), clock::now());
            std::this_thread::sleep_until(next);
        }
        uint32_t count = Dev(XDK_CDevice_VBlankCount) + 1, swaps = Dev(kDevSwapCount);
        SetDev(XDK_CDevice_VBlankCount, count);
        ObjectRef event = FromPointer(kDevice + XDK_CDevice_VBlankEvent);
        SetEvent(*event);
        if (uint32_t callback = Dev(XDK_CDevice_VBlankCallback)) {
            // blank count, swaps shown, 1 when this blank showed one
            W32(info, count);
            W32(info + 4, swaps);
            W32(info + 8, swaps != shown);
            CallGuest(ctx, callback, {info});
        }
        shown = swaps;
        // the title clears the event in its own memory before a wait, which the host object does not see
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        ResetEvent(*event);
    }
}

// fields the library's device init sets that inlined library code and the default states read, and the vertical
// blank the console's interrupt gave
void InitDeviceFields() {
    float one = 1.0f;
    SetDev(XDK_CDevice_AutoDepth, g_depth);
    std::memcpy(HostPtr(kDevice + XDK_CDevice_BackBufferScale), &one, 4);
    std::memcpy(HostPtr(kDevice + XDK_CDevice_BackBufferScale + 4), &one, 4);
    SetDev(XDK_CDevice_DisplayFlags, 0x400000 | (app::Widescreen() ? 0x10000 : 0));  // 60 Hz, widescreen
    SetDev(XDK_CDevice_VertexShader, SYM(D3D_FvfShader));
    SetDev(XDK_CDevice_VBlankEvent, 0x00040000);  // notification event, signalled
    SetDev(XDK_CDevice_VBlankEvent + 4, 1);
    static bool started = false;
    if (!started) StartHostThread("vertical blank", VerticalBlank);
    started = true;
}
}  // namespace

HLE_STDCALL(Direct3D_CreateDevice, 6) {
    XDK_REQUIRE("d3d", XDK_DATA(D3D_Device), XDK_DATA(D3D_pDevice), XDK_DATA(D3D_DirtyFlags),
                XDK_DATA(D3D_DeferredTextureState), XDK_DATA(D3D_RenderState), XDK_DATA(D3D_Streams),
                XDK_DATA(D3D_SimpleRenderStateEncode));
    XDK_REQUIRE("d3d", XDK_KEY(CDevice_Push), XDK_KEY(CDevice_PushThreshold), XDK_KEY(CDevice_BaseVertex),
                XDK_KEY(CDevice_IndexBuffer), XDK_KEY(CDevice_ZScale), XDK_KEY(CDevice_SuperSampleX),
                XDK_KEY(CDevice_SuperSampleY), XDK_KEY(CDevice_Transforms), XDK_KEY(CDevice_Textures),
                XDK_KEY(CDevice_RenderTarget), XDK_KEY(CDevice_Depth), XDK_KEY(CDevice_BackBuffer),
                XDK_KEY(CDevice_FrontBuffer), XDK_KEY(CDevice_SwapCount), XDK_KEY(CDevice_Size),
                XDK_KEY(DirtyFlags_Texture), XDK_KEY(TextureState_Stage), XDK_KEY(Stream_Size),
                XDK_KEY(Stream_Stride), XDK_KEY(Stream_Buffer));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t pp = a[4];  // D3DPRESENT_PARAMETERS
    PresentParams p = ReadPresentParams(pp);
    for (int i = 0; i < 14; i++) g_pp_raw[i] = R32(pp + i * 4);
    LOGI("d3d: CreateDevice %ux%u format %X buffers %u depth %u format %X interval %X flags %X", p.width, p.height,
         p.format, p.count, p.auto_depth, p.depth_format, p.interval, R32(pp + kPpFlags));
    std::memset(HostPtr(kDevice), 0, XDK_CDevice_Size);
    W32(kDevicePtr, kDevice);
    ScratchPush();

    CreateBuffers(p);
    EnsureBackend(p.width, p.height);
    g_state = gpu::State{};
    g_state.viewport = {0, 0, p.width, p.height, 0.0f, 1.0f};
    ApplyDeviceTargets();
    InitDeviceFields();
    g_state.rt = SurfaceOf(g_buffers[1]);
    g_state.zs = SurfaceOf(g_depth);
    UpdateViewportConstants();
    ApplyDefaultStates(ctx);
    if (a[5]) W32(a[5], kDevice);
    return 0;
}

// The library's Reset frees the frame buffers through the title's XMemFree, which never allocated these host
// surfaces: new ones are made as CreateDevice makes them
HLE_STDCALL(D3DDevice_Reset, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    PresentParams p = ReadPresentParams(a[0]);
    const PresentParams& o = g_present;
    bool same = p.width == o.width && p.height == o.height && p.format == o.format && p.count == o.count &&
                p.auto_depth == o.auto_depth && p.depth_format == o.depth_format && p.surfaces == o.surfaces &&
                p.depth_surface == o.depth_surface;
    LOGI("d3d: Reset%s %ux%u format %X buffers %u depth %u format %X interval %X", same ? " (same buffers)" : "", p.width, p.height, p.format, p.count,
         p.auto_depth, p.depth_format, p.interval);
    if (same && g_buffers_titles[0]) CopyTitleBuffers(p);  // the library copies the title's headers again
    if (!same) {
        // the renderer may still read them: it finishes first
        if (g_backend) g_backend->Flush();
        for (uint32_t i = 0; i < g_buffer_count; i++) FreeSurface(std::exchange(g_buffers[i], 0), g_buffers_titles[i]);
        FreeSurface(std::exchange(g_depth, 0), g_depth_titles);
        CreateBuffers(p);
    }
    ApplyDeviceTargets();
    SetDev(XDK_CDevice_AutoDepth, g_depth);
    g_state.viewport = {0, 0, p.width, p.height, 0.0f, 1.0f};
    g_state.scissor_count = 0;
    g_state.rt = SurfaceOf(g_buffers[1]);
    g_state.zs = SurfaceOf(g_depth);
    UpdateViewportConstants();
    return 0;
}

HLE_STDCALL(D3DDevice_Release, 0) { return 1; }

// synchronisation, the renderer never runs behind

namespace {
// perf diagnostic: who blocks on which surface, once each
void LogBlockOnce(X86Context& ctx, uint32_t data) {
    static std::unordered_set<uint32_t> seen;
    if (!diag::Perf() || !seen.insert(data).second) return;
    uint32_t code[4] = {};
    uint32_t n = 0;
    for (uint32_t i = 0; i < 32 && n < 4; i++) {
        uint32_t v = R32(ctx.esp + i * 4);
        if (v >= X86CodeBase && v < X86CodeEnd) code[n++] = v;
    }
    LOGI("d3d: BlockOnResource on surface %08X, stack %08X %08X %08X %08X", data, code[0], code[1], code[2], code[3]);
}
}  // namespace

HLE_STDCALL(D3D_BlockOnResource, 1) {
    uint32_t res = a[0];
    if (res && g_backend) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        uint32_t type = R32(res + kResCommon) & kTypeMask;
        if (type == kTypeTexture || type == kTypeSurface) {
            uint32_t data = mem::VirtualFromPhysical(R32(res + kResData));
            LogBlockOnce(ctx, data);
            g_backend->Sync(data, 0);
        } else {
            g_backend->WaitResource(res);
        }
    }
    gpu::MarkDirty(res);
    return 0;
}
// lock(resource, face, level, locked, rect, flags): D3DLOCK_NOOVERWRITE skips the block above, yet a
// title may read what the GPU drew
HLE_WRAP(Lock2DSurface, 6) {
    uint32_t res = a[0];
    if (res && NoteTextureLock && g_count_calls.load(std::memory_order_relaxed)) {
        gpu::TextureDesc d;
        if (gpu::Describe(res, d)) NoteTextureLock(d.data, d.format, d.width, d.height, a[5]);
    }
    if ((a[5] & 0x20) && res && g_backend) {  // D3DLOCK_NOOVERWRITE
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_backend->SyncLate(mem::VirtualFromPhysical(R32(res + kResData)));
        // dari port FIFA Street 2 (DUGAAN, belum diuji di Burnout 3): teks ditulis CPU ke strip P8 lewat lock NOOVERWRITE, yang melewati
        // BlockOnResource (satu-satunya tempat MarkDirty). Tanpa tanda ini tekstur baru diunggah ulang lewat hash
        // sampel/penuh (tiap 8-32 frame), jadi teks basi atau tidak tampil.
        gpu::MarkDirty(res);
    }
}
HLE_STDCALL(D3DResource_BlockUntilNotBusy, 1) {
    if (a[0] && g_backend) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_backend->WaitResource(a[0]);
    }
    gpu::MarkDirty(a[0]);
    return 0;
}
HLE_STDCALL(D3DResource_IsBusy, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return a[0] && g_backend && g_backend->Busy(a[0]) ? 1 : 0;
}
HLE_STDCALL(D3D_BlockOnTime, 2) { return 0; }
HLE_STDCALL(D3DDevice_BlockOnFence, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_backend) g_backend->WaitFence(a[0]);
    return 0;
}
HLE_STDCALL(D3DDevice_InsertFence, 0) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return g_backend ? g_backend->Fence() : 0;
}
HLE_STDCALL(D3DDevice_IsFencePending, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return g_backend && g_backend->FencePending(a[0]) ? 1 : 0;
}
// The library compares the miniport's FIFO pointers, which no host GPU moves. the game spins on it until idle
// (0x0BEB30), and a fence of its own would always be pending at the moment it is asked: idle, as the locks and
// fences already wait on the replay where the title touches what the GPU reads
#if HAS_D3DDevice_IsBusy
HLE_STDCALL(D3DDevice_IsBusy, 0) { return 0; }
#endif
// Visibility tests count no pixels on this backend, and the library's result would wait for a report the GPU never
// writes. the game reads the count without looking at the result (the sun's glare, 0x0D5B6A), so it gets 0: no
// glare, rather than one from a count left on the stack
#if HAS_D3DDevice_BeginVisibilityTest
HLE_STDCALL(D3DDevice_BeginVisibilityTest, 0) { return 0; }
#endif
#if HAS_D3DDevice_EndVisibilityTest
HLE_STDCALL(D3DDevice_EndVisibilityTest, 1) { return 0; }
#endif
#if HAS_D3DDevice_GetVisibilityTestResult
HLE_STDCALL(D3DDevice_GetVisibilityTestResult, 3) {
    if (a[1]) W32(a[1], 0);
    if (a[2]) {
        W32(a[2], 0);
        W32(a[2] + 4, 0);
    }
    return 0;
}
#endif
HLE_STDCALL(D3D_SetFence, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return g_backend ? g_backend->Fence() : 0;
}
HLE_STDCALL(D3D_KickOffAndWaitForIdle, 0) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_backend) g_backend->Flush();
    return 0;
}
HLE_FASTCALL(CDevice_KickOff, 0) { return 0; }

HLE_STDCALL(D3DDevice_MakeSpace, 0) {
    LOG_FIRST(16, "d3d: MakeSpace from %08X, some caller still pushes hardware commands", R32(ctx.esp));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return ScratchPush();
}
HLE_STDCALL(D3D_MakeRequestedSpace, 2) {
    LOG_FIRST(16, "d3d: MakeRequestedSpace from %08X", R32(ctx.esp));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return ScratchPush();
}

HLE_STDCALL(D3DDevice_BlockUntilVerticalBlank, 0) {
    // the next real blank when the pacer's beat drives them (was a flat 16 ms sleep, which drifts against it)
    if (game::BeatLive()) {
        uint64_t seen = game::Beat().count.load(std::memory_order_relaxed);
        game::BeatWait(seen, std::chrono::steady_clock::now() + std::chrono::milliseconds(21));
    } else {
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    return 0;
}
HLE_STDCALL(D3DDevice_SetFlickerFilter, 1) { return 0; }
HLE_STDCALL(D3DDevice_SetSoftDisplayFilter, 1) { return 0; }
HLE_STDCALL(D3DDevice_EnableOverlay, 1) { return 0; }
// the front buffer, read back at the guest size, is kept for the next instance after a quick reboot, which may
// fade from it at its first frames
HLE_STDCALL(D3DDevice_PersistDisplay, 0) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t front = g_buffers[0];
    uint32_t size = R32(front + kContainerSize);
    uint32_t pitch = ((size >> 24 & 0xFF) + 1) * 64;
    uint32_t height = (size >> 12 & 0xFFF) + 1;
    uint32_t bytes = pitch * height;
    uint32_t data = mem::VirtualFromPhysical(R32(front + kResData));
    if (g_backend) g_backend->Sync(data, bytes);
    uint32_t common = R32(front + kResCommon);
    kernel::SavePersistedDisplay(common, R32(front + kContainerFormat), size, HostPtr(data), bytes);
    LOGI("d3d: PersistDisplay, %u bytes", bytes);
    return 0;
}
HLE_STDCALL(D3DDevice_FlushVertexCache, 0) { return 0; }

namespace {
constexpr uint32_t kGammaRampBytes = 3 * 256;  // D3DGAMMARAMP: red, green, blue
}  // namespace

HLE_STDCALL(D3DDevice_SetGammaRamp, 2) {
    uint8_t ramp[kGammaRampBytes];
    std::memcpy(ramp, HostPtr(a[1]), kGammaRampBytes);
    if (g_backend) g_backend->SetGamma(ramp);
    return 0;
}

// targets and presentation

HLE_STDCALL(D3DDevice_SetRenderTarget, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t rt = a[0] ? a[0] : Dev(kDevRenderTarget);
    uint32_t zs = a[1];
    AddRef(ctx, rt);
    uint32_t old_rt = Dev(kDevRenderTarget);
    uint32_t old_zs = Dev(kDevDepth);
    SetDev(kDevRenderTarget, rt);
    SetDev(kDevDepth, zs);
    AddRef(ctx, zs);
    Release(ctx, old_rt);
    Release(ctx, old_zs);
    g_state.rt = SurfaceOf(rt);
    g_state.zs = SurfaceOf(zs);
    TRACE("set render target %08X data %08X size %08X fmt %08X, depth %08X", rt, g_state.rt.data, g_state.rt.size,
          g_state.rt.format, g_state.zs.data);
    // SetRenderTarget resets the viewport and the scissors to the whole target, as the library's does: a scissor set
    // for a small target would still clip what is drawn after the switch back to the back buffer
    uint32_t w;
    uint32_t h;
    gpu::SurfaceSize(g_state.rt, w, h);
    g_state.viewport = {0, 0, w, h, 0.0f, 1.0f};
    if (g_state.scissor_count) TRACE("scissors %u reset by SetRenderTarget", g_state.scissor_count);
    g_state.scissor_count = 0;
    UpdateViewportConstants();
    return 0;
}

HLE_STDCALL(D3DDevice_GetBackBuffer2, 1) {
    int32_t i = int32_t(a[0]);
    // -1 the front buffer, 0 and up the back buffers
    uint32_t back = std::min<uint32_t>(uint32_t(i) + 1, g_buffer_count - 1);
    uint32_t s = i < 0 ? g_buffers[0] : g_buffers[back];
    W32(s, R32(s) + 1);
    return s;
}

HLE_STDCALL(D3DDevice_GetRenderTarget2, 0) {
    uint32_t s = Dev(kDevRenderTarget);
    if (s) W32(s, R32(s) + 1);
    return s;
}

HLE_STDCALL(D3DDevice_GetDepthStencilSurface2, 0) {
    uint32_t s = Dev(kDevDepth);
    if (s) W32(s, R32(s) + 1);
    return s;
}

namespace {
std::atomic<uint32_t> g_presents{0};
uint64_t g_backend_presents = 0;

constexpr bool kGammaKnown = XDK_CDevice_GammaPending != xdk::kUnknown && XDK_CDevice_GammaRamps != xdk::kUnknown;

// the ramp an inlined SetGammaRamp left for the vertical blank that shows this swap
void ApplyPendingGamma() {
    if (!g_backend || !kGammaKnown) return;
    uint32_t i = Dev(kDevSwapCount) & 1;
    uint32_t pending = XDK_CDevice_GammaPending + i * 4;
    if (Dev(pending) != 1) return;
    SetDev(pending, 0);
    const void* ramp = HostPtr(kDevice + XDK_CDevice_GammaRamps + i * kGammaRampBytes);
    g_backend->SetGamma(static_cast<const uint8_t*>(ramp));
}

// like the XDK, the surfaces stay put and their memory rotates: titles keep back buffer pointers and copy its data
void RotateBuffers() {
    uint32_t last = g_buffers[g_buffer_count - 1];
    uint32_t data = R32(last + kResData);
    uint32_t lock = R32(last + kResLock);
    for (uint32_t i = g_buffer_count - 1; i > 0; i--) {
        W32(g_buffers[i] + kResData, R32(g_buffers[i - 1] + kResData));
        W32(g_buffers[i] + kResLock, R32(g_buffers[i - 1] + kResLock));
    }
    W32(g_buffers[0] + kResData, data);
    W32(g_buffers[0] + kResLock, lock);
}

// perf diagnostic: once a second, where the frames' time went, per frame. The title's own time is what is left of its
// frame after waiting on the render thread, the GPU and the cap
using PerfClock = std::chrono::steady_clock;
double Ms(uint64_t ns, uint64_t frames) { return frames ? double(ns) / 1e6 / double(frames) : 0; }
uint64_t Take(std::atomic<uint64_t>& v) { return v.exchange(0); }

struct SwapPerf {
    PerfClock::time_point start = PerfClock::now(), last = start;
    uint64_t frames = 0, worst_ns = 0, slow = 0, gpu_wait_ns = 0, pace_ns = 0;
};
SwapPerf g_swap_perf;

// ---- PERFORMANCE LOG, in detail: the frames' spread, each stutter with its likely cause, each thread's CPU time, the
// cores' clocks, memory and the system's thermal word. A line "perf2:" a second (key=value, for reading by a script),
// a line "perf: spike" for each frame much longer than the cap asks (at most 5 a second), and a "perf: window" every 30 s

uint64_t Sat(uint64_t a, uint64_t b) { return a > b ? a - b : 0; }

// the render thread's counters as one frame leaves them; the frame's share is the change since the last swap
struct FrameSnap {
    uint64_t render = 0, shader = 0, shaders = 0, pipe = 0, pipes = 0, tex = 0, texes = 0, stall = 0, stalls = 0, gpu = 0,
             wait = 0, draws = 0;
};

FrameSnap ReadSnap() {
    gpu::PerfCounters& c = gpu::g_perf;
    FrameSnap s;
    s.render = c.render_ns;
    s.shader = c.shader_ns;
    s.shaders = c.shaders;
    s.pipe = c.pipe_ns;
    s.pipes = c.pipes;
    s.tex = c.tex_ns;
    s.texes = c.texes;
    s.stall = c.stall_ns;
    s.stalls = c.stalls;
    s.gpu = c.gpu_ns;
    s.wait = gpu::g_perf_wait_ns;
    s.draws = c.draws;
    return s;
}

constexpr double kEdgesMs[] = {8.5, 17.5, 25, 34, 50, 100};  // the window's frame time buckets, the last is above 100
enum Cause { kCauseGpu, kCauseCompile, kCauseTexture, kCauseStall, kCauseRender, kCauseTitle, kCauses };
const char* const kCauseName[kCauses] = {"gpu bound", "shader/pipeline compile", "texture upload",
                                         "render thread stalled on the gpu", "render thread slow",
                                         "title thread cpu or unknown"};

struct PerfDetail {
    std::vector<uint32_t> second_us, window_us;  // frame times in microseconds, this second's and this window's
    FrameSnap prev;
    uint64_t buckets[7] = {};
    uint64_t causes[kCauses] = {};
    uint64_t second_spikes = 0, window_spikes = 0, spike_lines = 0;  // frames over the limit, per second and per window; lines logged
    uint64_t title_cpu_prev = 0, render_cpu_prev = 0, evicted_prev = 0;
    uint64_t window_frames = 0;
    double window_s = 0, total_s = 0;
    float max_cpu_t = -1, max_gpu_t = -1, max_bat_t = -1;
    int min_big_mhz = INT_MAX, big_max_mhz = 0;
};
PerfDetail g_detail;

// what the once-a-second read of the system gave (SamplePerfDetail), before g_lock is taken: files and JNI
struct DetailSample {
    PerfClock::time_point at = PerfClock::now();
    int cores = 0, cur_mhz[16], max_mhz[16];
    uint64_t rss_mb = 0, swap_mb = 0, avail_mb = 0;
    int thermal_status = -1, thermal_headroom = -1;
    std::string threads;
};
DetailSample g_sample;

void SamplePerfDetail() {
    DetailSample& s = g_sample;
    auto now = PerfClock::now();
    double wall = std::chrono::duration<double>(now - s.at).count();
    s.at = now;
    s.cores = host::CpuFreqs(s.cur_mhz, s.max_mhz);
    host::ProcessMemory(s.rss_mb, s.swap_mb, s.avail_mb);
    s.threads = host::TopThreads(wall, 5);
    host::ThermalState(s.thermal_status, s.thermal_headroom);
}

// every frame: the spread's tally, and a frame far over what the cap asks, logged with the counters' change since the
// last swap. The render thread works a frame behind the title, so the likely cause is a guess from that change
void PerfFrameDetail(uint64_t frame_ns, uint64_t gpu_wait_ns, uint64_t pace_ns) {
    PerfDetail& d = g_detail;
    uint32_t us = uint32_t(std::min<uint64_t>(frame_ns / 1000, 0xFFFFFFFFu));
    d.second_us.push_back(us);
    if (d.window_us.size() < 20000) d.window_us.push_back(us);
    double ms = double(frame_ns) / 1e6;
    size_t b = 0;
    while (b < 6 && ms > kEdgesMs[b]) b++;
    d.buckets[b]++;

    FrameSnap cur = ReadSnap(), diff;
    diff.render = Sat(cur.render, d.prev.render);
    diff.shader = Sat(cur.shader, d.prev.shader);
    diff.shaders = Sat(cur.shaders, d.prev.shaders);
    diff.pipe = Sat(cur.pipe, d.prev.pipe);
    diff.pipes = Sat(cur.pipes, d.prev.pipes);
    diff.tex = Sat(cur.tex, d.prev.tex);
    diff.texes = Sat(cur.texes, d.prev.texes);
    diff.stall = Sat(cur.stall, d.prev.stall);
    diff.stalls = Sat(cur.stalls, d.prev.stalls);
    diff.gpu = Sat(cur.gpu, d.prev.gpu);
    diff.wait = Sat(cur.wait, d.prev.wait);
    diff.draws = Sat(cur.draws, d.prev.draws);
    d.prev = cur;

    uint32_t cap = app::Get().fps_cap;
    double interval_ms = cap ? 1000.0 / double(cap) : 16.7;
    if (ms <= std::max(25.0, interval_ms * 1.6)) return;
    d.second_spikes++;
    d.window_spikes++;
    double f = double(frame_ns);
    Cause cause = kCauseTitle;
    if (double(diff.shader + diff.pipe) >= 0.25 * f) cause = kCauseCompile;
    else if (double(diff.tex) >= 0.25 * f) cause = kCauseTexture;
    else if (double(diff.stall) >= 0.25 * f) cause = kCauseStall;
    else if (double(gpu_wait_ns) >= 0.35 * f) cause = kCauseGpu;
    else if (double(diff.wait) >= 0.35 * f) cause = kCauseRender;
    d.causes[cause]++;
    if (d.spike_lines >= 5) return;
    d.spike_lines++;
    LOGR("perf: spike %.1f ms (cap asks %.1f) | likely %s | gpu wait %.1f, pace %.1f, waits render %.1f | "
         "shaders %llu %.1f, pipelines %llu %.1f, textures %llu %.1f, stalls %llu %.1f | render busy %.1f, gpu %.1f | "
         "%llu draws | title core %d",
         ms, interval_ms, kCauseName[cause], double(gpu_wait_ns) / 1e6, double(pace_ns) / 1e6, double(diff.wait) / 1e6,
         (unsigned long long)diff.shaders, double(diff.shader) / 1e6, (unsigned long long)diff.pipes,
         double(diff.pipe) / 1e6, (unsigned long long)diff.texes, double(diff.tex) / 1e6,
         (unsigned long long)diff.stalls, double(diff.stall) / 1e6, double(diff.render) / 1e6, double(diff.gpu) / 1e6,
         (unsigned long long)diff.draws, sched_getcpu());
}

std::string JoinInts(const int* v, int n) {
    std::string out;
    for (int i = 0; i < n; i++) {
        if (i) out += ',';
        out += std::to_string(v[i]);
    }
    return out;
}

// a quantile of sorted microseconds, in ms
double Quantile(const std::vector<uint32_t>& sorted, double q) {
    if (sorted.empty()) return 0;
    size_t k = std::min(sorted.size() - 1, size_t(q * double(sorted.size())));
    return double(sorted[k]) / 1000.0;
}

// once a second, after the "perf:" line; and the 30 s window when it is full
void LogPerfDetail(uint64_t frames, uint64_t total_ns) {
    PerfDetail& d = g_detail;
    DetailSample& s = g_sample;
    double secs = double(total_ns) / 1e9;
    d.total_s += secs;
    std::vector<uint32_t>& v = d.second_us;
    std::sort(v.begin(), v.end());
    double mean = 0, var = 0;
    for (uint32_t x : v) mean += double(x) / 1000.0;
    if (!v.empty()) mean /= double(v.size());
    for (uint32_t x : v) var += (double(x) / 1000.0 - mean) * (double(x) / 1000.0 - mean);
    double sd = v.size() > 1 ? std::sqrt(var / double(v.size() - 1)) : 0;

    // the CPU time of the title thread (this one) and of the render thread, as a share of one core over the second
    uint64_t title_cpu = gpu::ThreadCpuNs(), render_cpu = gpu::g_perf.render_cpu_ns;
    double title_pct = total_ns ? 100.0 * double(Sat(title_cpu, d.title_cpu_prev)) / double(total_ns) : 0;
    double render_pct = total_ns ? 100.0 * double(Sat(render_cpu, d.render_cpu_prev)) / double(total_ns) : 0;
    d.title_cpu_prev = title_cpu;
    d.render_cpu_prev = render_cpu;
    uint64_t evicted = gpu::g_perf.tex_evicted, evicted_now = Sat(evicted, d.evicted_prev);
    d.evicted_prev = evicted;

    std::string mhz = JoinInts(s.cur_mhz, s.cores), max_mhz = JoinInts(s.max_mhz, s.cores);
    std::string threads = "threads=" + s.threads;
    LOGR("perf2: t=%.0f frames=%llu ft_ms[p50=%.2f p95=%.2f p99=%.2f max=%.2f sd=%.2f] spikes=%llu "
         "cpu%%[title=%.0f render=%.0f] core[title=%d render=%d] mhz=%s max_mhz=%s "
         "mem_mb[rss=%llu swap=%llu avail=%llu] tex[cache_mb=%.0f n=%llu budget_mb=%llu evicted=%llu] "
         "thermal[status=%d headroom=%d] %s",
         d.total_s, (unsigned long long)frames, Quantile(v, 0.5), Quantile(v, 0.95), Quantile(v, 0.99),
         v.empty() ? 0.0 : double(v.back()) / 1000.0, sd, (unsigned long long)d.second_spikes, title_pct,
         render_pct, sched_getcpu(), gpu::g_perf.render_core.load(), mhz.c_str(), max_mhz.c_str(),
         (unsigned long long)s.rss_mb, (unsigned long long)s.swap_mb, (unsigned long long)s.avail_mb,
         double(gpu::g_perf.tex_cache_bytes) / 1048576.0, (unsigned long long)gpu::g_perf.tex_cache_count,
         (unsigned long long)gpu::g_perf.tex_budget_mb, (unsigned long long)evicted_now, s.thermal_status,
         s.thermal_headroom, threads.c_str());
    v.clear();
    d.second_spikes = 0;
    d.spike_lines = 0;
    d.prev = FrameSnap{};  // the counters were just cleared

    // the window
    d.window_s += secs;
    d.window_frames += frames;
    d.max_cpu_t = std::max(d.max_cpu_t, host::CpuTemp());
    d.max_gpu_t = std::max(d.max_gpu_t, host::GpuTemp());
    d.max_bat_t = std::max(d.max_bat_t, host::BatteryTemp());
    int big = -1;  // the core with the highest clock ceiling: where throttling shows first
    for (int i = 0; i < s.cores; i++)
        if (s.max_mhz[i] > 0 && (big < 0 || s.max_mhz[i] > s.max_mhz[big])) big = i;
    if (big >= 0 && s.cur_mhz[big] > 0) {
        d.min_big_mhz = std::min(d.min_big_mhz, s.cur_mhz[big]);
        d.big_max_mhz = s.max_mhz[big];
    }
    if (d.window_s < 30.0) return;
    std::vector<uint32_t>& w = d.window_us;
    std::sort(w.begin(), w.end());
    double p99 = Quantile(w, 0.99), p999 = Quantile(w, 0.999);
    LOGR("perf: window %.0f s | %.1f fps avg, 1%% low %.1f, 0.1%% low %.1f | frame ms p50 %.1f p95 %.1f p99 %.1f "
         "p99.9 %.1f max %.1f | frames <=8.5 ms %llu, <=17.5 %llu, <=25 %llu, <=34 %llu, <=50 %llu, <=100 %llu, over "
         "%llu | spikes %llu (gpu %llu, compile %llu, texture %llu, stall %llu, render %llu, title cpu/other %llu) | "
         "max temp cpu %.0f gpu %.0f bat %.1f | fastest core's lowest clock %d of %d MHz",
         d.window_s, double(d.window_frames) / d.window_s, p99 > 0 ? 1000.0 / p99 : 0.0, p999 > 0 ? 1000.0 / p999 : 0.0,
         Quantile(w, 0.5), Quantile(w, 0.95), p99, p999, w.empty() ? 0.0 : double(w.back()) / 1000.0,
         (unsigned long long)d.buckets[0], (unsigned long long)d.buckets[1], (unsigned long long)d.buckets[2],
         (unsigned long long)d.buckets[3], (unsigned long long)d.buckets[4], (unsigned long long)d.buckets[5],
         (unsigned long long)d.buckets[6], (unsigned long long)d.window_spikes, (unsigned long long)d.causes[kCauseGpu],
         (unsigned long long)d.causes[kCauseCompile], (unsigned long long)d.causes[kCauseTexture],
         (unsigned long long)d.causes[kCauseStall], (unsigned long long)d.causes[kCauseRender],
         (unsigned long long)d.causes[kCauseTitle], d.max_cpu_t, d.max_gpu_t, d.max_bat_t,
         d.min_big_mhz == INT_MAX ? -1 : d.min_big_mhz, d.big_max_mhz);
    w.clear();
    std::fill(std::begin(d.buckets), std::end(d.buckets), 0);
    std::fill(std::begin(d.causes), std::end(d.causes), 0);
    d.window_spikes = 0;
    d.window_s = 0;
    d.window_frames = 0;
    d.max_cpu_t = d.max_gpu_t = d.max_bat_t = -1;
    d.min_big_mhz = INT_MAX;
}

// PERFORMANCE LOG (settings) turned on mid-run: the counters have been adding up since the start, so they and the
// second's tally start over, and the settings the numbers belong to go in the log
bool g_perf_armed = false;

void ArmPerf() {
    Take(gpu::g_perf_wait_ns);
    Take(gpu::g_perf_capture_ns);
    for (auto& k : gpu::g_perf_wait_kind_ns) Take(k);
    gpu::PerfCounters& c = gpu::g_perf;
    for (std::atomic<uint64_t>* v : {&c.render_ns, &c.shader_ns, &c.shaders, &c.pipe_ns, &c.pipes, &c.tex_ns, &c.tex_bytes,
                                     &c.texes, &c.stall_ns, &c.stalls, &c.frame_wait_ns, &c.acquire_ns, &c.gpu_ns,
                                     &c.draws, &c.submits, &c.passes, &c.pass_px})
        Take(*v);
    g_swap_perf = SwapPerf{};
    // the detail's own state starts here too, and the threads' baseline for their CPU shares
    g_detail = PerfDetail{};
    g_detail.title_cpu_prev = gpu::ThreadCpuNs();
    g_detail.render_cpu_prev = gpu::g_perf.render_cpu_ns;
    g_detail.evicted_prev = gpu::g_perf.tex_evicted;
    g_sample = DetailSample{};
    host::TopThreads(1.0, 0);
    int cur[16], max[16];
    int cores = host::CpuFreqs(cur, max);
    LOGR("perf: log on | %d cores, highest clocks MHz %s (-1: the device does not let the app read them)", cores,
         JoinInts(max, cores).c_str());
    LOGR("perf: lines | \"perf:\" a second (where the time goes, load, temperatures) | \"perf2:\" a second (frame time "
         "spread, CPU share of the title and render threads and their cores, clocks, memory, texture cache, system "
         "thermal status and headroom, busiest threads name(tid):%%of one core@core) | \"perf: spike\" a frame far "
         "over the cap, with its likely cause | \"perf: window\" every 30 s | \"perf: settings\" when one changes");
}

// the settings that decide how heavy a frame is (the resolution shows as Mpx in the perf line), logged on start and
// when one changes, so a log read later tells which setting a stretch of it ran with
void LogPerfSettings() {
    const game::Options& o = game::Opt();
    const app::Settings& s = app::Get();
    char now[192];
    std::snprintf(now, sizeof(now),
                  "quality %u, color style %u, aspect %u, bloom %d, shadows %d, fps cap %u, vsync %d",
                  unsigned(o.graphics_quality), unsigned(o.color_style), unsigned(o.aspect_ratio),
                  int(game::BloomOn()), int(game::ShadowsOn()), unsigned(s.fps_cap), int(s.vsync));
    static std::string last;
    if (last == now) return;
    last = now;
    LOGR("perf: settings %s", now);
}

void LogPerf(uint64_t gpu_wait_ns, uint64_t pace_ns) {
    SwapPerf& p = g_swap_perf;
    auto now = PerfClock::now();
    uint64_t frame_ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(now - p.last).count());
    p.last = now;
    p.frames++;
    p.worst_ns = std::max(p.worst_ns, frame_ns);
    if (frame_ns > 17'500'000) p.slow++;
    p.gpu_wait_ns += gpu_wait_ns;
    p.pace_ns += pace_ns;
    PerfFrameDetail(frame_ns, gpu_wait_ns, pace_ns);
    uint64_t total_ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(now - p.start).count());
    if (total_ns < 1'000'000'000) return;
    uint64_t n = p.frames;
    uint64_t wait = Take(gpu::g_perf_wait_ns), capture = Take(gpu::g_perf_capture_ns);
    uint64_t kinds[6];
    for (size_t i = 0; i < 6; i++) kinds[i] = Take(gpu::g_perf_wait_kind_ns[i]);
    gpu::PerfCounters& c = gpu::g_perf;
    uint64_t render = Take(c.render_ns), shader = Take(c.shader_ns), shaders = Take(c.shaders);
    uint64_t pipe = Take(c.pipe_ns), pipes = Take(c.pipes), tex = Take(c.tex_ns), tex_bytes = Take(c.tex_bytes);
    uint64_t texes = Take(c.texes), stall = Take(c.stall_ns), stalls = Take(c.stalls), fwait = Take(c.frame_wait_ns);
    uint64_t acquire = Take(c.acquire_ns), gpu_ns = Take(c.gpu_ns), draws = Take(c.draws), submits = Take(c.submits);
    uint64_t passes = Take(c.passes), pass_px = Take(c.pass_px);
    uint64_t busy = total_ns - std::min(total_ns, wait + p.gpu_wait_ns + p.pace_ns);
    LOGR("perf: %.1f fps, worst %.1f ms, %llu over 17.5 | title %.2f (record %.2f) waits render %.2f "
         "(frame %.2f read-back %.2f resource %.2f fence %.2f flush %.2f) gpu %.2f cap %.2f | render %.2f: "
         "shaders %llu %.2f, pipelines %llu %.2f, textures %llu %.2f (%.0f KB), stalls %llu %.2f, frame wait %.2f, "
         "acquire %.2f | gpu %.2f | %.0f draws, %.1f submits, %.1f renderings (%.1f Mpx) | "
         "load cpu %.0f%% gpu %.0f%% | temp cpu %.0f gpu %.0f bat %.1f",
         double(n) * 1e9 / double(total_ns), double(p.worst_ns) / 1e6, (unsigned long long)p.slow, Ms(busy, n),
         Ms(capture, n), Ms(wait, n), Ms(kinds[5], n), Ms(kinds[0], n), Ms(kinds[1], n), Ms(kinds[2], n),
         Ms(kinds[3], n), Ms(p.gpu_wait_ns, n), Ms(p.pace_ns, n), Ms(render, n), (unsigned long long)shaders,
         Ms(shader, n), (unsigned long long)pipes, Ms(pipe, n), (unsigned long long)texes, Ms(tex, n),
         double(tex_bytes) / 1024.0 / double(n), (unsigned long long)stalls, Ms(stall, n), Ms(fwait, n),
         Ms(acquire, n), Ms(gpu_ns, n), double(draws) / double(n), double(submits) / double(n),
         double(passes) / double(n), double(pass_px) / 1e6 / double(n), host::CpuLoad(), host::GpuLoad(),
         host::CpuTemp(), host::GpuTemp(), host::BatteryTemp());
    LogPerfDetail(n, total_ns);
    p = SwapPerf{};
    p.start = p.last = now;
}
}  // namespace

// the frames presented so far, for the host's hang report (native/main.cpp)
uint32_t D3dPresents() { return g_presents.load(std::memory_order_relaxed); }

HLE_STDCALL(D3DDevice_Swap, 1) {
    game::WaitWhileUnfocused();
    app::SplashFirstFrame();
    // handed over from the previous instance: the window opens on the second frame, the first picture with
    // anything drawn over it right after
    if (app::HandingOver() && g_presents >= 2) {
        {
            std::lock_guard<std::recursive_mutex> lock(g_lock);
            if (g_backend) g_backend->Flush();
        }
        app::FinishHandover();
    }
    // not held while it waits for the GPU or paces: other threads' D3D calls (textures a loader makes) stalled behind it
    std::unique_lock<std::recursive_mutex> lock(g_lock);
    // what the title thread did since the last swap ended, for Android's performance hint (cpu.h)
    static PerfClock::time_point frame_start = PerfClock::now();
    // 0.2.2: yang dilaporkan adalah thread yang paling lama, title atau render. Dulu hanya title, sehingga sistem
    // mengira frame ringan dan menurunkan clock padahal thread render lebih berat.
    static uint64_t render_seen = 0;
    const uint64_t render_total = gpu::g_perf.render_work_total_ns.load(std::memory_order_relaxed);
    const int64_t render_work = int64_t(render_total - render_seen);
    render_seen = render_total;
    const int64_t title_work = std::chrono::duration_cast<std::chrono::nanoseconds>(PerfClock::now() - frame_start).count();
    cpu::ReportFrame(std::max<int64_t>(title_work, render_work));
    g_presents++;
    game::WidenAspect();
    game::ApplyCheats();
    game::ResetCarFrame(ctx);
    game::DragShiftFrame(ctx);
    game::ModCarsFrame(ctx);
    game::MusicFrame(ctx);
    game::CaptureFont();
    game::FeFrame();
    game::OptionsBindingFrame(ctx);
    LogTargets(g_presents);
    if (g_trace) LOGI("trace: swap");
    // diagnosa layar hitam: 2 frame tiap 60 frame selama 1500 frame pertama (splash dan film), lalu seperti biasa
    g_trace = logx::Verbose() && (g_force_trace > 0 || (g_presents < 1500 ? g_presents % 60 < 2 : g_presents % 600 < 4));
    if (g_force_trace) g_force_trace--;
    if (logx::Verbose() && g_presents % 120 == 0 && !g_walked.empty()) {
        std::string methods;
        for (auto& [m, n] : g_walked) methods += " " + std::to_string(n) + "x" + std::to_string(m);
        LOGI("frame %u: pushed methods (dwords x method, decimal):%s", uint32_t(g_presents), methods.c_str());
        g_walked.clear();
    }
    // the kept display is shown until the title presents its own
    kernel::SetSavedDataAddress(0);
    ApplyPendingGamma();
    uint64_t gpu_wait_ns = 0;
    bool wait_gpu = false;
    uint64_t wait_n = 0;
    if (g_backend) {
        g_backend->Present(SurfaceOf(g_buffers[1]));
        // the title records one frame while the GPU draws the one before it: a GPU bound frame rate then paces the
        // game like a frame rate cap, and the frame times the game measures match the frames shown
        wait_gpu = g_backend_presents != 0;
        wait_n = g_backend_presents - 1;
        g_backend_presents++;
    }
    lock.unlock();
    if (wait_gpu) {
        auto t = PerfClock::now();
        gpu::WaitGpuFrame(wait_n);
        gpu_wait_ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(PerfClock::now() - t).count());
    }
    // 0.2.2: dibaca SEBELUM PaceFrame, supaya biayanya masuk waktu tunggu dan tidak memanjangkan satu frame tiap detik
    // the load and temperatures the perf line carries, read before g_lock is taken (once a second, files and JNI)
    const bool perf = diag::Perf();
    if (perf) {
        host::SamplePerf();
        // the second's reads for perf2 (clocks, memory, threads, thermal status), taken when its line is due
        if (g_perf_armed && PerfClock::now() - g_swap_perf.start >= std::chrono::seconds(1)) SamplePerfDetail();
    }
    auto paced = PerfClock::now();
    app::PaceFrame();
    uint64_t pace_ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(PerfClock::now() - paced).count());
    lock.lock();
    if (perf) {
        if (!g_perf_armed) {
            g_perf_armed = true;
            ArmPerf();
        }
        LogPerfSettings();
        LogPerf(gpu_wait_ns, pace_ns);
    } else {
        g_perf_armed = false;
    }
    frame_start = PerfClock::now();
    RotateBuffers();
    g_state.rt = SurfaceOf(Dev(kDevRenderTarget));
    uint32_t n = Dev(kDevSwapCount) + 1;
    SetDev(kDevSwapCount, n);
    return n;
}

HLE_STDCALL(D3DDevice_Clear, 6) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    const uint8_t* rects = a[0] && a[1] ? static_cast<const uint8_t*>(HostPtr(a[1])) : nullptr;
    CountTarget(true);
    TRACE("clear %u rects flags %X color %08X rt %08X zs %08X vp %u %u %u %u rect0 %d %d %d %d", a[0], a[2], a[3],
          g_state.rt.data, g_state.zs.data, g_state.viewport.x, g_state.viewport.y, g_state.viewport.w, g_state.viewport.h, rects ? int32_t(R32(a[1])) : -1, rects ? int32_t(R32(a[1] + 4)) : -1,
          rects ? int32_t(R32(a[1] + 8)) : -1, rects ? int32_t(R32(a[1] + 12)) : -1);
    if (g_backend) g_backend->Clear(g_state, a[0], rects, a[2], a[3], ArgF(a, 4), a[5]);
    return 0;
}

HLE_STDCALL(D3DDevice_CopyRects, 5) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    TRACE("copy rects src %08X (%08X) count %u dst %08X (%08X)", a[0], R32(a[0] + 4), a[2], a[3], R32(a[3] + 4));
    if (g_backend) g_backend->Copy(SurfaceOf(a[0]), SurfaceOf(a[3]), a[2], a[1], a[4]);
    return 0;
}

HLE_STDCALL(D3DDevice_SetViewport, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t v = a[0];
    if (!v) {
        // the library's SetViewport(NULL) resets to the whole render target, as SetRenderTarget does
        uint32_t w;
        uint32_t h;
        gpu::SurfaceSize(g_state.rt, w, h);
        g_state.viewport = {0, 0, w, h, 0.0f, 1.0f};
    } else {
        g_state.viewport = {R32(v), R32(v + 4), R32(v + 8), R32(v + 12), GF(v + 16), GF(v + 20)};
    }
    g_state.scissor_count = 0;
    UpdateViewportConstants();
    return 0;
}

HLE_STDCALL(D3DDevice_SetScissors, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_state.scissor_count = std::min<uint32_t>(a[0], 8);
    for (uint32_t i = 0; i < g_state.scissor_count * 4; i++) g_state.scissors[i] = R32(a[2] + i * 4);
    return 0;
}

HLE_STDCALL(D3DDevice_SetScreenSpaceOffset, 2) {
    g_state.ss_offset_x = ArgF(a, 0);
    g_state.ss_offset_y = ArgF(a, 1);
    UpdateViewportConstants();
    return 0;
}

// render states

HLE_FASTCALL(D3DDevice_SetRenderState_Simple, 0) {
    uint32_t method = a[0] & 0x1FFC;
    uint32_t value = a[1];
    g_state.simple[method >> 2] = value;
    return 0;
}

HLE_STDCALL(D3DDevice_SetRenderStateNotInline, 2) {
    uint32_t rs = a[0];
    uint32_t v = a[1];
    if (rs < gpu::kRsDeferredFirst) {
        uint32_t method = R32(kSimpleEncode + rs * 4) & 0x1FFC;
        g_state.simple[method >> 2] = v;
    } else if (rs < gpu::kRsMax) {
        SetComplex(rs, v);
    }
    return 0;
}

#define COMPLEX_STATE(name, rs)                       \
    HLE_STDCALL(D3DDevice_SetRenderState_##name, 1) { \
        SetComplex(rs, a[0]);                         \
        return 0;                                     \
    }
COMPLEX_STATE(PSTextureModes, gpu::kRsPsTextureModes)
COMPLEX_STATE(VertexBlend, gpu::kRsVertexBlend)
COMPLEX_STATE(FogColor, gpu::kRsFogColor)
COMPLEX_STATE(FillMode, gpu::kRsFillMode)
COMPLEX_STATE(BackFillMode, gpu::kRsBackFillMode)
COMPLEX_STATE(TwoSidedLighting, gpu::kRsTwoSidedLighting)
COMPLEX_STATE(NormalizeNormals, gpu::kRsNormalizeNormals)
COMPLEX_STATE(ZEnable, gpu::kRsZEnable)
COMPLEX_STATE(StencilEnable, gpu::kRsStencilEnable)
COMPLEX_STATE(StencilFail, gpu::kRsStencilFail)
COMPLEX_STATE(FrontFace, gpu::kRsFrontFace)
COMPLEX_STATE(CullMode, gpu::kRsCullMode)
COMPLEX_STATE(TextureFactor, gpu::kRsTextureFactor)
COMPLEX_STATE(LogicOp, gpu::kRsLogicOp)
COMPLEX_STATE(EdgeAntiAlias, gpu::kRsEdgeAntiAlias)
COMPLEX_STATE(MultiSampleAntiAlias, gpu::kRsMultiSampleAntiAlias)
COMPLEX_STATE(MultiSampleMask, gpu::kRsMultiSampleMask)
COMPLEX_STATE(MultiSampleMode, gpu::kRsMultiSampleMode)
COMPLEX_STATE(MultiSampleRenderTargetMode, gpu::kRsMultiSampleRenderTargetMode)
COMPLEX_STATE(ShadowFunc, gpu::kRsShadowFunc)
COMPLEX_STATE(LineWidth, gpu::kRsLineWidth)
COMPLEX_STATE(SampleAlpha, gpu::kRsSampleAlpha)
COMPLEX_STATE(Dxt1NoiseEnable, gpu::kRsDxt1NoiseEnable)
COMPLEX_STATE(YuvEnable, gpu::kRsYuvEnable)
COMPLEX_STATE(OcclusionCullEnable, gpu::kRsOcclusionCullEnable)
COMPLEX_STATE(StencilCullEnable, gpu::kRsStencilCullEnable)
COMPLEX_STATE(RopZCmpAlwaysRead, gpu::kRsRopZCmpAlwaysRead)
COMPLEX_STATE(RopZRead, gpu::kRsRopZRead)
COMPLEX_STATE(DoNotCullUncompressed, gpu::kRsDoNotCullUncompressed)

HLE_STDCALL(D3DDevice_SetTextureState_TexCoordIndex, 2) {
    g_state.tss[a[0] & 3][gpu::kTssTexCoordIndex] = a[1];
    W32(kTextureState + ((a[0] & 3) * kStageStates + gpu::kTssTexCoordIndex) * 4, a[1]);
    return 0;
}
HLE_STDCALL(D3DDevice_SetTextureState_BumpEnv, 3) {
    if (a[1] >= gpu::kTssBumpEnvMat00 && a[1] <= gpu::kTssBumpEnvLOffset) g_state.tss[a[0] & 3][a[1]] = a[2];
    return 0;
}
HLE_STDCALL(D3DDevice_SetTextureState_BorderColor, 2) {
    g_state.tss[a[0] & 3][gpu::kTssBorderColor] = a[1];
    return 0;
}
HLE_STDCALL(D3DDevice_SetTextureState_ColorKeyColor, 2) {
    g_state.tss[a[0] & 3][gpu::kTssColorKeyColor] = a[1];
    return 0;
}
HLE_STDCALL(D3DDevice_SetTextureStageStateNotInline, 3) {
    uint32_t stage = a[0] & 3;
    uint32_t type = a[1];
    uint32_t v = a[2];
    if (type < gpu::kTssCount) {
        g_state.tss[stage][type] = v;
        W32(kTextureState + (stage * kStageStates + type) * 4, v);
    }
    return 0;
}

namespace {
// the XDK's transform types: view 0, projection 1, texture 2 to 5, world 6 to 9; the renderer keeps Direct3D 8's
// numbers (view 2, projection 3, texture 16, world 256)
uint32_t D3D8TransformType(uint32_t t) {
    if (t < 2) return t + 2;
    if (t < 6) return t + 14;
    return t + 250;
}
}  // namespace

// the device copy is what GetTransform reads
HLE_STDCALL(D3DDevice_SetTransform, 2) {
    uint32_t t = a[0];
    if (t >= 10) return 0;
    std::memcpy(HostPtr(kDevice + kDevTransforms + t * 64), HostPtr(a[1]), 64);
    uint32_t pc = D3D8TransformType(t);
    std::memcpy(g_state.transforms[pc].data(), HostPtr(a[1]), 64);
    return 0;
}

HLE_STDCALL(D3DDevice_SetMaterial, 1) {
    std::memcpy(g_state.material.data(), HostPtr(a[0]), 17 * 4);
    return 0;
}

// the XDK keeps its own light lists, the renderer gets a copy
HLE_WRAP(D3DDevice_SetLight, 2) {
    uint32_t i = a[0];
    uint32_t l = a[1];
    if (i < 8 && l) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        std::memcpy(g_state.lights[i].data(), HostPtr(l), 26 * 4);
    }
}
HLE_WRAP(D3DDevice_LightEnable, 2) {
    uint32_t i = a[0];
    uint32_t on = a[1];
    if (i < 8) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_state.light_enable = on ? g_state.light_enable | 1u << i : g_state.light_enable & ~(1u << i);
    }
}

// resources in use

HLE_STDCALL(D3DDevice_SetTexture, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t stage = a[0] & 3;
    uint32_t tex = a[1];
    uint32_t old = Dev(kDevTextures + stage * 4);
    // bound again: the AddRef and Release would cancel out
    bool same = tex == old;
    if (!same) AddRef(ctx, tex);
    SetDev(kDevTextures + stage * 4, tex);
    if (!same) Release(ctx, old);
    g_state.textures[stage] = tex;
    W32(kDirtyFlags, R32(kDirtyFlags) | XDK_DirtyFlags_Texture);
    return 0;
}

// SetPalette(stage, palette): the colours a P8 texture of the stage looks up
HLE_STDCALL(D3DDevice_SetPalette, 2) {
    XDK_REQUIRE("d3d", XDK_KEY(CDevice_Palettes));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t stage = a[0] & 3;
    uint32_t pal = a[1];
    uint32_t old = Dev(kDevPalettes + stage * 4);
    AddRef(ctx, pal);
    SetDev(kDevPalettes + stage * 4, pal);
    Release(ctx, old);
    g_state.palettes[stage] = pal;
    return 0;
}

// SwitchTexture(method, data, format), fastcall: a swizzled texture of the bound one's shape replaces it. It is
// bound through a header of the stage's own holding the bound texture's fields with the new data and format.
HLE_FASTCALL(D3DDevice_SwitchTexture, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    static uint32_t headers[4];
    // texture methods from 0x1B00, 0x40 per stage
    uint32_t stage = (((a[0] & 0x1FFC) - 0x1B00) >> 6) & 3;
    uint32_t cur = g_state.textures[stage];
    uint32_t& h = headers[stage];
    if (!h) h = mem::AllocSystem(kHeaderBytes);
    if (cur && cur != h) std::memcpy(HostPtr(h), HostPtr(cur), kHeaderBytes);
    W32(h + kResData, a[1]);
    W32(h + kContainerFormat, a[2]);
    g_state.textures[stage] = h;
    return 0;
}

HLE_STDCALL(D3DDevice_SetStreamSource, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t n = a[0] & 15;
    uint32_t vb = a[1];
    uint32_t stride = a[2];
    uint32_t stream = kStreams + n * kStreamSize;
    uint32_t old = R32(stream + XDK_Stream_Buffer);
    bool same = vb == old;
    if (!same) AddRef(ctx, vb);
    W32(stream + XDK_Stream_Stride, stride);
    W32(stream + XDK_Stream_Buffer, vb);
    if (!same) Release(ctx, old);
    g_state.streams[n] = {vb, stride};
    return 0;
}

HLE_STDCALL(D3DDevice_SetIndices, 2) {
    XDK_REQUIRE("d3d", XDK_DATA(D3D_IndexData));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t ib = a[0];
    uint32_t old = Dev(kDevIndexBuffer);
    bool same = ib == old;
    if (!same) AddRef(ctx, ib);
    W32(kIndexData, ib ? R32(ib + kResData) : 0);
    SetDev(kDevIndexBuffer, ib);
    SetDev(kDevBaseVertex, a[1]);
    if (!same) Release(ctx, old);
    g_state.index_buffer = ib;
    g_state.index_data = ib ? R32(ib + kResData) : 0;
    g_state.base_vertex = a[1];
    return 0;
}

// shaders

HLE_STDCALL(D3DDevice_CreateVertexShader, 4) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t decl = a[0];
    uint32_t func = a[1];
    uint32_t out = a[2];
    auto vs = std::make_shared<gpu::VertexShader>();
    if (decl) {
        for (uint32_t i = 0; i < 1024; i++) {
            uint32_t t = R32(decl + i * 4);
            vs->decl.push_back(t);
            if (t == 0xFFFFFFFF) break;
        }
    }
    if (func) {
        uint32_t hdr = R32(func);
        vs->program_type = hdr & 0xFFFF;
        uint32_t n = hdr >> 16;
        for (uint32_t i = 0; i < n * 4; i++) vs->program.push_back(R32(func + 4 + i * 4));
    }
    gpu::ParseDeclaration(*vs);
    uint32_t rec = mem::AllocSystem(16, 16);
    vs->handle = rec | 1;
    g_vs[vs->handle] = vs;
    W32(out, vs->handle);
    LOG_FIRST(64, "d3d: vertex shader %08X, %zu decl tokens, %zu instructions, type %X", vs->handle, vs->decl.size(),
              vs->program.size() / 4, vs->program_type);
    return 0;
}

HLE_STDCALL(D3DDevice_DeleteVertexShader, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    auto it = g_vs.find(a[0]);
    if (it != g_vs.end()) {
        mem::FreeSystem(a[0] & ~1u);
        g_vs.erase(it);
    }
    return 0;
}

HLE_STDCALL(D3DDevice_SetVertexShader, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t h = a[0];
    g_state.vs_handle = h;
    g_state.vs = nullptr;
    if (h & 1) {
        auto it = g_vs.find(h);
        if (it != g_vs.end()) {
            g_state.vs = it->second;
            // constants declared with the shader load when it is selected
            for (auto& [reg, v] : it->second->constants) {
                if (reg < kVsConstants) g_state.vsc[reg] = v;
            }
        } else {
            LOG_FIRST(8, "d3d: SetVertexShader with unknown handle %08X", h);
        }
    }
    return 0;
}

HLE_FASTCALL(D3DDevice_SetVertexShaderConstant1Fast, 0) {
    uint32_t reg = a[0];
    if (reg < kVsConstants) std::memcpy(g_state.vsc[reg].data(), HostPtr(a[1]), 16);
    return 0;
}

HLE_FASTCALL(D3DDevice_SetVertexShaderConstant1, 0) {
    uint32_t reg = a[0];
    if (reg < kVsConstants) std::memcpy(g_state.vsc[reg].data(), HostPtr(a[1]), 16);
    return 0;
}

HLE_FASTCALL(D3DDevice_SetVertexShaderConstant4, 0) {
    uint32_t reg = a[0];
    uint32_t src = a[1];
    for (uint32_t i = 0; i < 4 && reg + i < kVsConstants; i++) {
        std::memcpy(g_state.vsc[reg + i].data(), HostPtr(src + i * 16), 16);
    }
    return 0;
}

HLE_FASTCALL(D3DDevice_SetVertexShaderConstantNotInlineFast, 1) {
    uint32_t reg = a[0];
    uint32_t src = a[1];
    uint32_t dwords = a[2];
    for (uint32_t i = 0; i < dwords / 4 && reg + i < kVsConstants; i++) {
        std::memcpy(g_state.vsc[reg + i].data(), HostPtr(src + i * 16), 16);
    }
    return 0;
}

// The NV2A's program memory: LoadVertexShaderProgram and LoadVertexShader fill its slots, SelectVertexShader runs
// the program from one of them with a shader's inputs. the game keeps its programs there and selects them with
// SelectVertexShaderDirect, whose record holds a D3DVERTEXATTRIBUTEFORMAT rather than a declaration.
namespace {
constexpr uint32_t kProgramSlots = 136;
constexpr uint32_t kRecordAttributeFormat = 0x14;  // SelectVertexShaderDirect (0x372F2F) copies the format there
std::array<std::array<uint32_t, 4>, kProgramSlots> g_program_slots{};
std::shared_ptr<gpu::VertexShader> g_select_inputs;  // the last selected inputs, kept by a select of handle 0
uint32_t g_select_handle = 0;
// the render thread tells shaders apart by pointer: one object per inputs and program, kept alive
std::map<std::pair<uint64_t, uint64_t>, std::shared_ptr<gpu::VertexShader>> g_selected;

uint64_t Fnv(const void* p, size_t n, uint64_t h = 0xCBF29CE484222325ull) {
    const uint8_t* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 0x100000001B3ull;
    return h;
}

// bytes of a D3DVSDT element: the kind in the low nibble, the count in the high
uint32_t ElementBytes(uint32_t t) {
    uint32_t kind = t & 15, count = (t >> 4) & 15;
    switch (kind) {
        case 0: return 4;                  // D3DCOLOR
        case 1: case 5: return 2 * count;  // shorts
        case 4: return count;              // bytes
        case 6: return 4;                  // packed 11:11:10
        default: return 4 * count;         // floats
    }
}

void LoadProgram(uint32_t ins, uint32_t count, uint32_t address) {
    for (uint32_t i = 0; i < count && address + i < kProgramSlots; i++)
        for (uint32_t d = 0; d < 4; d++) g_program_slots[address + i][d] = R32(ins + (i * 4 + d) * 4);
}

// a record no CreateVertexShader made: its D3DVERTEXATTRIBUTEFORMAT, 16 inputs of stream, offset, format
std::shared_ptr<gpu::VertexShader> DirectInputs(uint32_t handle) {
    auto vs = std::make_shared<gpu::VertexShader>();
    uint32_t f = (handle & ~1u) + kRecordAttributeFormat;
    for (uint32_t r = 0; r < 16; r++) {
        uint32_t stream = R32(f + r * 16), offset = R32(f + r * 16 + 4), type = R32(f + r * 16 + 8);
        if (type == 0x02 || stream >= 16) continue;  // D3DVSDT_NONE
        vs->inputs[r] = {int(stream), offset, type};
        vs->stream_stride[stream] = std::max(vs->stream_stride[stream], offset + ElementBytes(type));
    }
    return vs;
}
}  // namespace

// (pFunction, address): the program's instructions, the count in the header's high word, into the slots
#if HAS_D3DDevice_LoadVertexShaderProgram
HLE_STDCALL(D3DDevice_LoadVertexShaderProgram, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (a[0]) LoadProgram(a[0] + 4, R32(a[0]) >> 16, a[1]);
    return 0;
}
#endif

HLE_STDCALL(D3DDevice_LoadVertexShader, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    auto it = g_vs.find(a[0]);
    if (it == g_vs.end()) {
        LOG_FIRST(8, "d3d: LoadVertexShader with unknown handle %08X", a[0]);
        return 0;
    }
    const auto& prog = it->second->program;
    for (uint32_t i = 0; i * 4 + 4 <= prog.size() && a[1] + i < kProgramSlots; i++)
        std::memcpy(g_program_slots[a[1] + i].data(), &prog[i * 4], 16);
    return 0;
}

// (handle, address): the handle's inputs, 0 the last ones, run the program from that slot to its last instruction
HLE_STDCALL(D3DDevice_SelectVertexShader, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t h = a[0], address = a[1];
    if (h) {
        auto it = g_vs.find(h);
        g_select_inputs = it != g_vs.end() ? it->second : DirectInputs(h);
        g_select_handle = h | 1;
    }
    if (!g_select_inputs || address >= kProgramSlots) return 0;
    std::vector<uint32_t> prog;
    for (uint32_t s = address; s < kProgramSlots; s++) {
        prog.insert(prog.end(), g_program_slots[s].begin(), g_program_slots[s].end());
        if (g_program_slots[s][3] & 1) break;  // the last instruction
    }
    const gpu::VertexShader& in = *g_select_inputs;
    uint64_t inputs = Fnv(in.inputs.data(), sizeof(in.inputs), Fnv(in.stream_stride.data(), sizeof(in.stream_stride)));
    auto& vs = g_selected[{inputs, Fnv(prog.data(), prog.size() * 4)}];
    if (!vs) {
        vs = std::make_shared<gpu::VertexShader>();
        vs->handle = g_select_handle;
        vs->inputs = in.inputs;
        vs->stream_stride = in.stream_stride;
        vs->program = std::move(prog);
        vs->program_type = 0x2078;  // a vertex program
        LOG_FIRST(64, "d3d: selected vertex program at %u, %zu instructions, handle %08X", address,
                  vs->program.size() / 4, g_select_handle);
    }
    g_state.vs = vs;
    g_state.vs_handle = g_select_handle;
    return 0;
}
// D3DSCM_NORESERVEDCONSTANTS (0x10): the title's own constants in c-38 and c-37, the viewport no longer writes them
HLE_STDCALL(D3DDevice_SetShaderConstantMode, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    bool own = a[0] & 0x10;
    if (own != g_own_constants) LOG_FIRST(8, "d3d: shader constant mode %X", a[0]);
    g_own_constants = own;
    if (!own) UpdateViewportConstants();
    return 0;
}

HLE_STDCALL(D3DDevice_CreatePixelShader, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    auto ps = std::make_shared<gpu::PixelShader>();
    std::memcpy(ps->def, HostPtr(a[0]), sizeof(ps->def));
    uint32_t rec = mem::AllocSystem(16, 16);
    ps->handle = rec;
    g_ps[rec] = ps;
    // the object points at the title's definition as the XDK's does: SetPixelShader reads it as it is then
    if (XDK_PixelShader_Definition != xdk::kUnknown) W32(rec + XDK_PixelShader_Definition, a[0]);
    W32(a[1], rec);
    return 0;
}

HLE_STDCALL(D3DDevice_DeletePixelShader, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_ps.erase(a[0])) mem::FreeSystem(a[0]);
    return 0;
}

HLE_STDCALL(D3DDevice_SetPixelShader, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_state.ps = nullptr;
    if (!a[0]) return 0;
    auto it = g_ps.find(a[0]);
    if (it != g_ps.end()) {
        // the XDK reads the definition when the shader is set, not when it is made: one changed since is a new
        // object, as the render thread tells shaders apart by pointer
        if (XDK_PixelShader_Definition != xdk::kUnknown) {
            const void* def = HostPtr(R32(a[0] + XDK_PixelShader_Definition));
            if (std::memcmp(it->second->def, def, sizeof(it->second->def))) {
                auto ps = std::make_shared<gpu::PixelShader>();
                ps->handle = a[0];
                std::memcpy(ps->def, def, sizeof(ps->def));
                it->second = ps;
            }
        }
        g_state.ps = it->second;
    } else if (XDK_PixelShader_Definition != xdk::kUnknown) {
        // made by library code the title inlined: the object points at its definition, handles are reused
        static std::unordered_map<uint32_t, std::shared_ptr<gpu::PixelShader>> made;
        const void* def = HostPtr(R32(a[0] + XDK_PixelShader_Definition));
        auto& ps = made[a[0]];
        if (!ps || std::memcmp(ps->def, def, sizeof(ps->def))) {
            ps = std::make_shared<gpu::PixelShader>();
            ps->handle = a[0];
            std::memcpy(ps->def, def, sizeof(ps->def));
        }
        g_state.ps = ps;
    } else {
        LOG_FIRST(8, "d3d: SetPixelShader with unknown handle %08X", a[0]);
        return 0;
    }
    // the definition loads the combiner state like the XDK pushes it
    const uint32_t* d = g_state.ps->def;
    auto put = [&](uint32_t method, uint32_t v) { g_state.simple[method >> 2] = v; };
    for (int i = 0; i < 8; i++) {
        put(gpu::kMPsAlphaInputs + i * 4, d[0 + i]);
        put(gpu::kMPsConstant0 + i * 4, d[10 + i]);
        put(gpu::kMPsConstant1 + i * 4, d[18 + i]);
        put(gpu::kMPsAlphaOutputs + i * 4, d[26 + i]);
        put(gpu::kMPsRgbInputs + i * 4, d[34 + i]);
        put(gpu::kMPsRgbOutputs + i * 4, d[45 + i]);
    }
    put(gpu::kMPsFinalAbcd, d[8]);
    put(gpu::kMPsFinalEfgh, d[9]);
    put(gpu::kMPsCompareMode, d[42]);
    put(gpu::kMPsFinalConstant0, d[43]);
    put(gpu::kMPsFinalConstant1, d[44]);
    put(gpu::kMPsCombinerCount, d[53]);
    put(gpu::kMPsDotMapping, d[55]);
    put(gpu::kMPsInputTexture, d[56]);
    SetComplex(gpu::kRsPsTextureModes, d[54]);
    return 0;
}

HLE_STDCALL(D3DDevice_SetPixelShaderConstant, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t reg = a[0];
    uint32_t src = a[1];
    uint32_t n = a[2];
    for (uint32_t i = 0; i < n && reg + i < kPsConstants; i++) {
        std::memcpy(g_state.psc[reg + i].data(), HostPtr(src + i * 16), 16);
    }
    gpu::ApplyPixelConstants(g_state, reg, n);
    return 0;
}

// drawing

// [rev log-lengkap-15] HUD LOG, bug #19: the texture behind every draw the title issues between HudLayerBegin (0x13A000) and
// HudLayerEnd (0x13A0B0) (hudlog::LayerActive). Once per distinct texture (and again every ~20000 draws, in case it is filled late):
// address, format, size, and how many texels have alpha > 0 as the host would see them (decoded the same way UploadTexture does,
// P8 through its palette). A glyph texture with 0 texels of alpha > 0 means the quads are drawn but there is nothing to see.
// LOG ONLY: nothing the title sees changes. Guest thread, called with g_lock held by the draw functions.
// 0.2.6 (developer mode, SKIP HUD DRAWS): the draws inside the HUD layer are not sent to the renderer, so GPU LOG shows what they cost
static bool HudSkip() { return game::HudSkipOn() && hudlog::LayerActive(); }

static void NoteLayerTexture(uint32_t prim, uint32_t count) {
    if (!hudlog::LayerActive() || !hudlog::On()) return;
    hudlog::Count("lt_draws");
    const uint32_t hdr = g_state.textures[0];
    if (!hdr) {
        hudlog::Count("lt_notex");
        if (hudlog::Budget(0x71D0, 6)) hudlog::Line("layertex: draw prim=%u n=%u WITHOUT a texture in stage 0", prim, count);
        return;
    }
    gpu::TextureDesc d;
    if (!gpu::Describe(hdr, d)) {
        hudlog::Count("lt_nodesc");
        if (hudlog::Budget(0x71D1, 6)) hudlog::Line("layertex: draw prim=%u n=%u texture header %08X cannot be described", prim, count, hdr);
        return;
    }
    const uint32_t pal = d.format == 0x0B ? g_state.palettes[0] : 0;
    const uint64_t epoch = hudlog::GuestDrawSeq() / 20000;
    const uint64_t key = (uint64_t(d.data) * 0x9E3779B97F4A7C15ull) ^ (uint64_t(d.format) << 40) ^ (uint64_t(d.width) << 20) ^
                         uint64_t(d.height) ^ (uint64_t(pal) << 8);
    if (!hudlog::Budget(key ^ 0x5A5A000000000000ull, 1) && !hudlog::Budget(key ^ ((epoch + 1) << 52), 1)) return;
    if (!hudlog::Budget(0x71D2, 160)) return;
    hudlog::Count("lt_tex");
    const gpu::FormatInfo& fi = gpu::Format(d.format);
    uint32_t texels = 0, alpha_on = 0, rgb_on = 0, amax = 0;
    const char* how = "ok";
    if (d.cube || d.depth > 1 || d.width > 1024 || d.height > 1024 || !d.data) {
        how = "not-measured(cube/3d/big/nodata)";
    } else if (fi.host != gpu::Host::BGRA8) {
        how = "not-measured(host format is not BGRA8)";
    } else {
        uint32_t colours[256] = {};
        const uint32_t* palette = nullptr;
        if (d.format == 0x0B) {
            if (pal) {
                const uint32_t pva = mem::VirtualFromPhysical(R32(pal + 4));
                const uint32_t size_code = R32(pal) >> 30;
                std::memcpy(colours, HostPtr(pva), (256u >> size_code) * sizeof(uint32_t));
                palette = colours;
            } else {
                how = "P8-without-palette";
            }
        }
        std::vector<uint8_t> out;
        uint32_t pitch = 0;
        gpu::DecodeLevel(d, 0, 0, static_cast<const uint8_t*>(HostPtr(d.data)), palette, out, pitch);
        if (out.size() < size_t(pitch) * d.height || pitch < d.width * 4) {
            how = "decode-FAILED";
        } else {
            for (uint32_t y = 0; y < d.height; y++)
                for (uint32_t x = 0; x < d.width; x++) {
                    const uint8_t* px = out.data() + size_t(y) * pitch + size_t(x) * 4;  // B G R A
                    texels++;
                    if (px[3]) alpha_on++;
                    if (px[0] | px[1] | px[2]) rgb_on++;
                    amax = std::max<uint32_t>(amax, px[3]);
                }
        }
    }
    hudlog::Count(alpha_on ? "lt_alpha" : "lt_empty");
    hudlog::Line("layertex: tex=%08X hdr=%08X fmt=%02X(%s) %ux%u linear=%d pal=%08X draw#%llu prim=%u n=%u texels=%u alpha>0=%u rgb>0=%u alphamax=%u [%s]",
                 d.data, hdr, d.format, fi.name ? fi.name : "?", d.width, d.height, d.linear ? 1 : 0, pal,
                 (unsigned long long)hudlog::GuestDrawSeq(), prim, count, texels, alpha_on, rgb_on, amax, how);
}

HLE_STDCALL(D3DDevice_DrawVertices, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    SyncDeferred();
    CountTarget(false, a[2]);
    if (g_trace && (g_state.vs_handle & 1) && g_state.vs && g_state.streams[0].vb && a[2] <= 8) {
        static int dumps = 0;
        if (dumps++ < 6) {
            auto& vs = *g_state.vs;
            std::string in;
            for (int r = 0; r < 16; r++)
                if (vs.inputs[r].stream >= 0)
                    in += " v" + std::to_string(r) + "@" + std::to_string(vs.inputs[r].offset) + "t" +
                          std::to_string(vs.inputs[r].type);
            uint32_t stride = g_state.streams[0].stride;
            uint32_t base = mem::VirtualFromPhysical(R32(g_state.streams[0].vb + kResData)) + a[1] * stride;
            LOGI("trace:   vs inputs%s stride %u", in.c_str(), stride);
            for (uint32_t v = 0; v < a[2] && v < 4; v++) {
                float f[6];
                std::memcpy(f, HostPtr(base + v * stride), 24);
                LOGI("trace:   v%u %.2f %.2f %.2f %.2f %.2f %.2f", v, f[0], f[1], f[2], f[3], f[4], f[5]);
            }
            for (int c : {96 - 38, 96 - 37, 0, 1, 2, 3, 4, 5, 6, 7})
                LOGI("trace:   c[%d] %.4f %.4f %.4f %.4f", c, g_state.vsc[c][0], g_state.vsc[c][1], g_state.vsc[c][2],
                     g_state.vsc[c][3]);
        }
    }
    if (NoteGuestDraw && g_count_calls.load(std::memory_order_relaxed)) NoteGuestDraw(a[0], a[2]);
    NoteLayerTexture(a[0], a[2]);
    if (g_backend && !HudSkip()) g_backend->Draw(g_state, a[0], a[1], a[2], nullptr);
    return 0;
}

HLE_STDCALL(D3DDevice_DrawIndexedVertices, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    SyncDeferred();
    const uint8_t* indices = a[2] ? static_cast<const uint8_t*>(HostPtr(a[2])) : nullptr;
    CountTarget(false, a[1]);
    if (NoteGuestDraw && g_count_calls.load(std::memory_order_relaxed)) NoteGuestDraw(a[0], a[1]);
    NoteLayerTexture(a[0], a[1]);
    if (g_backend && !HudSkip()) g_backend->Draw(g_state, a[0], 0, a[1], indices);
    return 0;
}

// DrawVerticesUP(prim, count, vertices, stride): the vertices are copied to a ring the render thread reads, stream 0
// points there through a vertex buffer header for the draw. A half of the ring is written again once the draws
// that read it are done.
namespace {
constexpr uint32_t kUpRing = 4u << 20;
constexpr uint32_t kUpHalf = kUpRing / 2;
uint32_t g_up_ring = 0;
uint32_t g_up_pos = 0;
uint32_t g_up_header = 0;
uint32_t g_up_fence[2] = {};

uint32_t UpVertices(const void* src, uint32_t bytes) {
    if (!g_up_ring) {
        g_up_ring = mem::AllocContiguous(kUpRing, 0, 0xFFFFFFFF, 0x1000);
        g_up_header = mem::AllocSystem(kHeaderBytes);
        std::memset(HostPtr(g_up_header), 0, kHeaderBytes);
        W32(g_up_header + kResCommon, 1);  // a vertex buffer, one reference
    }
    bytes = std::min(bytes, kUpHalf);
    uint32_t room = (bytes + 63) & ~63u;
    uint32_t pos = g_up_pos + room > kUpRing ? 0 : g_up_pos;
    // the halves the last copy ended in and this one ends in
    uint32_t from = g_up_pos ? (g_up_pos - 1) / kUpHalf : 1;
    uint32_t to = (pos + room - 1) / kUpHalf;
    if (to != from) {
        g_up_fence[from] = g_backend->Fence();
        g_backend->WaitFence(g_up_fence[to]);
    }
    std::memcpy(HostPtr(g_up_ring + pos), src, bytes);
    g_up_pos = pos + room;
    W32(g_up_header + kResData, mem::PhysicalFromVirtual(g_up_ring + pos));
    return g_up_header;
}

void DrawUp(uint32_t prim, uint32_t count, const void* vertices, uint32_t stride) {
    if (!g_backend || !count || !stride) return;
    SyncDeferred();
    auto stream = g_state.streams[0];
    if (g_trace && (g_state.vs_handle & 1) && g_state.vs && count <= 8) {
        static int dumps = 0;
        if (dumps++ < 8) {
            const uint8_t* b = static_cast<const uint8_t*>(vertices);
            std::string in;
            for (int r = 0; r < 16; r++)
                if (g_state.vs->inputs[r].stream >= 0)
                    in += " v" + std::to_string(r) + "@" + std::to_string(g_state.vs->inputs[r].offset) + "t" +
                          std::to_string(g_state.vs->inputs[r].type);
            LOGI("trace:   up vs %08X inputs%s stride %u", g_state.vs_handle, in.c_str(), stride);
            for (uint32_t v = 0; v < std::min(count, 4u); v++) {
                float f[6] = {};
                std::memcpy(f, b + v * stride, std::min<uint32_t>(stride, 24));
                LOGI("trace:   up v%u %.2f %.2f %.2f %.2f %.2f %.2f", v, f[0], f[1], f[2], f[3], f[4], f[5]);
            }
            for (int c : {96, 97, 98, 99, 121, 160, 161, 162, 163, 186, 187})
                LOGI("trace:   c%d %.4f %.4f %.4f %.4f", c, g_state.vsc[c][0], g_state.vsc[c][1], g_state.vsc[c][2],
                     g_state.vsc[c][3]);
        }
    }
    if (g_trace && !(g_state.vs_handle & 1) && (g_state.vs_handle & 0xE) == 4) {
        const uint8_t* b = static_cast<const uint8_t*>(vertices);
        for (uint32_t v = 0; v < std::min(count, 4u); v++) {
            float f[6] = {};
            std::memcpy(f, b + v * stride, std::min<uint32_t>(stride, 24));
            uint32_t uv_at = stride - 8;  // the last texture coordinate pair
            float uv[2];
            std::memcpy(uv, b + v * stride + uv_at, 8);
            LOGI("trace:   v%u xyzw %.1f %.1f %.2f %.2f uv %.3f %.3f (stride %u)", v, f[0], f[1], f[2], f[3], uv[0], uv[1],
                 stride);
        }
    }
    g_state.streams[0] = {UpVertices(vertices, count * stride), stride};
    // [0.1.6] HUD LOG quad: draw kecil yang membaca tekstur linear (pass layar penuh), maks. 12 baris tiap 5 detik
    if (count <= 8 && g_state.textures[0] && R32(g_state.textures[0] + kContainerSize)) {
        static std::chrono::steady_clock::time_point window{};
        static int lines = 0;
        const auto now = std::chrono::steady_clock::now();
        if (now - window > std::chrono::seconds(5)) window = now, lines = 0;
        if (lines++ < 12) {
            if (lines == 1) {  // [0.1.10] lebar, tinggi, format, buffer, multisample, ... ; lalu c58/c59 shader
                std::string s;
                char h[12];
                for (uint32_t w : g_pp_raw) std::snprintf(h, sizeof h, " %X", w), s += h;
                const auto& c = g_state.vsc;
                hudlog::Line("quad: pp%s", s.c_str());
                hudlog::Line("quad: c58 %.3f %.3f c59 %.3f %.3f ss=%.2f,%.2f own=%d", c[58][0], c[58][1], c[59][0], c[59][1],
                             g_state.ss_offset_x, g_state.ss_offset_y, int(g_own_constants));
            }
            const uint32_t t = g_state.textures[0];
            hudlog::Line("quad: prim=%u n=%u vs=%08X stride=%u tex=%08X fmt=%08X size=%08X rt=%08X rtsize=%08X vp=%u,%u,%u,%u", prim,
                         count, g_state.vs_handle, stride, R32(t + kResData), R32(t + kContainerFormat), R32(t + kContainerSize),
                         g_state.rt.data, g_state.rt.size, g_state.viewport.x, g_state.viewport.y, g_state.viewport.w,
                         g_state.viewport.h);
            const uint8_t* b = static_cast<const uint8_t*>(vertices);
            for (uint32_t v = 0; v < std::min(count, 4u); v++) {
                float f[12] = {};
                std::memcpy(f, b + v * stride, std::min<uint32_t>(stride, sizeof f));
                hudlog::Line("quad:  v%u %.1f %.1f %.2f %.2f | %.2f %.2f %.2f %.2f | %.2f %.2f %.2f %.2f", v, f[0], f[1], f[2], f[3],
                             f[4], f[5], f[6], f[7], f[8], f[9], f[10], f[11]);
            }
        }
    }
    CountTarget(false, count);
    if (NoteGuestDraw && g_count_calls.load(std::memory_order_relaxed)) NoteGuestDraw(prim, count);
    NoteLayerTexture(prim, count);
    if (!HudSkip()) g_backend->Draw(g_state, prim, 0, count, nullptr);
    g_state.streams[0] = stream;
}

// bytes per vertex of the bound format: stream 0 of the FVF or of the shader's declaration
uint32_t VertexBytes() {
    if (g_state.vs_handle & 1) return g_state.vs ? g_state.vs->stream_stride[0] : 0;
    gpu::VertexShader fvf;
    gpu::FvfInputs(g_state.vs_handle, fvf);
    return fvf.stream_stride[0];
}

uint32_t g_push_begin = 0;
}  // namespace

// Begin/End immediate mode. Titles inline Begin and the vertex data calls, so their commands are read from the
// scratch buffer.
namespace d3d {
namespace {
// push buffer methods: begin/end, inline vertices, vertex data of 2 floats, 4 bytes and 4 floats per slot
constexpr uint32_t kMBeginEnd = 0x17FC;
constexpr uint32_t kMInlineArray = 0x1818;
// [rev log-lengkap-17] SET_VERTEX4F: the position of SetVertexData4f(-1, x, y, z, w) (register -1), 4 dwords. The library's inline
// SetVertexData4f (0x294250 in default.xbe; no signature, so it is recompiled code, not an HLE) pushes it here, NOT to 0x1A00.
constexpr uint32_t kMVertex4F = 0x1518;
constexpr uint32_t kMVertex4FEnd = 0x1528;
constexpr uint32_t kMVertexData2F = 0x1880;
constexpr uint32_t kMVertexData2FEnd = 0x1900;
constexpr uint32_t kMVertexData4UB = 0x1940;
constexpr uint32_t kMVertexData4UBEnd = 0x1980;
constexpr uint32_t kMVertexData4F = 0x1A00;
constexpr uint32_t kMVertexData4FEnd = 0x1B00;

constexpr uint32_t kImSlots = 16;
constexpr uint32_t kImFloats = kImSlots * 4;

uint32_t g_im_prim = 0;           // open primitive
uint32_t g_im_mask = 0;           // slots it wrote
float g_im_attr[kImFloats];       // 16 slots of x y z w
std::vector<float> g_im_vertices;  // every slot per vertex

// draws the open primitive: the slots it wrote are FLOAT4 inputs of the bound program, or of the fixed pipeline
// Immediate vertices with an FVF of D3DFVF_XYZRHW: packed as a vertex buffer of that FVF and drawn as one, the
// fixed function path taking the screen positions as they are. The slots are the NV2A's: position 0, diffuse 3,
// specular 4, texture coordinates 9 on
void DrawPretransformed(uint32_t prim, uint32_t count, uint32_t fvf) {
    static std::vector<uint8_t> packed;
    auto color = [](const float* c) {  // r g b a to a D3DCOLOR
        auto byte = [](float f) { return uint32_t(std::lround(std::clamp(f, 0.0f, 1.0f) * 255.0f)); };
        return byte(c[3]) << 24 | byte(c[0]) << 16 | byte(c[1]) << 8 | byte(c[2]);
    };
    uint32_t textures = (fvf >> 8) & 0xF;
    if (logx::Verbose()) {
        static std::set<std::pair<uint32_t, uint32_t>> seen;
        static std::set<std::array<uint32_t, 9>> views;
        const gpu::Viewport& vp = g_state.viewport;
        std::array<uint32_t, 9> key = {vp.x, vp.y, vp.w, vp.h, g_state.scissor_count, g_state.scissors[0],
                                       g_state.scissors[2], g_state.scissors[3], g_state.rt.size};
        if (views.insert(key).second && views.size() < 16)
            LOGI("d3d: immediate XYZRHW viewport %u %u %u %u scissors %u (%u..%u, ..%u) rt %08X size %08X", vp.x, vp.y,
                 vp.w, vp.h, g_state.scissor_count, g_state.scissors[0], g_state.scissors[2], g_state.scissors[3],
                 g_state.rt.data, g_state.rt.size);
        if (seen.insert({fvf, g_im_mask}).second)
            LOGI("d3d: immediate XYZRHW fvf %X slots %X prim %u count %u tex0 %08X", fvf, g_im_mask, prim, count,
                 g_state.textures[0]);
    }
    packed.clear();
    if (logx::Verbose()) {
        static int dumped = 0;
        for (uint32_t v = 0; v < count && dumped < 24; v++, dumped++) {
            const float* q = &g_im_vertices[v * kImFloats];
            LOGI("d3d: imm v%u pos %.1f %.1f %.3f %.3f d %.2f %.2f %.2f %.2f t %.3f %.3f tex %08X", v, q[0], q[1],
                 q[2], q[3], q[12], q[13], q[14], q[15], q[36], q[37], g_state.textures[0]);
        }
    }
    if (g_trace) {
        // the box the primitive covers
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (uint32_t v = 0; v < count; v++) {
            const float* q = &g_im_vertices[v * kImFloats];
            x0 = std::min(x0, q[0]), y0 = std::min(y0, q[1]), x1 = std::max(x1, q[0]), y1 = std::max(y1, q[1]);
        }
        const float* d = &g_im_vertices[12];
        uint32_t t = g_state.textures[0];
        LOGI("trace:   imm %u verts box %.0f %.0f %.0f %.0f d %.2f %.2f %.2f %.2f tex %08X fmt %08X", count, x0, y0, x1,
             y1, d[0], d[1], d[2], d[3], t, t ? R32(t + kContainerFormat) : 0);
    }
    for (uint32_t v = 0; v < count; v++) {
        const float* slots = &g_im_vertices[v * kImFloats];
        auto put = [&](const void* p, size_t n) {
            const uint8_t* b = static_cast<const uint8_t*>(p);
            packed.insert(packed.end(), b, b + n);
        };
        // x y z rhw; an rhw of 0 is 1, as the GPU's pass through takes it
        float pos[4] = {slots[0], slots[1], slots[2], slots[3] != 0.0f ? slots[3] : 1.0f};
        put(pos, 16);
        if (fvf & 0x40) {  // D3DFVF_DIFFUSE
            uint32_t c = color(slots + 3 * 4);
            put(&c, 4);
        }
        if (fvf & 0x80) {  // D3DFVF_SPECULAR
            uint32_t c = color(slots + 4 * 4);
            put(&c, 4);
        }
        for (uint32_t t = 0; t < textures; t++) {
            // D3DFVF_TEXCOORDSIZEn in bits 16 + 2t: 0 two floats, 1 three, 2 four, 3 one
            static constexpr uint32_t kFloats[] = {2, 3, 4, 1};
            put(slots + (9 + t) * 4, kFloats[(fvf >> (16 + t * 2)) & 3] * 4);
        }
    }
    DrawUp(prim, count, packed.data(), uint32_t(packed.size() / count));
}

void EndPrimitive() {
    struct Made {
        std::shared_ptr<gpu::VertexShader> from;
        std::shared_ptr<gpu::VertexShader> vs;
    };
    // the render thread tells shaders apart by pointer: one object per program and slot set, the program kept alive
    static std::map<std::pair<gpu::VertexShader*, uint32_t>, Made> made;
    static std::vector<float> packed;
    uint32_t prim = g_im_prim;
    uint32_t count = uint32_t(g_im_vertices.size() / kImFloats);
    uint32_t handle = g_state.vs_handle;
    g_im_prim = 0;
    // [rev log-lengkap-17] HUD LOG: immediate primitives closed with vertices (imm_draw) and without any (imm_empty = lost silently)
    if (prim && hudlog::On()) hudlog::Count(count ? "imm_draw" : "imm_empty");
    if (!prim || !count) return;
    bool pretransformed = !(handle & 1) && (handle & 0xE) == 4;  // D3DFVF_XYZRHW
    if (pretransformed) {
        DrawPretransformed(prim, count, handle);
        return;
    }
    auto bound = g_state.vs;
    auto from = handle & 1 ? bound : nullptr;
    Made& m = made[{from.get(), g_im_mask}];
    if (!m.vs) {
        m.from = from;
        m.vs = std::make_shared<gpu::VertexShader>();
        if (from) {
            m.vs->program = from->program;
            m.vs->program_type = from->program_type;
        }
        for (uint32_t s = 0; s < kImSlots; s++) {
            if (!(g_im_mask >> s & 1)) continue;
            m.vs->inputs[s] = {0, m.vs->stream_stride[0], 0x42};  // FLOAT4
            m.vs->stream_stride[0] += 16;
        }
    }
    packed.clear();
    for (uint32_t v = 0; v < count; v++) {
        for (uint32_t s = 0; s < kImSlots; s++) {
            const float* slot = &g_im_vertices[v * kImFloats + s * 4];
            if (g_im_mask >> s & 1) packed.insert(packed.end(), slot, slot + 4);
        }
    }
    g_state.vs = m.vs;
    g_state.vs_handle = handle | 1;
    DrawUp(prim, count, packed.data(), m.vs->stream_stride[0]);
    g_state.vs = bound;
    g_state.vs_handle = handle;
}

// one value of a method: begin/end opens or draws the primitive, vertex data fills a slot
void ApplyImmediateMethod(uint32_t m, uint32_t v) {
    float f;
    float* a = g_im_attr;
    bool last = true;  // the slot's last component
    std::memcpy(&f, &v, 4);
    if (m == kMBeginEnd) {  // 0 ends
        if (v) {
            g_im_prim = v;
            g_im_mask = 0;
            g_im_vertices.clear();
        } else {
            EndPrimitive();
        }
        return;
    }
    if (m >= kMVertexData2F && m < kMVertexData2FEnd) {  // 2 floats, z = 0 and w = 1
        a += (m - kMVertexData2F) / 8 * 4;
        last = (m - kMVertexData2F) / 4 & 1;
        a[last] = f;
        a[2] = 0;
        a[3] = 1;
    } else if (m >= kMVertexData4UB && m < kMVertexData4UBEnd) {  // 4 bytes
        a += (m - kMVertexData4UB) / 4 * 4;
        for (int c = 0; c < 4; c++) a[c] = (v >> c * 8 & 0xFF) / 255.0f;
    } else if (m >= kMVertexData4F && m < kMVertexData4FEnd) {  // 4 floats
        uint32_t component = (m - kMVertexData4F) / 4 & 3;
        a += (m - kMVertexData4F) / 16 * 4;
        last = component == 3;
        a[component] = f;
    } else if (m >= kMVertex4F && m < kMVertex4FEnd) {  // [rev log-lengkap-17] position, 4 floats; the 4th completes the vertex
        uint32_t component = (m - kMVertex4F) / 4;
        last = component == 3;
        a[component] = f;  // a is slot 0 here
    } else {
        return;
    }
    if (!g_im_prim) return;
    if (hudlog::On() && a == g_im_attr && last) hudlog::Count("imm_pos");
    g_im_mask |= 1u << (a - g_im_attr) / 4;
    // slot 0, the position, completes a vertex
    if (a == g_im_attr && last) g_im_vertices.insert(g_im_vertices.end(), g_im_attr, g_im_attr + kImFloats);
}

// the transform engine's constants and program as the inline SetVertexShaderConstant and a program pushed raw load
// them: a load method sets the register (hardware order, D3D's + 96) or slot, then the values follow, 4 dwords each
constexpr uint32_t kMProgram = 0x0B00, kMProgramEnd = 0x0B80, kMConstant = 0x0B80, kMConstantEnd = 0x0C00;
constexpr uint32_t kMProgramLoad = 0x1E9C, kMConstantLoad = 0x1EA4;
uint32_t g_constant_load = 0, g_constant_dword = 0;
uint32_t g_program_load = 0, g_program_dword = 0;

// a method of the transform engine; false for any other
bool ApplyTransformMethod(uint32_t m, uint32_t v) {
    if (m == kMConstantLoad) {
        g_constant_load = v;
        g_constant_dword = 0;
    } else if (m >= kMConstant && m < kMConstantEnd) {
        if (g_constant_load < g_state.vsc.size()) std::memcpy(&g_state.vsc[g_constant_load][g_constant_dword], &v, 4);
        if (++g_constant_dword == 4) g_constant_dword = 0, g_constant_load++;
    } else if (m == kMProgramLoad) {
        g_program_load = v;
        g_program_dword = 0;
    } else if (m >= kMProgram && m < kMProgramEnd) {
        if (g_program_load < kProgramSlots) g_program_slots[g_program_load][g_program_dword] = v;
        if (++g_program_dword == 4) g_program_dword = 0, g_program_load++;
    } else {
        return false;
    }
    return true;
}

// reads the commands pushed since the last call: vertex data between a begin and an end is drawn, the transform
// engine's constants and program are loaded, the rest is skipped
void Walk(uint32_t end) {
    if (!g_walk || end < g_walk || end > g_scratch_push + g_scratch_size) return;
    // the range counts as read before it is walked: an End in it draws, and the draw walks again (DrawUp -> SyncDeferred)
    const uint32_t start = g_walk;
    g_walk = end;
    for (uint32_t p = start; p + 4 <= end;) {
        // count in bits 18 to 28, bit 30 keeps the method for every value
        uint32_t head = R32(p);
        uint32_t method = head & 0x1FFC;
        uint32_t n = (head >> 18) & 0x7FF;
        p += 4;
        if ((head & 0xA0030003) || n * 4 > end - p) {  // anything but a method header
            if (logx::Verbose()) {
                static int shown = 0;
                if (shown++ < 24)
                    LOGI("d3d: walk stops at %08X: %08X %08X %08X, %u bytes left", p - 4, head, R32(p), R32(p + 4), end - p + 4);
            }
            break;
        }
        if (logx::Verbose()) g_walked[method] += n;
        for (uint32_t i = 0; i < n; i++, p += 4) {
            uint32_t m = head & 0x40000000 ? method : method + i * 4;
            uint32_t v = R32(p);
            if (!ApplyTransformMethod(m, v)) ApplyImmediateMethod(m, v);
        }
    }
}
}  // namespace
}  // namespace d3d

// (register, x, y, z, w), register -1 the position
#if HAS_D3DDevice_SetVertexData4f
HLE_STDCALL(D3DDevice_SetVertexData4f, 5) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));  // the other attributes pushed before this one apply first, as on the GPU
    int32_t reg = int32_t(a[0]);
    if (g_im_prim || reg < 0) {
        uint32_t base = reg < 0 ? kMVertexData4F : kMVertexData4F + uint32_t(reg) * 16;
        for (uint32_t i = 0; i < 4; i++) ApplyImmediateMethod(base + i * 4, a[1 + i]);
        return 0;
    }
    if (reg < 16)
        for (int i = 0; i < 4; i++) g_state.vattr[reg][i] = ArgF(a, 1 + i);
    return 0;
}
#endif
// (register, D3DCOLOR): r, g, b, a as a D3DCOLOR stream element reads it
#if HAS_D3DDevice_SetVertexData4ub
HLE_STDCALL(D3DDevice_SetVertexData4ub, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));
    uint32_t reg = a[0], c = a[1];
    // the NV2A's byte order, as the library swizzles it: r g b a from the low byte up
    uint32_t rgba = (c >> 16 & 0xFF) | (c & 0xFF00) | (c & 0xFF) << 16 | (c & 0xFF000000);
    if (g_im_prim) {
        ApplyImmediateMethod(kMVertexData4UB + reg * 4, rgba);
        return 0;
    }
    if (reg < 16)
        for (int i = 0; i < 4; i++) g_state.vattr[reg][i] = float(rgba >> (i * 8) & 0xFF) / 255.0f;
    return 0;
}
#endif

HLE_STDCALL(D3DDevice_DrawVerticesUP, 4) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    DrawUp(a[0], a[1], HostPtr(a[2]), a[3]);
    return 0;
}

// DrawIndexedVerticesUP(prim, index count, 16 bit indices, vertices, stride): the library pushes the vertices inline;
// here both go through the ring, the indices first, the vertices up to the highest index after them
#if HAS_D3DDevice_DrawIndexedVerticesUP
HLE_STDCALL(D3DDevice_DrawIndexedVerticesUP, 5) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t prim = a[0], count = a[1], stride = a[4];
    if (!g_backend || !count || !stride || !a[2] || !a[3]) return 0;
    const uint16_t* indices = static_cast<const uint16_t*>(HostPtr(a[2]));
    uint32_t vertices = uint32_t(*std::max_element(indices, indices + count)) + 1;
    SyncDeferred();
    uint32_t copied = mem::VirtualFromPhysical(R32(UpVertices(indices, count * 2) + kResData));
    auto stream = g_state.streams[0];
    g_state.streams[0] = {UpVertices(HostPtr(a[3]), vertices * stride), stride};
    CountTarget(false, count);
    if (NoteGuestDraw && g_count_calls.load(std::memory_order_relaxed)) NoteGuestDraw(prim, count);
    NoteLayerTexture(prim, count);
    if (!HudSkip()) g_backend->Draw(g_state, prim, 0, count, static_cast<const uint8_t*>(HostPtr(copied)));
    g_state.streams[0] = stream;
    return 0;
}
#endif

static void DrawPushedPrimitive(uint32_t prim, const std::vector<uint32_t>& vertices) {
    uint32_t stride = VertexBytes();
    uint32_t bytes = uint32_t(vertices.size()) * 4;
    if (stride && bytes % stride == 0) {
        // [rev log-lengkap-14] HUD LOG: primitives drawn from a pushed inline array (EndPush)
        if (hudlog::On()) {
            hudlog::Count("ep_prim");
            if (hudlog::Budget(0x71C0, 30))
                hudlog::Line("push: EndPush prim=%u verts=%u stride=%u drawn (vs_handle=%08X)", prim, bytes / stride, stride,
                             g_state.vs_handle);
        }
        DrawUp(prim, bytes / stride, vertices.data(), stride);
    } else {
        LOG_FIRST(8, "d3d: EndPush primitive %u dropped, %u bytes of vertices of %u", prim, bytes, stride);
        // [rev log-lengkap-14] the same drop, but visible in hud_diag.log: text pushed with its own vertex format ends up here
        if (hudlog::On()) {
            hudlog::Count(stride ? "ep_drop_stride" : "ep_drop_nostrd");
            if (hudlog::Budget(0x71C1, 30))
                hudlog::Line("push: EndPush prim=%u DROPPED: %u bytes of inline vertices, bound stride %u (vs_handle=%08X)", prim,
                             bytes, stride, g_state.vs_handle);
        }
    }
}

// BeginPush(dwords) hands out room for raw hardware commands, EndPush(end) runs what the title wrote there:
// a primitive between two begin/end writes with its vertices inline, any other method as a simple state.
HLE_STDCALL(D3DDevice_BeginPush, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_push_begin = ScratchPush(a[0] * 4);
    return g_push_begin;
}

HLE_STDCALL(D3DDevice_EndPush, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    static std::vector<uint32_t> vertices;
    uint32_t prim = 0;
    uint32_t end = a[0];
    if (hudlog::On()) hudlog::Count("ep_call");
    for (uint32_t p = g_push_begin; g_push_begin && p + 4 <= end;) {
        // count in bits 18 to 28, bit 30 keeps the method for every value
        uint32_t head = R32(p);
        uint32_t method = head & 0x1FFC;
        uint32_t n = (head >> 18) & 0x7FF;
        p += 4;
        if ((head & 0xA0030003) || n * 4 > end - p) {  // anything but a method header
            LOG_FIRST(8, "d3d: EndPush stops at command %08X, %u bytes before the end", head, end - p);
            break;
        }
        for (uint32_t i = 0; i < n; i++, p += 4) {
            uint32_t m = head & 0x40000000 ? method : method + i * 4;
            uint32_t v = R32(p);
            if (m == kMInlineArray) {
                if (prim) vertices.push_back(v);
            } else if (m != kMBeginEnd) {
                // [rev log-lengkap-14] vertex data pushed one attribute at a time (2 floats, 4 bytes, 4 floats per slot, as
                // Begin/SetVertexData do) was only stored as a "simple" state here, so a primitive made that way was lost
                // (Walk, the Begin/End path, does draw it). Now it also goes to the immediate-mode builder. HUD LOG counts
                // every vertex-related method seen, to show what the title pushes (ep_m<hex>).
                if (((m >= kMVertexData2F && m < kMVertexData4FEnd) || (m >= kMVertex4F && m < kMVertex4FEnd)) && prim)
                    ApplyImmediateMethod(m, v);
                if (hudlog::On() && m >= 0x1760 && m < 0x1B00) {
                    char key[16];
                    std::snprintf(key, sizeof key, "ep_m%04X", m);
                    hudlog::Count(key);
                }
                if (m >> 2 < g_state.simple.size()) g_state.simple[m >> 2] = v;
            } else if (v) {
                prim = v;
                vertices.clear();
                ApplyImmediateMethod(kMBeginEnd, v);  // opens the immediate primitive too (g_im_prim); no vertices = draws nothing
            } else if (prim) {
                if (!vertices.empty()) DrawPushedPrimitive(prim, vertices);
                ApplyImmediateMethod(kMBeginEnd, 0);  // draws what the per-attribute methods gave, if anything
                prim = 0;
            }
        }
    }
    g_push_begin = 0;
    ScratchPush();
    return a[0];
}

// frame buffer compression tiles are the console's memory controller's business
HLE_STDCALL(D3DDevice_SetTile, 2) { return 0; }

// Begin(prim): opens an immediate primitive, as the library's push of the begin does; the SetVertexData calls and
// the commands pushed until End give its vertices
HLE_STDCALL(D3DDevice_Begin, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));
    ApplyImmediateMethod(kMBeginEnd, a[0]);
    return 0;
}
// the library's End pushes the end of the primitive, here it is drawn
HLE_STDCALL(D3DDevice_End, 0) {
    XDK_REQUIRE("d3d", XDK_KEY(CDevice_Flags));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));
    EndPrimitive();
    SetDev(XDK_CDevice_Flags, Dev(XDK_CDevice_Flags) & ~0x1800u);
    return 0;
}
