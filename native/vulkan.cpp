// The title's Direct3D 8 calls drawn with Vulkan 1.1, dynamic rendering and a timeline semaphore. The SDK's
// translated shaders are HLSL, which glslang turns into SPIR-V (vk_shader.cpp).
#include <set>
#include <vulkan/vulkan.h>
#include <pthread.h>
#include <dlfcn.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <cstdlib>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <condition_variable>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <dxgiformat.h>
#include <imgui.h>
#include <backends/imgui_impl_vulkan.h>

#include "crashlog.h"
#include "common/options.h"
#include "app/app.h"
#include "common/aspect.h"
#include "common/gpulog.h"
#include "common/hudlog.h"
namespace game {
void FeProbeTick();  // src/game/fe_probe.cpp (.devbug25): log-only reader of the front-end menu clips
}
#include "common/video.h"
#include "core/diag.h"
#include "core/log.h"
#include "d3d/gpu_frame.h"
#include "gpu/backend.h"
#include "gpu/shaders.h"
#include "gpu/texture.h"
#include "gpu/vertex.h"
#include "host.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "vk_shader.h"


namespace gpu {

namespace {

constexpr int kFrames = 3;
constexpr VkDeviceSize kUploadSize = 24ull << 20;  // per frame: vertices, indices, constants, texture staging
constexpr VkDeviceSize kUboRange = 3072;           // b0 and b1: 192 vertex constants, DrawConstants under it
constexpr VkDeviceSize kUboAlign = 256;
constexpr VkFormat kBgra = VK_FORMAT_B8G8R8A8_UNORM;
constexpr uint32_t kSetsPerPool = 1024;
constexpr uint32_t kPassStamps = 256;  // perf diagnostic: renderings timed in a listed frame
// the scale the game's effect buffers are drawn at, at most (VulkanBackend::TargetScale)
constexpr float kEffectScale = 1.0f;
static_assert(sizeof(DrawConstants) <= kUboRange);

// perf diagnostic: nanoseconds since t, for g_perf
uint64_t SinceNs(std::chrono::steady_clock::time_point t) {
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t).count());
}

const char* kBlitHlsl = R"(
cbuffer B : register(b1) { float4 uvrect; float4 opts; };
Texture2D img : register(t0);
Texture2D lut : register(t1);
SamplerState ls : register(s0);
SamplerState ps : register(s1);
struct O { float4 p : SV_Position; float2 uv : TEXCOORD0; };
O vs(uint id : SV_VertexID) {
    O o;
    float2 t = float2((id << 1) & 2, id & 2);
    o.p = float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
    o.uv = uvrect.xy + t * uvrect.zw;
    return o;
}
float4 psmain(O i) : SV_Target {
    float4 c = 0;
    int n = max((int)opts.z, 1);
    float2 px = fwidth(i.uv);
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) c += img.SampleLevel(ls, i.uv + px * ((float2(x, y) + 0.5) / n - 0.5), 0);
    c /= n * n;
    c.rgb *= opts.w;
    if (opts.x > 0) c.rgb = float3(lut.Sample(ps, float2(c.r, 0.5)).r, lut.Sample(ps, float2(c.g, 0.5)).g, lut.Sample(ps, float2(c.b, 0.5)).b);
    return float4(c.rgb, opts.y > 0 ? c.a : 1);
}
)";

// the present with the anti-aliasing (GRAPHICS QUALITY: ULTRA) or colour style the player chose: the blit's, then post.y
// FXAA and post.z the colour style; src.xy a texel
const char* kPresentHlsl = R"(
cbuffer B : register(b1) { float4 uvrect; float4 opts; float4 src; float4 post; };
Texture2D img : register(t0);
Texture2D lut : register(t1);
SamplerState ls : register(s0);
SamplerState ps : register(s1);
struct O { float4 p : SV_Position; float2 uv : TEXCOORD0; };
O vs(uint id : SV_VertexID) {
    O o;
    float2 t = float2((id << 1) & 2, id & 2);
    o.p = float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
    o.uv = uvrect.xy + t * uvrect.zw;
    return o;
}
float Luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }
float3 Tap(float2 uv) { return img.SampleLevel(ls, uv, 0).rgb; }
// FXAA's console form: the edge's direction from the corners' lumas, two blends along it, the wider kept unless it
// leaves the local range
float3 Fxaa(float2 uv) {
    float2 r = src.xy;
    float3 m = Tap(uv);
    float nw = Luma(Tap(uv + float2(-1, -1) * r)), ne = Luma(Tap(uv + float2(1, -1) * r));
    float sw = Luma(Tap(uv + float2(-1, 1) * r)), se = Luma(Tap(uv + float2(1, 1) * r));
    float lm = Luma(m);
    float lo = min(lm, min(min(nw, ne), min(sw, se))), hi = max(lm, max(max(nw, ne), max(sw, se)));
    if (hi - lo < max(0.0312, hi * 0.125)) return m;
    float2 dir = float2(-((nw + ne) - (sw + se)), (nw + sw) - (ne + se));
    float reduce = max((nw + ne + sw + se) * 0.03125, 0.0078125);
    dir = clamp(dir / (min(abs(dir.x), abs(dir.y)) + reduce), -8.0, 8.0) * r;
    float3 a = 0.5 * (Tap(uv + dir * (1.0 / 3.0 - 0.5)) + Tap(uv + dir * (2.0 / 3.0 - 0.5)));
    float3 b = a * 0.5 + 0.25 * (Tap(uv - dir * 0.5) + Tap(uv + dir * 0.5));
    float lb = Luma(b);
    return (lb < lo || lb > hi) ? a : b;
}
// the frame at uv: through FXAA, or as it is
float3 Source(float2 uv) {
    if (post.y > 0) return Fxaa(uv);
    return Tap(uv);
}
// the cross's difference added back, held within the neighbours' range so edges get no halo (COLOR STYLE: REALISTIC)
float3 Sharpen(float2 uv, float3 c) {
    float2 r = src.xy;
    float3 n = Tap(uv + float2(0, -r.y)), s = Tap(uv + float2(0, r.y));
    float3 w = Tap(uv + float2(-r.x, 0)), e = Tap(uv + float2(r.x, 0));
    float3 lo = min(c, min(min(n, s), min(w, e))), hi = max(c, max(max(n, s), max(w, e)));
    return clamp(c + (4.0 * c - n - s - w - e) * 0.35, lo, hi);
}
// COLOR STYLE (post.z), the colours only: the frame's size is never touched. 4 realistic: natural colours, a gentle S
// curve and a light sharpen; 5 modern; 6 vivid: modern with more saturation and vibrance. (The numbers 1 to 3 were
// smooth, film and colorful, dropped in 0.1.16 and kept out so a saved 4 or 5 still means the same look.) These looks
// are this port's own approximations
float3 Style(float2 uv, float2 q, float3 c, int s) {
    float l = Luma(c);
    if (s == 4) {
        c = lerp(l.xxx, c, 0.92);
        c = lerp(c, smoothstep(0.0, 1.0, saturate(c)), 0.25);
        c = lerp(c, Sharpen(uv, c), 0.5);
    } else if (s == 5 || s == 6) {
        // 5 modern: a clean, crisp look for a game whose own grade is yellow and dark. The yellow cast is taken off
        // (a little less red and green, a little more blue), the shadows are lifted, local contrast ("definition")
        // is added from the cross's difference, an S curve gives the punch and the dull colours get the most saturation
        float2 r = src.xy;
        c *= float3(0.95, 0.985, 1.09);
        c = pow(saturate(c), float3(0.86, 0.86, 0.86));
        float3 bn = Tap(uv + float2(0, -r.y)), bs = Tap(uv + float2(0, r.y));
        float3 bw = Tap(uv + float2(-r.x, 0)), be = Tap(uv + float2(r.x, 0));
        float3 blur = (bn + bs + bw + be) * 0.25;
        c = c + clamp(c - blur, -0.12, 0.12) * 0.9;
        c = lerp(c, smoothstep(0.0, 1.0, saturate(c)), 0.28);
        float lm = Luma(c);
        float chroma = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
        c = lerp(lm.xxx, c, 1.12 + 0.30 * (1.0 - saturate(chroma * 2.0)));
        if (s == 6) {
            // 6 vivid: on top of modern, the dull colours get the most saturation again and everything a little more
            lm = Luma(c);
            chroma = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
            c = lerp(lm.xxx, c, 1.22 + 0.40 * (1.0 - saturate(chroma * 2.0)));
            c = (c - 0.5) * 1.05 + 0.5;
        }
    }
    return c;
}
float4 psmain(O i) : SV_Target {
    float2 q = (i.uv - uvrect.xy) / uvrect.zw;
    float2 uv = uvrect.xy + q * uvrect.zw;
    float3 c = Source(uv);
    if (post.z > 0) c = Style(uv, q, c, (int)post.z);
    c = saturate(c) * opts.w;
    if (opts.x > 0) c = float3(lut.Sample(ps, float2(c.r, 0.5)).r, lut.Sample(ps, float2(c.g, 0.5)).g, lut.Sample(ps, float2(c.b, 0.5)).b);
    return float4(c, 1);
}
)";

const char* kDepthHlsl = R"(
Texture2D<float> img : register(t0);
SamplerState ps : register(s1);
struct O { float4 p : SV_Position; float2 uv : TEXCOORD0; };
O vs(uint id : SV_VertexID) {
    O o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.p = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
float psmain(O i) : SV_Depth { return img.SampleLevel(ps, i.uv, 0); }
)";

// ---- the console's values as Vulkan's

float Bits(uint32_t v) {
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}

void Color(uint32_t argb, float* o) {
    o[0] = ((argb >> 16) & 255) / 255.0f;
    o[1] = ((argb >> 8) & 255) / 255.0f;
    o[2] = (argb & 255) / 255.0f;
    o[3] = (argb >> 24) / 255.0f;
}

VkBlendFactor Blend(uint32_t v, bool alpha) {
    switch (v) {
        case 0: return VK_BLEND_FACTOR_ZERO;
        case 1: return VK_BLEND_FACTOR_ONE;
        case 0x300: return alpha ? VK_BLEND_FACTOR_SRC_ALPHA : VK_BLEND_FACTOR_SRC_COLOR;
        case 0x301: return alpha ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        case 0x302: return VK_BLEND_FACTOR_SRC_ALPHA;
        case 0x303: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        case 0x304: return VK_BLEND_FACTOR_DST_ALPHA;
        case 0x305: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
        case 0x306: return alpha ? VK_BLEND_FACTOR_DST_ALPHA : VK_BLEND_FACTOR_DST_COLOR;
        case 0x307: return alpha ? VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA : VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
        case 0x308: return alpha ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
        case 0x8001: return VK_BLEND_FACTOR_CONSTANT_COLOR;
        case 0x8002: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
        case 0x8003: return VK_BLEND_FACTOR_CONSTANT_ALPHA;
        case 0x8004: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
        default: return VK_BLEND_FACTOR_ONE;
    }
}

VkBlendOp BlendOp(uint32_t v) {
    switch (v) {
        case 0x800A: return VK_BLEND_OP_SUBTRACT;
        case 0x800B: return VK_BLEND_OP_REVERSE_SUBTRACT;
        case 0x8007: return VK_BLEND_OP_MIN;
        case 0x8008: return VK_BLEND_OP_MAX;
        default: return VK_BLEND_OP_ADD;
    }
}

// D3DCMP_NEVER 0x200 to ALWAYS 0x207: VkCompareOp has the same order, and the shaders take the same numbers
uint32_t CmpIndex(uint32_t v) { return v >= 0x200 && v <= 0x207 ? v - 0x200 : 7; }
VkCompareOp Cmp(uint32_t v) { return VkCompareOp(CmpIndex(v)); }

VkStencilOp StencilOp(uint32_t v) {
    switch (v) {
        case 0: return VK_STENCIL_OP_ZERO;
        case 0x1E01: return VK_STENCIL_OP_REPLACE;
        case 0x1E02: return VK_STENCIL_OP_INCREMENT_AND_CLAMP;
        case 0x1E03: return VK_STENCIL_OP_DECREMENT_AND_CLAMP;
        case 0x150A: return VK_STENCIL_OP_INVERT;
        case 0x8507: return VK_STENCIL_OP_INCREMENT_AND_WRAP;
        case 0x8508: return VK_STENCIL_OP_DECREMENT_AND_WRAP;
        default: return VK_STENCIL_OP_KEEP;
    }
}

VkSamplerAddressMode Address(uint32_t v) {
    switch (v) {
        case 2: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        case 3: case 5: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        case 4: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        default: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    }
}

// the input assembler's formats the SDK's vertex.cpp names
VkFormat VertexFormat(uint32_t dxgi) {
    switch (dxgi) {
        case DXGI_FORMAT_R32G32B32A32_FLOAT: return VK_FORMAT_R32G32B32A32_SFLOAT;
        case DXGI_FORMAT_R32G32B32_FLOAT: return VK_FORMAT_R32G32B32_SFLOAT;
        case DXGI_FORMAT_R32G32_FLOAT: return VK_FORMAT_R32G32_SFLOAT;
        case DXGI_FORMAT_R32_FLOAT: return VK_FORMAT_R32_SFLOAT;
        case DXGI_FORMAT_R32_UINT: return VK_FORMAT_R32_UINT;
        case DXGI_FORMAT_R16G16B16A16_SNORM: return VK_FORMAT_R16G16B16A16_SNORM;
        case DXGI_FORMAT_R16G16B16A16_SINT: return VK_FORMAT_R16G16B16A16_SINT;
        case DXGI_FORMAT_R16G16_SNORM: return VK_FORMAT_R16G16_SNORM;
        case DXGI_FORMAT_R16G16_SINT: return VK_FORMAT_R16G16_SINT;
        case DXGI_FORMAT_R16_SNORM: return VK_FORMAT_R16_SNORM;
        case DXGI_FORMAT_R16_SINT: return VK_FORMAT_R16_SINT;
        case DXGI_FORMAT_R8G8B8A8_UNORM: return VK_FORMAT_R8G8B8A8_UNORM;
        case DXGI_FORMAT_R8G8_UNORM: return VK_FORMAT_R8G8_UNORM;
        case DXGI_FORMAT_R8_UNORM: return VK_FORMAT_R8_UNORM;
        case DXGI_FORMAT_B8G8R8A8_UNORM: return VK_FORMAT_B8G8R8A8_UNORM;
        default: return VK_FORMAT_R32G32B32A32_SFLOAT;
    }
}

// ---- DXT on the CPU, for GPUs without BC textures (most phones)

void Rgb565(uint16_t c, uint8_t* bgr) {
    bgr[2] = uint8_t((c >> 11) * 255 / 31);
    bgr[1] = uint8_t(((c >> 5) & 63) * 255 / 63);
    bgr[0] = uint8_t((c & 31) * 255 / 31);
}

// one 4x4 block's colours, BGRA, out 16 x 4 bytes; dxt1 alpha for the 3 colour mode
void ColourBlock(const uint8_t* b, bool dxt1, uint8_t* out) {
    uint16_t c0 = uint16_t(b[0] | b[1] << 8), c1 = uint16_t(b[2] | b[3] << 8);
    uint8_t pal[4][4] = {};
    Rgb565(c0, pal[0]);
    Rgb565(c1, pal[1]);
    for (int i = 0; i < 4; i++) pal[i][3] = 255;
    for (int k = 0; k < 3; k++) {
        if (c0 > c1 || !dxt1) {
            pal[2][k] = uint8_t((2 * pal[0][k] + pal[1][k]) / 3);
            pal[3][k] = uint8_t((pal[0][k] + 2 * pal[1][k]) / 3);
        } else {
            pal[2][k] = uint8_t((pal[0][k] + pal[1][k]) / 2);
            pal[3][k] = 0;
        }
    }
    if (dxt1 && c0 <= c1) pal[3][3] = 0;
    uint32_t bits = uint32_t(b[4] | b[5] << 8 | b[6] << 16 | uint32_t(b[7]) << 24);
    for (int i = 0; i < 16; i++) std::memcpy(out + i * 4, pal[(bits >> (i * 2)) & 3], 4);
}

// a level of DXT1, 3 or 5 blocks (bw x bh per slice, row_pitch bytes a block row) into w x h BGRA texels
void DecodeDxt(Host host, const std::vector<uint8_t>& in, uint32_t row_pitch, uint32_t w, uint32_t h, uint32_t z,
               std::vector<uint8_t>& out) {
    uint32_t block = host == Host::BC1 ? 8 : 16;
    uint32_t bw = std::max(1u, (w + 3) / 4), bh = std::max(1u, (h + 3) / 4);
    out.assign(size_t(w) * h * z * 4, 0);
    uint8_t px[64];
    for (uint32_t s = 0; s < z; s++)
        for (uint32_t by = 0; by < bh; by++)
            for (uint32_t bx = 0; bx < bw; bx++) {
                size_t at = (size_t(s) * bh + by) * row_pitch + size_t(bx) * block;
                if (at + block > in.size()) continue;
                const uint8_t* b = &in[at];
                ColourBlock(host == Host::BC1 ? b : b + 8, host == Host::BC1, px);
                if (host == Host::BC2) {
                    for (int i = 0; i < 16; i++) px[i * 4 + 3] = uint8_t(((b[i / 2] >> ((i & 1) * 4)) & 15) * 17);
                } else if (host == Host::BC3) {
                    uint8_t a[8] = {b[0], b[1]};
                    if (a[0] > a[1]) {
                        for (int i = 1; i < 7; i++) a[i + 1] = uint8_t(((7 - i) * a[0] + i * a[1]) / 7);
                    } else {
                        for (int i = 1; i < 5; i++) a[i + 1] = uint8_t(((5 - i) * a[0] + i * a[1]) / 5);
                        a[6] = 0;
                        a[7] = 255;
                    }
                    uint64_t bits = 0;
                    for (int i = 0; i < 6; i++) bits |= uint64_t(b[2 + i]) << (8 * i);
                    for (int i = 0; i < 16; i++) px[i * 4 + 3] = a[(bits >> (3 * i)) & 7];
                }
                for (uint32_t y = 0; y < 4 && by * 4 + y < h; y++)
                    for (uint32_t x = 0; x < 4 && bx * 4 + x < w; x++)
                        std::memcpy(&out[((size_t(s) * h + by * 4 + y) * w + bx * 4 + x) * 4], px + (y * 4 + x) * 4, 4);
            }
}

// ---- device memory: 64 MB blocks per memory type, first fit inside them; big allocations get their own

class Allocator {
public:
    struct Alloc {
        VkDeviceMemory mem = VK_NULL_HANDLE;
        VkDeviceSize off = 0, size = 0;
        uint8_t* map = nullptr;
        int block = -1;  // -1: memory of its own
    };

    void Init(VkPhysicalDevice pd, VkDevice dev) {
        dev_ = dev;
        vkGetPhysicalDeviceMemoryProperties(pd, &props_);
    }

    bool Get(const VkMemoryRequirements& r, VkMemoryPropertyFlags want, VkMemoryPropertyFlags nice, bool linear, Alloc& out) {
        int type = Type(r.memoryTypeBits, want | nice);
        if (type < 0) type = Type(r.memoryTypeBits, want);
        if (type < 0) return false;
        bool host = props_.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
        std::lock_guard lock(m_);
        if (r.size > kBlock / 4) {
            out = {};
            if (!Allocate(uint32_t(type), r.size, out.mem)) return false;
            out.size = r.size;
            if (host) vkMapMemory(dev_, out.mem, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&out.map));
            return true;
        }
        for (size_t i = 0; i < blocks_.size(); i++) {
            Block& b = blocks_[i];
            if (b.type != uint32_t(type) || b.linear != linear) continue;
            if (Carve(b, r, out)) {
                out.block = int(i);
                return true;
            }
        }
        Block b;
        b.type = uint32_t(type);
        b.linear = linear;
        if (!Allocate(b.type, kBlock, b.mem)) return false;
        if (host) vkMapMemory(dev_, b.mem, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&b.map));
        b.free[0] = kBlock;
        blocks_.push_back(std::move(b));
        Carve(blocks_.back(), r, out);
        out.block = int(blocks_.size() - 1);
        return true;
    }

    void Free(Alloc& a) {
        if (!a.mem) return;
        std::lock_guard lock(m_);
        if (a.block < 0) {
            vkFreeMemory(dev_, a.mem, nullptr);
        } else {
            auto& free = blocks_[size_t(a.block)].free;
            auto it = free.emplace(a.off, a.size).first;
            if (auto next = std::next(it); next != free.end() && it->first + it->second == next->first) {
                it->second += next->second;
                free.erase(next);
            }
            if (it != free.begin()) {
                auto prev = std::prev(it);
                if (prev->first + prev->second == it->first) {
                    prev->second += it->second;
                    free.erase(it);
                }
            }
        }
        a = {};
    }

private:
    static constexpr VkDeviceSize kBlock = 64ull << 20;
    struct Block {
        VkDeviceMemory mem = VK_NULL_HANDLE;
        uint32_t type = 0;
        bool linear = false;
        uint8_t* map = nullptr;
        std::map<VkDeviceSize, VkDeviceSize> free;  // offset to size
    };

    int Type(uint32_t bits, VkMemoryPropertyFlags want) const {
        for (uint32_t i = 0; i < props_.memoryTypeCount; i++)
            if ((bits >> i & 1) && (props_.memoryTypes[i].propertyFlags & want) == want) return int(i);
        return -1;
    }

    bool Allocate(uint32_t type, VkDeviceSize size, VkDeviceMemory& mem) {
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = size;
        ai.memoryTypeIndex = type;
        own_type_ = type;
        if (vkAllocateMemory(dev_, &ai, nullptr, &mem) == VK_SUCCESS) return true;
        LOGE("vulkan: out of device memory (%llu bytes)", (unsigned long long)size);
        return false;
    }

    bool Carve(Block& b, const VkMemoryRequirements& r, Alloc& out) {
        for (auto it = b.free.begin(); it != b.free.end(); ++it) {
            VkDeviceSize o = it->first, s = it->second;
            VkDeviceSize at = (o + r.alignment - 1) / r.alignment * r.alignment;
            if (at + r.size > o + s) continue;
            b.free.erase(it);
            if (at > o) b.free[o] = at - o;
            if (at + r.size < o + s) b.free[at + r.size] = o + s - at - r.size;
            out.mem = b.mem;
            out.off = at;
            out.size = r.size;
            out.map = b.map ? b.map + at : nullptr;
            return true;
        }
        return false;
    }

    VkDevice dev_ = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties props_{};
    std::vector<Block> blocks_;
    uint32_t own_type_ = 0;
    std::mutex m_;
};

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;    // sampled: every level, a depth image's depth alone
    VkImageView attach = VK_NULL_HANDLE;  // as a render target: level 0, depth and stencil
    Allocator::Alloc mem;
    VkFormat fmt = VK_FORMAT_UNDEFINED;
    uint32_t w = 1, h = 1, d = 1, layers = 1, levels = 1;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    bool depth = false, stencil = false;
    VkImageAspectFlags pending = 0;  // a whole clear left for the next rendering on it to load (ClearTarget)
    VkClearValue clear{};
    explicit operator bool() const { return image != VK_NULL_HANDLE; }
};

struct Buffer {
    VkBuffer buf = VK_NULL_HANDLE;
    Allocator::Alloc mem;
};

// a console surface the renderer draws into
struct Target {
    Image img;
    bool depth = false;
    uint32_t gw = 0, gh = 0, w = 0, h = 0;
    uint32_t data = 0, bytes = 0;
    uint64_t epoch = 0, sig = 0;  // last lock seen, guest memory as last matched
    bool drawn = false;           // the GPU wrote it since the last readback
    bool cube_face = false;       // 0.2.9: a face of a cube sampled as one (BindCubeTargets): the car's reflection
    bool shadow_map = false;      // 2026-12-17: sampled by the shadows' 2x multiply draw (DST_COLOR, SRC_COLOR): a shadow map, not the ground's reflection map
    uint64_t writes = 0;          // draws, clears and copies into it: a cube of targets copies faces that moved on
    std::vector<uint8_t> read;    // what Sync left in guest memory
    Image fb;                     // copy read by draws that sample the target they render to
};

// a cube whose faces are targets (the game's car reflection, six 128x128 faces drawn each frame), copied together
struct CubeOfTargets {
    Image img;
    uint64_t writes[6] = {};  // each face's Target::writes when last copied
};

struct Tex {
    Image img;
    TextureDesc d;
    VkFormat fmt = VK_FORMAT_UNDEFINED;
    bool decode = false;  // DXT decoded on the CPU
    uint8_t pack = 0;     // 0.2.8: the decoded DXT1 packed to 16 bits on the CPU: 1 = R5G6B5 (opaque), 2 = A1R5G5B5 (1-bit alpha); 0 = BGRA
    bool max_q = false;   // 0.2.8: made at GRAPHICS QUALITY MAX (full 8-bit BGRA), the texture is made again when that changes
    uint32_t levels = 1;
    uint64_t sig = 0;     // sampled, every frame it is drawn
    uint64_t whole = 0;   // all of it, every few frames (BindGuestTexture)
    uint8_t calm = 0;     // whole hashes in a row that found it the same
    uint64_t frame = 0;
    uint64_t palette = 0;
    uint64_t hudfull = 0;  // 0.2.0.devbug: the P8 texture's content hashed whole, last time it was drawn (HUD LOG on only)
};

struct PsoKey {
    uint64_t vs;
    uint64_t ps;
    uint32_t regs;
    uint32_t topo;  // Topology, strip at bit 4
    uint32_t has_rt;
    uint32_t has_ds;
    uint32_t elements[16];  // per register: DXGI format, buffer << 8, offset << 16
    uint32_t strides[16];
    uint32_t buffers;
    uint32_t blend, src, dst, op, wmask;
    uint32_t zen, zwrite, zfunc;
    uint32_t sten, sfunc, smask, swmask, sfail, szfail, spass;
    uint32_t cull, ccw, fill;
    int32_t zbias;
    float zslope;
    uint32_t rtfmt;
};

struct BlitOptions {
    bool gamma = false;
    bool alpha = false;
    uint32_t taps = 1;
    float mul = 1;
    bool over = false;  // premultiplied over the target, which keeps its alpha
};

struct DrawTextures {
    TexInfo info[4];
    VkImageView view[4] = {};
    VkFormat fmt[4] = {};
    uint32_t levels[4] = {1, 1, 1, 1};
    bool rt[4] = {};
    float k[4] = {1, 1, 1, 1};
    float wide[4] = {};
    bool blur[4] = {};
    bool small = false;  // a stage reads a target smaller than the frame
};

struct DrawShaders {
    bool prog = false;
    bool fixed_transform = false;
    FixedKey fk;
    uint64_t vkey = 0, vh = 0, pkey = 0, ph = 0;
    VkShaderModule vs = VK_NULL_HANDLE, ps = VK_NULL_HANDLE;
};

struct GuestExtent {
    uint32_t w, h;
};

// ---- what the console's state asks of a draw

void ReplaceOnce(std::string& src, const std::string& from, const std::string& to) {
    size_t at = src.find(from);
    if (at != std::string::npos) src.replace(at, from.size(), to);
}

// 2026-12-18 (HUD 4:3): screen-space draws (the game's 2D layer, XYZRHW) in a 4:3 target are squeezed toward the middle by
// DrawConstants::ext.x (1 = off), so the HUD keeps its 4:3 shape when the frame is stretched to the screen. Vertices on the
// target's far edges (x within 0.4% of either side: fades, full screen passes, backgrounds) stay put, so those still cover the frame.
// Not for targets that are not 4:3 (shadow maps, cubes). always2d: the draw is XYZRHW (every vertex is screen space).
std::string HudSqueeze(std::string src, bool always2d) {
    ReplaceOnce(src, "    precise float4 p = oPos;\n",
                std::string("    precise float4 p = oPos;\n    bool scr2d = ") + (always2d ? "true" : "(ext.y > 1.5 || oPos.w == 0 || (ext.y > 0 && oPos.w == 1))") + ";\n");
    ReplaceOnce(src, "    q.y = 1 - p.y * 2 / surf.y;\n",
                "    q.y = 1 - p.y * 2 / surf.y;\n"
                "    if (ext.x > 0 && ext.x < 1 && scr2d && abs(surf.x * 3 - surf.y * 4) < 1 && p.x > surf.x * 0.004 && p.x < surf.x * 0.996) q.x *= ext.x;\n");
    return src;
}

// 0.1.4 (HUD 4:3, jalur fixed-function): HUD yang digambar tanpa XYZRHW dan tanpa program vertex (matriks proyeksi ortografis, w = 1)
// tidak tersentuh HudSqueeze (hanya program vertex dan XYZRHW). Di sini x klip dipampatkan ke tengah dengan alasan yang sama: hanya bila draw
// tanpa depth test/write (ext.y), proyeksi ortografis (w = 1), target 4:3, dan titiknya tidak di tepi (|x| < 0,992 w) supaya fade dan latar tetap penuh.
std::string HudSqueezeClip(std::string src) {
    ReplaceOnce(src, "    o.pos = cp;\n",
                "    if (ext.x > 0 && ext.x < 1 && ext.y > 0 && (ext.y > 1.5 || abs(cp.w - 1) < 1e-4) && abs(surf.x * 3 - surf.y * 4) < 1 && abs(cp.x) < 0.992 * cp.w) cp.x *= ext.x;\n"
                "    o.pos = cp;\n");
    return src;
}

// the squeeze factor now: the HUD's own shape (touch::HudAspect, bawaan 16:9; layout.toml hud_aspect) over the frame's shape, in menus and
// in a match (0.2.9, diambil dari FIFA Street pertama 0.1.45; tidak lagi lewat InMatch). Mati bila hud_aspect >= bentuk bingkai (mis. 2.5).
float HudSqueezeFactor() {
    // Burnout 3: squeeze 2D warisan FIFA Street dimatikan. InMatch() tidak mengenali game ini, sehingga semua draw di
    // target 4:3 (termasuk adegan 3D dan pass layar penuh) ikut dimampatkan.
    return 1.0f;
}

// the game's 2D layer leaves oPos.w at 0: screen space, drawn with w = 1 as XYZRHW is
std::string VertexProgram(const VertexShader& vs, uint16_t regs, uint64_t decode) {
    std::string src = VertexProgramHlsl(vs.program, regs, decode);
    ReplaceOnce(src, "    p.w = magclamp(p.w);\n", "    p.w = p.w == 0 ? 1 : magclamp(p.w);\n");
    return HudSqueeze(std::move(src), false);
}

// a point list writes its size: Vulkan leaves it undefined otherwise; empty when the source has no main to wrap
std::string PointsHlsl(const std::string& src) {
    size_t at = src.find("VOut main(");
    if (at == std::string::npos) return {};
    size_t p = at + 10, sp = src.find(' ', p);
    std::string type = src.substr(p, sp - p);
    // the module's entry point is named main: the program's own main goes by another name
    std::string out = src;
    out.replace(at, 10, "VOut vs_body(");
    return out + "\nVOut main_points(" + type + " i, out float psize : PSIZE) { psize = 1; return vs_body(i); }\n";
}

bool UnitTexcoords(const Assembled& a) {
    constexpr float kLo = -1e-4f, kHi = 1.0001f;
    constexpr uint32_t kSmallDrawVertices = 4096;
    if (!a.vertices.empty() || !a.vertex_count || a.vertex_count > kSmallDrawVertices) return false;
    bool any = false;
    for (int r = 0; r < 16; r++) {
        const VertexElement& e = a.elements[size_t(r)];
        if (!(a.regs >> r & 1) || e.format != DXGI_FORMAT_R32G32_FLOAT) continue;
        const VertexBuffer& vb = a.buffers[e.buffer];
        if (!vb.src || !vb.stride || uint64_t(a.vertex_count) * vb.stride > vb.bytes) return false;
        for (uint32_t v = 0; v < a.vertex_count; v++) {
            float uv[2];
            std::memcpy(uv, vb.src + size_t(v) * vb.stride + e.offset, sizeof(uv));
            if (!(uv[0] >= kLo && uv[0] <= kHi && uv[1] >= kLo && uv[1] <= kHi)) return false;
        }
        any = true;
    }
    return any;
}

constexpr uint32_t kTaddressWrap = 1;
constexpr uint32_t kTaddressClamp = 3;

bool AnyStageWraps(const State& s) {
    for (const auto& t : s.tss)
        if (t[kTssAddressU] == kTaddressWrap || t[kTssAddressV] == kTaddressWrap) return true;
    return false;
}

constexpr uint32_t kFmtD16 = 0x2C;
constexpr uint32_t kFmtLinD16 = 0x30;
uint8_t ShadowDepthKind(uint32_t format) { return format == kFmtD16 || format == kFmtLinD16 ? 2 : 1; }

uint32_t GuestPitch(uint32_t width) { return (width * 4 + 63) & ~63u; }

constexpr uint32_t kSigWholeMax = 65536;
constexpr uint32_t kSigSamples = 64;
constexpr uint32_t kSigSampleBytes = 64;

// whole up to whole_max bytes, else sampled
uint64_t MemSig(uint32_t data, uint32_t total, uint32_t whole_max = kSigWholeMax) {
    const uint8_t* p = static_cast<const uint8_t*>(kernel::HostPtr(data));
    uint64_t sig = Hash(&total, sizeof(total));
    if (total <= whole_max) return Hash(p, total, sig);
    for (uint32_t i = 0; i < kSigSamples; i++) {
        const uint8_t* sample = p + uint64_t(total - kSigSampleBytes) * i / (kSigSamples - 1);
        sig = Hash(sample, kSigSampleBytes, sig);
    }
    return sig;
}

bool Changed(const Target& t) {
    if (t.drawn || t.read.empty()) return false;
    uint32_t row = t.gw * 4, pitch = GuestPitch(t.gw);
    const uint8_t* p = static_cast<const uint8_t*>(kernel::HostPtr(t.data));
    for (uint32_t y = 0; y < t.gh; y++)
        if (std::memcmp(p + size_t(y) * pitch, &t.read[size_t(y) * row], row)) return true;
    return false;
}

bool LatchCpuWrite(Target& t) {
    uint64_t e = DirtyEpoch(t.data);
    if (e <= t.epoch) return false;
    t.epoch = e;
    uint64_t sig = MemSig(t.data, t.bytes);
    if (sig == t.sig && !Changed(t)) return false;
    t.sig = sig;
    return true;
}

std::vector<uint8_t> LatchCpuChanges(Target& t) {
    std::vector<uint8_t> px(t.read.size(), 0);
    uint32_t guest_pitch = GuestPitch(t.gw);
    const uint8_t* guest = static_cast<const uint8_t*>(kernel::HostPtr(t.data));
    for (uint32_t y = 0; y < t.gh; y++)
        for (uint32_t x = 0; x < t.gw; x++) {
            const uint8_t* c = guest + size_t(y) * guest_pitch + x * 4;
            size_t i = (size_t(y) * t.gw + x) * 4;
            if (!std::memcmp(c, &t.read[i], 4)) continue;
            std::memcpy(&t.read[i], c, 4);
            std::memcpy(&px[i], c, 3);
            px[i + 3] = 255;
        }
    return px;
}

TexKind TextureKind(const TextureDesc& d) {
    if (d.cube) return kTexCube;
    if (d.depth > 1) return kTex3D;
    return kTex2D;
}

bool SameTexture(const Tex& tx, const TextureDesc& d) {
    return tx.img && tx.d.format == d.format && tx.d.width == d.width && tx.d.height == d.height &&
           tx.d.depth == d.depth && tx.d.levels == d.levels && tx.d.cube == d.cube && tx.d.pitch == d.pitch;
}

// 0.2.8: does a DXT1 texture (all its levels, as the guest holds them) use the 1-bit alpha? A block with colour0 <= colour1 draws
// its index 3 as transparent black. No data: assume it does (the safe format)
bool Bc1HasAlpha(const uint8_t* p, uint32_t n) {
    if (!p) return true;
    for (uint32_t i = 0; i + 8 <= n; i += 8) {
        const uint32_t c0 = p[i] | p[i + 1] << 8, c1 = p[i + 2] | p[i + 3] << 8;
        if (c0 > c1) continue;
        const uint32_t bits = uint32_t(p[i + 4]) | uint32_t(p[i + 5]) << 8 | uint32_t(p[i + 6]) << 16 | uint32_t(p[i + 7]) << 24;
        if (bits & (bits >> 1) & 0x55555555u) return true;
    }
    return false;
}

struct StagePalette {
    uint32_t colours[256] = {};
    uint32_t va = 0;
    uint64_t hash = 0;
};

void ReadStagePalette(const State& s, int stage, const TextureDesc& d, StagePalette& palette) {
    constexpr uint32_t kFmtP8 = 0x0B, kPaletteCommon = 0, kPaletteData = 4, kPaletteSizeShift = 30;
    if (d.format != kFmtP8 || !s.palettes[size_t(stage)]) return;
    uint32_t header = s.palettes[size_t(stage)];
    palette.va = mem::VirtualFromPhysical(kernel::R32(header + kPaletteData));
    uint32_t size_code = kernel::R32(header + kPaletteCommon) >> kPaletteSizeShift;
    size_t bytes = (std::size(palette.colours) >> size_code) * sizeof(uint32_t);
    std::memcpy(palette.colours, kernel::HostPtr(palette.va), bytes);
    palette.hash = Hash(palette.colours, sizeof(palette.colours));
}

constexpr uint32_t kTexfLinear = 2;
constexpr uint32_t kTexfAnisotropic = 3;

uint32_t SimpleState(const State& s, uint32_t method) { return s.simple[method >> 2]; }

DrawShaders ClassifyShaders(const State& s, const Assembled& a) {
    DrawShaders sh;
    sh.prog = (s.vs_handle & 1) && s.vs && !s.vs->program.empty();
    sh.fixed_transform = !sh.prog && !a.pretransformed;
    if (!sh.prog) sh.fk = MakeFixedKey(s);
    return sh;
}

void EnsureProgramHash(const State& s) {
    if (!s.vs->hash) s.vs->hash = Hash(s.vs->program.data(), s.vs->program.size() * 4) | 1;
}

constexpr uint64_t kDeclarationSalt = 0x10000;
constexpr uint64_t kPretransformedSalt = 0x5A5A;
constexpr uint64_t kPointsSalt = 0x9017;
constexpr uint64_t kHudSqueezeSalt = 0x4855443436ull;  // 0.1.4: vertex shaders with the HUD squeeze (now also the fixed function ortho path)
constexpr uint64_t kPixelKeySalt = 0x9E3779B97F4A7C15ull;

uint64_t VertexKey(const State& s, const Assembled& a, const DrawShaders& sh) {
    uint64_t seed = sh.prog ? s.vs->hash ^ a.regs : Hash(&s.vs_handle, 4, a.regs | kDeclarationSalt);
    uint64_t vkey = Hash(&a.decode, 8, seed);
    if (!sh.prog && a.pretransformed) vkey ^= kPretransformedSalt;
    if (!sh.prog) vkey = Hash(&sh.fk, sizeof(sh.fk), vkey);
    if (a.topology == Topology::Points) vkey ^= kPointsSalt;
    return vkey ^ kHudSqueezeSalt;
}

std::string VertexHlsl(const State& s, const Assembled& a, const DrawShaders& sh) {
    if (sh.prog) return VertexProgram(*s.vs, a.regs, a.decode);
    std::string src = FixedVertexHlsl(a.regs, a.pretransformed, a.decode, sh.fk);
    return a.pretransformed ? HudSqueeze(std::move(src), true) : HudSqueezeClip(std::move(src));
}

void KeyBlend(const State& s, PsoKey& k) {
    k.blend = SimpleState(s, kMBlendEnable) != 0;
    if (k.blend) {
        k.src = SimpleState(s, kMSrcBlend);
        k.dst = SimpleState(s, kMDestBlend);
        k.op = SimpleState(s, kMBlendOp);
    }
    uint32_t cw = SimpleState(s, kMColorWriteEnable);
    // console ARGB bytes to Vulkan's RGBA bits
    k.wmask = ((cw >> 16) & 1) | ((cw >> 8) & 1) << 1 | (cw & 1) << 2 | ((cw >> 24) & 1) << 3;
}

void KeyRasterizer(const State& s, const Assembled& a, PsoKey& k) {
    constexpr uint32_t kCullCw = 0x900;
    uint32_t cull = s.rs[kRsCullMode];
    k.cull = cull != 0 && a.topology == Topology::Triangles;
    k.ccw = cull == kCullCw;
    k.fill = s.rs[kRsFillMode];
}

constexpr float kAlphaTestAlways = 7.0f;
constexpr uint32_t kBlendOne = 1;  // D3DBLEND_ONE

void FillFogConstants(const State& s, DrawConstants& c) {
    if (!s.rs[kRsFogEnable]) return;
    c.fog[0] = Bits(s.rs[kRsFogStart]);
    c.fog[1] = Bits(s.rs[kRsFogEnd]);
    c.fog[2] = Bits(s.rs[kRsFogDensity]);
    // D3DFOG_NONE with fog on is vertex fog: a vertex program's oFog is the factor (4, sdk/runtime/gpu/shaders.cpp)
    c.fog[3] = s.rs[kRsFogTableMode] ? float(s.rs[kRsFogTableMode]) : 4.0f;
}

void FillSurfaceConstants(const State& s, GuestExtent size, DrawConstants& c) {
    c.surf[0] = float(size.w);
    c.surf[1] = float(size.h);
    c.surf[2] = 1.0f / s.zscale;
    Color(s.rs[kRsFogColor], c.fog_color);
    c.misc[0] = float(SimpleState(s, kMAlphaRef) & 0xFF);
    c.misc[1] = SimpleState(s, kMAlphaTestEnable) ? float(CmpIndex(SimpleState(s, kMAlphaFunc))) : kAlphaTestAlways;
    c.misc[2] = float(CmpIndex(s.rs[kRsShadowFunc]));
    c.misc[3] = s.rs[kRsSpecularEnable] ? 1.0f : 0.0f;
}

void FillCombinerConstants(const State& s, DrawConstants& c) {
    for (int i = 0; i < 8; i++) {
        Color(SimpleState(s, kMPsConstant0 + i * 4), c.pc[i * 2]);
        Color(SimpleState(s, kMPsConstant1 + i * 4), c.pc[i * 2 + 1]);
    }
    Color(SimpleState(s, kMPsFinalConstant0), c.pc[16]);
    Color(SimpleState(s, kMPsFinalConstant1), c.pc[17]);
    Color(s.rs[kRsTextureFactor], c.tfactor);
}

constexpr float kGlowBoxTexels = 3.0f;
constexpr float kBlurTapTexels = 7.0f / 6;

void FillTexelConstants(int i, const TextureDesc& d, const DrawTextures& stages, DrawConstants& c) {
    c.texsize[i][0] = float(d.width);
    c.texsize[i][1] = float(d.height);
    // the console samples pixels at integer positions, the host half a pixel on: targets are read half a texel back
    if (!stages.rt[i]) return;
    float k = stages.k[i];
    c.texsize[i][2] = -0.5f / (float(d.width) * k);
    c.texsize[i][3] = -0.5f / (float(d.height) * k);
    if (stages.wide[i] > 0) {
        bool blur = stages.blur[i];
        float fw = blur ? kBlurTapTexels : kGlowBoxTexels;
        float per_texel = blur ? 1.0f : 0.5f;
        float n = std::ceil(fw * stages.wide[i] * per_texel);
        c.spread[i][0] = fw / (n * float(d.width) * k);
        c.spread[i][1] = fw / (n * float(d.height) * k);
        c.spread[i][2] = n;
    }
}

void FillTextureConstants(const State& s, const DrawTextures& stages, DrawConstants& c) {
    for (int i = 0; i < 4; i++) {
        TextureDesc d;
        if (s.textures[size_t(i)] && Describe(s.textures[size_t(i)], d)) FillTexelConstants(i, d, stages, c);
        const auto& t = s.tss[size_t(i)];
        c.bump[i][0] = Bits(t[kTssBumpEnvMat00]);
        c.bump[i][1] = Bits(t[kTssBumpEnvMat01]);
        c.bump[i][2] = Bits(t[kTssBumpEnvMat10]);
        c.bump[i][3] = Bits(t[kTssBumpEnvMat11]);
        c.bumpl[i][0] = Bits(t[kTssBumpEnvLScale]);
        c.bumpl[i][1] = Bits(t[kTssBumpEnvLOffset]);
    }
}

void MatMul(const float* x, const float* y, float* o) {
    for (int r = 0; r < 4; r++)
        for (int col = 0; col < 4; col++)
            o[r * 4 + col] = x[r * 4] * y[col] + x[r * 4 + 1] * y[4 + col] + x[r * 4 + 2] * y[8 + col] +
                             x[r * 4 + 3] * y[12 + col];
}

void Transpose(const float* m, float* o) {
    for (int r = 0; r < 4; r++)
        for (int col = 0; col < 4; col++) o[col * 4 + r] = m[r * 4 + col];
}

void InverseTranspose3x3(const float* wv, float* n) {
    float det = wv[0] * (wv[5] * wv[10] - wv[6] * wv[9]) - wv[1] * (wv[4] * wv[10] - wv[6] * wv[8]) +
                wv[2] * (wv[4] * wv[9] - wv[5] * wv[8]);
    float id = det != 0 ? 1.0f / det : 0.0f;
    for (int r = 0; r < 3; r++)
        for (int col = 0; col < 3; col++) {
            int r1 = (r + 1) % 3, r2 = (r + 2) % 3, c1 = (col + 1) % 3, c2 = (col + 2) % 3;
            n[r * 4 + col] = (wv[r1 * 4 + c1] * wv[r2 * 4 + c2] - wv[r1 * 4 + c2] * wv[r2 * 4 + c1]) * id;
        }
}

constexpr size_t kTsView = 2;
constexpr size_t kTsProjection = 3;
constexpr size_t kTsTexture0 = 16;
constexpr size_t kTsWorld = 256;

void FillTransformConstants(const State& s, GuestExtent size, DrawConstants& c) {
    float wv[16], wvp[16];
    MatMul(s.transforms[kTsWorld].data(), s.transforms[kTsView].data(), wv);
    MatMul(wv, s.transforms[kTsProjection].data(), wvp);
    const auto& v = s.viewport;
    float sx = float(v.w) / size.w, sy = float(v.h) / size.h;
    float ox = (2.0f * v.x + v.w) / size.w - 1, oy = 1 - (2.0f * v.y + v.h) / size.h;
    float vpm[16] = {sx, 0, 0, 0, 0, sy, 0, 0, 0, 0, v.max_z - v.min_z, 0, ox, oy, v.min_z, 1};
    float full[16];
    MatMul(wvp, vpm, full);
    Transpose(full, c.wvp);
    Transpose(wv, c.wv);
    float n[16] = {};
    InverseTranspose3x3(wv, n);
    Transpose(n, c.wvn);
    for (int t = 0; t < 4; t++) Transpose(s.transforms[kTsTexture0 + size_t(t)].data(), c.tm[t]);
}

void LightToView(const std::array<uint32_t, 26>& l, const float* vm, float (&o)[7][4]) {
    float f[26];
    std::memcpy(f, l.data(), sizeof(f));
    for (int j = 0; j < 4; j++) {
        o[0][j] = f[1 + j];
        o[1][j] = f[5 + j];
        o[2][j] = f[9 + j];
    }
    const float* pos = f + 13;
    const float* dir = f + 16;
    for (int j = 0; j < 3; j++) {
        o[3][j] = pos[0] * vm[j] + pos[1] * vm[4 + j] + pos[2] * vm[8 + j] + vm[12 + j];
        o[4][j] = dir[0] * vm[j] + dir[1] * vm[4 + j] + dir[2] * vm[8 + j];
    }
    o[3][3] = f[19];
    o[4][3] = f[20];
    o[5][0] = f[21];
    o[5][1] = f[22];
    o[5][2] = f[23];
    o[6][0] = std::cos(f[24] * 0.5f);
    o[6][1] = std::cos(f[25] * 0.5f);
}

void FillLightConstants(const State& s, const FixedKey& fk, DrawConstants& c) {
    std::memcpy(c.mat, s.material.data(), sizeof(float) * 16);
    c.mat[4][0] = s.material[16];
    Color(s.rs[kRsAmbient], c.amb);
    const float* vm = s.transforms[kTsView].data();
    for (int i = 0; i < 8; i++)
        if ((fk.types >> (i * 2)) & 3) LightToView(s.lights[size_t(i)], vm, c.lt[i]);
}

struct GuestRect {
    int32_t left, top, right, bottom;
};
GuestRect ReadGuestRect(uint32_t rects, uint32_t i) {
    uint32_t r = rects + i * 16;
    return {int32_t(kernel::R32(r)), int32_t(kernel::R32(r + 4)), int32_t(kernel::R32(r + 8)),
            int32_t(kernel::R32(r + 12))};
}
void ReadGuestPoint(uint32_t points, uint32_t i, int32_t& x, int32_t& y) {
    x = int32_t(kernel::R32(points + i * 8));
    y = int32_t(kernel::R32(points + i * 8 + 4));
}
uint32_t ScaleUnsigned(int32_t v, float sc) { return uint32_t(uint32_t(v) * sc); }

uint64_t TargetMapKey(uint32_t data, bool depth) { return uint64_t(data) << 1 | (depth ? 1 : 0); }

// ---- layouts: the stages and accesses an image's layout stands for

void LayoutMasks(VkImageLayout l, VkPipelineStageFlags& st, VkAccessFlags& ac) {
    switch (l) {
        case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
            st = VK_PIPELINE_STAGE_TRANSFER_BIT;
            ac = VK_ACCESS_TRANSFER_WRITE_BIT;
            break;
        case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
            st = VK_PIPELINE_STAGE_TRANSFER_BIT;
            ac = VK_ACCESS_TRANSFER_READ_BIT;
            break;
        case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
            st = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
            ac = VK_ACCESS_SHADER_READ_BIT;
            break;
        case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
            st = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            ac = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            break;
        case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
            st = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
            ac = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            break;
        case VK_IMAGE_LAYOUT_PRESENT_SRC_KHR:
            st = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
            ac = 0;
            break;
        default:
            st = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
            ac = 0;
            break;
    }
}

bool HasStencil(VkFormat f) {
    return f == VK_FORMAT_D24_UNORM_S8_UINT || f == VK_FORMAT_D32_SFLOAT_S8_UINT || f == VK_FORMAT_D16_UNORM_S8_UINT;
}

class VulkanBackend final : public Backend {
public:
    ~VulkanBackend() override = default;
    bool Init(uint32_t width, uint32_t height) override;
    void Clear(const State& s, uint32_t count, const uint8_t* rects, uint32_t flags, uint32_t color, float z,
               uint32_t stencil) override;
    void Draw(const State& s, uint32_t prim, uint32_t start, uint32_t count, const uint8_t* indices) override;
    void Copy(const Surface& src, const Surface& dst, uint32_t count, uint32_t src_rects, uint32_t dst_points) override;
    void Present(const Surface& front) override;
    void Sync(uint32_t data, uint32_t size) override;
    void SyncLate(uint32_t data) override;
    bool DeliverLate(uint32_t data) override;
    void RecordLate(uint32_t data) override;
    // a replay saved as a video (src/common/video.h): each presented game frame, before the UI, shrunk to the video's
    // size and read back through a ring of buffers; handed to the encoder once the GPU is done with it
    static constexpr uint32_t kCapSlots = 3;
    Image cap_down_;
    Buffer cap_rb_[kCapSlots];
    uint64_t cap_fence_[kCapSlots] = {};
    int64_t cap_us_[kCapSlots] = {};  // each frame's time in the video (video::Stamp)
    uint32_t cap_w_ = 0, cap_h_ = 0, cap_slot_ = 0, cap_deliver_ = 0, cap_pending_ = 0;
    bool cap_active_ = false;
    // a photo (video::TakePhoto): the presented frame at the target's height, widened to the aspect asked, read back
    // once its submit is done, at a later present
    void CapturePhoto(Target* t);
    Image photo_down_;
    Buffer photo_rb_;
    uint64_t photo_fence_ = 0;
    uint32_t photo_w_ = 0, photo_h_ = 0;
    bool photo_pending_ = false;
    void CaptureVideo(Target* t);
    void DeliverVideo(bool wait);
    void Flush() override { if (!gpu_failed_) Submit(true, false); }
    void SetGamma(const uint8_t* ramp) override {
        if (gpu_failed_) return;
        std::memcpy(ramp_, ramp, sizeof(ramp_));
        ramp_dirty_ = true;
    }
    void WaitGpuFrame(uint64_t n);

private:
    struct Frame {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cb = VK_NULL_HANDLE;
        Buffer upload;
        VkDeviceSize used = 0;
        uint64_t value = 0;  // the timeline's value once the GPU is past this frame
        std::vector<Image> images;
        std::vector<Buffer> buffers;
        std::vector<VkDescriptorPool> pools;
        size_t pool_at = 0;  // the descriptor pool sets come from
        // sets kept from frame to frame: the same views and samplers come back every frame, and writing a set was a
        // tenth of the render thread. A view destroyed may have its handle reused, so a set made before is let go
        // (set_gen against view_gen_) and the pools are reset once the GPU is past them (pools_dirty)
        std::unordered_map<uint64_t, VkDescriptorSet> sets;
        uint64_t set_gen = 0;
        bool pools_dirty = false;
        VkSemaphore acquire = VK_NULL_HANDLE;
        VkQueryPool times = VK_NULL_HANDLE;  // the command buffer's start and end on the GPU, for its load
        bool timed = false;                  // submitted with both written
        bool pool_clean = true;              // the pool reset, ready to record; under reset_m_
    };
    struct Alloc {
        VkBuffer buf;
        VkDeviceSize off;
        uint8_t* cpu;
    };
    struct Late {
        Buffer rb[kFrames];
        Image down;
        uint64_t fence[kFrames] = {};
        uint64_t frame[kFrames] = {};
        uint64_t delivered = 0;
        uint32_t gw = 0, gh = 0, next = 0;
    };

    Frame& CurrentFrame() { return frames_[frame_ % kFrames]; }
    VkCommandBuffer Cb() { return CurrentFrame().cb; }

    // A presented frame's pool is reset on a thread of its own once the GPU is past it. Adreno's reset gives the
    // buffer's GPU memory back to the kernel and recording maps it again: a tenth of the render thread in a race.
    // Only with the timeline semaphore: the fence path's wait holds the lock the render thread submits under
    void ResetPools();
    void QueuePoolReset(Frame& f);
    void AwaitPoolReset(Frame& f);
    std::mutex reset_m_;
    std::condition_variable reset_work_cv_;
    std::condition_variable reset_done_cv_;
    std::deque<Frame*> resets_;

    // Init, in order
    bool CreateInstance();
    bool CreateSurface();
    bool PickDevice();
    bool CreateDevice();
    bool CreateSwapchain();
    void DestroySwapchain();
    bool CreateLayouts();
    bool CreateFrames();
    bool CreateFixedImages();
    bool InitUi();

    // memory and objects
    bool CreateImage(Image& im, VkFormat fmt, uint32_t w, uint32_t h, uint32_t d, uint32_t layers, uint32_t levels,
                     VkImageUsageFlags usage, VkImageViewType vt, bool cube = false);
    bool CreateBuffer(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage, bool host);
    void Destroy(Image& im);
    void Destroy(Buffer& b);
    void Retire(Image& im) {
        if (rend_color_ == &im || rend_depth_ == &im) EndRender();
        if (im) CurrentFrame().images.push_back(im);
        im = {};
    }
    void Retire(Buffer& b) {
        if (b.buf) CurrentFrame().buffers.push_back(b);
        b = {};
    }
    Alloc Upload(VkDeviceSize size, VkDeviceSize align = 16);
    Alloc Constants(const void* data, size_t bytes);

    // command recording
    void Begin();
    bool Submit(bool wait, bool present);
    bool WaitValue(uint64_t v);
    uint64_t Completed();
    VkFence SubmitFence(VkResult& result);
    void FailGpu(const char* operation, VkResult result, uint64_t value);
    void PollFences();
    bool ResetFrame(Frame& f);
    void Transition(Image& im, VkImageLayout to);
    void BeginRender(Image* color, Image* depth);
    void EndRender();
    void ApplyFrameRate();
    bool WantFifo() const;
    void FlushClear(Image& im);
    // without dynamic rendering: render passes that only load and store, and framebuffers per pair of views
    VkRenderPass Pass(VkFormat color, VkFormat depth, VkImageAspectFlags clears = 0);
    VkFramebuffer Framebuffer(VkFormat color_fmt, VkFormat depth_fmt, VkImageView color, VkImageView depth,
                              uint32_t w, uint32_t h);
    void DropFramebuffers(VkImageView v);
    void SetViewport(float x, float y, float w, float h);
    void SetScissor(int32_t x0, int32_t y0, int32_t x1, int32_t y1);
    VkDescriptorSet Set(const VkImageView views[4], const VkSampler samplers[4]);
    void BindSet(VkDescriptorSet set, VkDeviceSize vc, VkDeviceSize dc);

    // shaders and pipelines
    VkShaderModule Module(const std::string& src, const char* entry, vkshader::Stage stage, uint64_t& hash);
    VkPipeline FullScreenPipeline(const char* hlsl, const char* ps_entry, VkFormat color, VkFormat depth, bool over);
    VkPipeline EnsurePipeline(const PsoKey& k, VkShaderModule vs, VkShaderModule ps);
    VkPipeline BuildPipeline(const PsoKey& k, VkShaderModule vs, VkShaderModule ps, VkRenderPass pass);
    VkRenderPass PipelinePass(const PsoKey& k);
    VkSampler Sampler(const VkSamplerCreateInfo& ci);
    VkSampler StageSampler(const State& s, int i, const DrawTextures& stages, bool clamp);

    // targets
    Target* FindTarget(const Surface& s, bool depth);
    float TargetScale(uint64_t key, uint32_t gw, uint32_t gh) const;
    Target* EnsureTarget(const Surface& s, bool depth);
    Target* FrameRegion(const Surface& s, uint32_t& rows, uint32_t& sub_h);
    Target* EnsureColor(const Surface& s, uint32_t& rows, uint32_t& sub_h);
    void ReleaseTarget(std::unordered_map<uint64_t, Target>::iterator it);
    void UploadTarget(Target& t, const Surface& s);
    bool PixelImage(Image& im, const std::vector<uint8_t>& px, uint32_t pitch, uint32_t w, uint32_t h);
    void Blit(Image& dst, const VkRect2D& to, Image& src, const float uvrect[4], const BlitOptions& o);
    Image* Feedback(Target& t);
    bool DepthCopy(const State& s);
    bool Shrink(Image& src, uint32_t w, uint32_t h, Image& down, uint32_t taps = 1);
    Image* CopySource(Target& t, Image& down);
    bool ReadBack(Image& im, uint32_t w, uint32_t h, std::vector<uint8_t>& out);

    // draws
    void EnsureVertexShader(const State& s, const Assembled& a, DrawShaders& sh);
    void EnsurePixelShader(const PixelKey& pk, DrawShaders& sh);
    bool BindStageTextures(const State& s, DrawTextures& stages);
    VkImageView BindTexture(const State& s, int stage, DrawTextures& stages);
    VkImageView BindTargetTexture(const State& s, int stage, const TextureDesc& d, Target& t, bool box,
                                  DrawTextures& stages);
    VkImageView BindGuestTexture(const State& s, int stage, const TextureDesc& d, const FormatInfo& fi,
                                 DrawTextures& stages);
    VkImageView BindCubeTargets(int stage, const TextureDesc& d, DrawTextures& stages);
    VkImageView BindFrameRegion(int stage, const TextureDesc& d, DrawTextures& stages);
    bool CreateTexture(Tex& tx, const TextureDesc& d, const FormatInfo& fi, uint64_t key);
    void UploadTexture(Tex& tx, const TextureDesc& d, const FormatInfo& fi, const uint8_t* p, const uint32_t* colours);
    void BuildPipelineKey(const State& s, const Assembled& a, const DrawShaders& sh, PsoKey& k);
    void KeyDepthStencil(const State& s, const Assembled& a, PsoKey& k);
    void ClearTarget(Target& t, const State& s, uint32_t count, const uint8_t* rects, uint32_t flags, uint32_t color,
                     float z, uint32_t stencil, uint32_t rows = 0, uint32_t sub_h = 0);

    // present
    bool AcquireImage(uint32_t& index);
    void DrawFrame(Target* t, uint32_t index);
    // 0.2.4: the game's cut scenes come with black bars (top and bottom) drawn into the frame itself. The present looks at
    // three columns of the frame (read back a few frames late, 3 x h pixels) and, when the same bars sit there for a while,
    // shows only the picture between them, filling the screen's height (the sides are cropped). BarsProbe asks for the
    // copy and reads the oldest finished one; BarsCrop gives the share of the frame's height to leave out at each end.
    void BarsProbe(Image& frame);
    void BarsCrop(float& top, float& bottom);
    void RenderUi();
    void UploadGammaRamp();
    void ReleaseOldTextures();
    void ApplySettings();
    void RescaleTargets();  // 0.2.6: replay on/off, the targets resized with their pictures kept
    void SavePipelineCache();
    // shader preloading
    void LoadPreloadList();
    void StartPreload();
    void Preload(std::vector<std::pair<uint64_t, uint64_t>> shaders, std::vector<PsoKey> pipes,
                 std::unordered_map<uint64_t, VkRenderPass> passes);
    bool TakePreloadedShader(uint64_t key, uint64_t& hash, VkShaderModule& module);
    void Record(uint32_t tag, const void* data, size_t size);

    VkInstance instance_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    uint32_t surface_epoch_ = 0;
    VkPhysicalDevice pd_ = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties props_{};
    VkPhysicalDeviceFeatures feats_{};
    uint32_t api_ = VK_API_VERSION_1_1;
    uint32_t qfam_ = 0;
    VkDevice dev_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    std::vector<const char*> dev_exts_;
    bool bc_ = false;
    VkFormat depth_fmt_ = VK_FORMAT_D24_UNORM_S8_UINT;
    bool depth_linear_ = false;
    bool r32f_linear_ = false;
    Allocator alloc_;
    PFN_vkCmdBeginRenderingKHR begin_rendering_ = nullptr;
    PFN_vkCmdEndRenderingKHR end_rendering_ = nullptr;
    PFN_vkWaitSemaphoresKHR wait_semaphores_ = nullptr;
    PFN_vkGetSemaphoreCounterValueKHR counter_value_ = nullptr;
    bool dynamic_ = true;  // dynamic rendering; Vulkan 1.1 drivers (older Adrenos) only have render passes
    bool timeline_ok_ = true;  // without it a fence per submit stands in for the timeline's values
    std::atomic<bool> gpu_failed_{false};
    struct Pending {
        uint64_t value;
        VkFence fence;
    };
    std::mutex fence_lock_;  // the game thread waits on frames too
    std::vector<Pending> pending_;
    std::vector<VkFence> spare_fences_;
    uint64_t fenced_ = 0;  // the highest value whose fence signalled
    std::unordered_map<uint64_t, VkRenderPass> passes_;
    struct Fb {
        VkImageView color, depth;
        VkFramebuffer fb;
    };
    std::unordered_map<uint64_t, Fb> framebuffers_;

    VkSwapchainKHR swap_ = VK_NULL_HANDLE;
    VkFormat swap_fmt_ = VK_FORMAT_B8G8R8A8_UNORM;
    VkExtent2D swap_extent_{};
    std::vector<VkImage> swap_images_;
    std::vector<VkImageView> swap_views_;
    std::vector<VkSemaphore> swap_done_;
    bool vsync_ = true;
    uint32_t rate_hint_ = ~0u;  // the frame rate last asked of Android for the window, ~0: none yet
    bool swap_stale_ = false;
    bool surface_lost_ = false;  // the driver said the window is gone: the surface is made again too
    uint32_t surface_failures_ = 0;  // presents in a row without a surface, for the log
    uint32_t present_index_ = 0;  // the image the frame's submit signals the present of

    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipelineCache cache_ = VK_NULL_HANDLE;
    size_t cache_saved_ = 0;
    // Shader preloading: the shaders (their key to their source's hash) and pipelines (their keys) drawn with in earlier
    // runs, listed in shadercache/preload.bin as they are first made. A thread of its own
    // makes them all from the cached SPIR-V once the game starts, and the render thread takes them as it meets them
    // instead of making them mid-race (what stutters). The list is always kept
    std::vector<std::pair<uint64_t, uint64_t>> listed_shaders_;
    std::vector<PsoKey> listed_pipes_;
    std::unordered_set<uint64_t> listed_;  // the shaders' keys and the pipelines' hashes in the list
    std::ofstream list_;
    bool preload_started_ = false;
    std::mutex pre_lock_;  // the preload thread's, below
    std::unordered_map<uint64_t, uint64_t> pre_shaders_;  // a shader's key to its source's hash, its module made
    std::unordered_map<uint64_t, VkShaderModule> pre_modules_;
    std::unordered_map<uint64_t, VkPipeline> pre_pipes_;
    std::unordered_set<uint64_t> pre_claimed_;  // pipelines the render thread made itself first
    VkSemaphore timeline_ = VK_NULL_HANDLE;
    std::atomic<uint64_t> value_{0};
    Frame frames_[kFrames];
    uint64_t frame_ = 0;

    // the rendering under way: its attachments
    bool rendering_ = false;
    Image* rend_color_ = nullptr;
    Image* rend_depth_ = nullptr;
    uint32_t rend_w_ = 0, rend_h_ = 0;  // its area

    std::unordered_map<uint64_t, VkShaderModule> modules_;
    std::unordered_map<uint64_t, uint64_t> shader_src_;
    std::unordered_map<uint64_t, VkPipeline> pipelines_;
    std::unordered_map<uint64_t, VkSampler> samplers_;
    std::unordered_map<uint64_t, Target> targets_;
    std::unordered_set<uint64_t> full_scale_;  // effect sized targets drawn with a frame sized one: at its scale
    uint32_t presented_[4] = {};  // the frame buffers presented, their data: FrameRegion's parents
    std::unordered_map<uint64_t, Tex> textures_;
    std::unordered_map<uint32_t, CubeOfTargets> cubes_;
    std::unordered_map<uint32_t, Image> regions_;  // a frame's rows read as a texture, by its data (BindFrameRegion)
    uint64_t view_gen_ = 1;  // image views destroyed so far (Frame::sets)
    // the last draw's keys, results and vertex constants: consecutive draws mostly share their shaders and pipeline,
    // and many their constants, so the hashing, the lookups and the 3 KB upload are skipped for them
    PixelKey last_pk_{};
    uint64_t last_pkey_ = 0, last_ph_ = 0;
    VkShaderModule last_ps_ = VK_NULL_HANDLE;
    PsoKey last_pso_{};
    VkPipeline last_pipe_ = VK_NULL_HANDLE;
    std::array<float, 192 * 4> last_vsc_{};  // without the render thread's count (g_vsc_counted) only
    uint64_t last_vsc_changes_ = 0;
    Alloc last_vc_{};
    const void* last_vc_frame_ = nullptr;
    uint64_t last_vc_epoch_ = 0, upload_epoch_ = 1;
    // samplers lately asked for, most recent first: a draw asks for four
    struct RecentSampler {
        uint8_t ci[sizeof(VkSamplerCreateInfo)];
        VkSampler sampler;
    };
    std::array<RecentSampler, 8> recent_samplers_{};
    size_t recent_count_ = 0;
    Image lut_;
    Image dummy_[3];  // 2D, 3D, cube
    VkSampler linear_ = VK_NULL_HANDLE, point_ = VK_NULL_HANDLE;
    VkDescriptorPool ui_pool_ = VK_NULL_HANDLE;
    bool ui_ = false;
    uint8_t ramp_[768] = {};
    bool ramp_dirty_ = false;
    bool gamma_ = false;
    Target* draw_rt_ = nullptr;
    Target* draw_ds_ = nullptr;
    uint32_t guest_w_ = 640, guest_h_ = 480;
    float scale_ = 1.0f;       // the scale in use now (lower while a replay is up)
    float base_scale_ = 1.0f;  // RESOLUTION's own scale
    bool replay_low_ = false;  // 0.2.6: the replay scale is in use
    bool secondary_full_ = false;  // 0.2.6: GRAPHICS QUALITY MAX, the non-frame-shaped targets at the frame's scale
    Assembled asm_;
    std::unordered_map<uint32_t, Late> late_;
    std::mutex late_lock_;
    struct BarState {
        Buffer rb[kFrames];
        uint64_t fence[kFrames] = {};
        uint64_t delivered = 0;
        uint32_t h = 0, next = 0;
        float seen_top = 0, seen_bottom = 0;  // the bars of the last reading, shares of the height
        int stable = 0, lost = 0;             // readings in a row that agreed / that found no bars
        bool on = false;
        float top = 0, bottom = 0;            // what the present crops now (eased toward the target)
        float want_top = 0, want_bottom = 0;
    } bars_;
    std::atomic<uint64_t> presents_seen_{0};
    std::atomic<uint64_t> present_value_[kFrames + 1] = {};
    uint64_t presents_ = 0;
    double fps_ = 0;
    std::chrono::steady_clock::time_point fps_t_ = std::chrono::steady_clock::now();
    uint64_t fps_n_ = 0;
    uint32_t time_bits_ = 0;  // the queue's valid timestamp bits, 0 without timestamps
    double gpu_ns_ = 0;       // GPU time of the command buffers done since the load was last worked out
    bool pass_log_ = false;   // perf diagnostic: this frame's renderings are listed, with their GPU time
    std::vector<std::string> pass_list_;
    VkQueryPool pass_times_ = VK_NULL_HANDLE;
    uint32_t pass_stamps_ = 0;
};

// percent of the time the GPU was running the frames' commands, -1 without timestamps; host::VulkanGpuLoad
std::atomic<float> g_gpu_load{-1};

#define VK_CHECK(x)                                                    \
    do {                                                               \
        VkResult _r = (x);                                             \
        if (_r != VK_SUCCESS) {                                        \
            LOGE("vulkan: %s failed (%d)", #x, int(_r));               \
            return false;                                              \
        }                                                              \
    } while (0)

// ---- Init

bool VulkanBackend::Init(uint32_t width, uint32_t height) {
    guest_w_ = width;
    guest_h_ = height;
    vkshader::Init(app::ExeDir() / "shadercache");
    if (!CreateInstance() || !CreateSurface() || !PickDevice() || !CreateDevice()) return false;
    alloc_.Init(pd_, dev_);
    if (!CreateLayouts() || !CreateFrames() || !CreateSwapchain() || !CreateFixedImages()) return false;
    Begin();
    if (gpu_failed_) return false;
    ui_ = InitUi();
    scale_ = base_scale_ = app::RenderScale(guest_h_);
    secondary_full_ = game::SecondaryFull();
    LOGI("vulkan: %ux%u guest, %ux%u screen, render scale %.3f", width, height, swap_extent_.width,
         swap_extent_.height, scale_);
    return true;
}

bool VulkanBackend::CreateInstance() {
    uint32_t n = 0;
    const char* const* sdl = SDL_Vulkan_GetInstanceExtensions(&n);
    std::vector<const char*> exts(sdl, sdl + n);
    uint32_t loader = VK_API_VERSION_1_1;
    vkEnumerateInstanceVersion(&loader);
    VkApplicationInfo ai{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    ai.pApplicationName = app::kGame.log;
    ai.pEngineName = "XboxXBE-Recomp";
    ai.apiVersion = std::min<uint32_t>(loader, VK_API_VERSION_1_3);
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &ai;
    ci.enabledExtensionCount = uint32_t(exts.size());
    ci.ppEnabledExtensionNames = exts.data();
    VK_CHECK(vkCreateInstance(&ci, nullptr, &instance_));
    return true;
}

// the epoch is taken only once the surface is made: until then each present tries again
bool VulkanBackend::CreateSurface() {
    uint32_t epoch = host::SurfaceEpoch();
    // Android has not handed the window back yet (resuming, or a surface change): wait for it without asking SDL,
    // which only fails, and log the outage once, not every present
#ifdef __ANDROID__
    SDL_PropertiesID props = SDL_GetWindowProperties(host::Window());
    if (!SDL_GetPointerProperty(props, SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr)) {
        if (surface_failures_++ == 0) LOGI("vulkan: waiting for Android's window");
        return false;
    }
#endif
    if (!SDL_Vulkan_CreateSurface(host::Window(), instance_, nullptr, &surface_)) {
        surface_ = VK_NULL_HANDLE;
        if (surface_failures_++ == 0) LOGE("vulkan: no surface: %s", SDL_GetError());
        return false;
    }
    if (surface_failures_) LOGI("vulkan: surface made after %u tries", surface_failures_ + 1);
    surface_failures_ = 0;
    surface_epoch_ = epoch;
    surface_lost_ = false;
    return true;
}

bool HasExtension(const std::vector<VkExtensionProperties>& list, const char* name) {
    return std::any_of(list.begin(), list.end(), [&](const VkExtensionProperties& e) { return !std::strcmp(e.extensionName, name); });
}

bool VulkanBackend::PickDevice() {
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(instance_, &n, nullptr);
    std::vector<VkPhysicalDevice> pds(n);
    vkEnumeratePhysicalDevices(instance_, &n, pds.data());
#ifndef __ANDROID__
    // a PC with two GPUs: the discrete one first, the integrated after (llvmpipe last)
    auto rank = [](VkPhysicalDevice pd) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(pd, &p);
        switch (p.deviceType) {
            case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 0;
            case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 1;
            case VK_PHYSICAL_DEVICE_TYPE_CPU: return 3;
            default: return 2;
        }
    };
    std::stable_sort(pds.begin(), pds.end(), [&](VkPhysicalDevice a, VkPhysicalDevice b) { return rank(a) < rank(b); });
#endif
    // rejections are reported, not warned: release logs drop warnings and these are what a bug report needs
    if (pds.empty()) LOGE("vulkan: the driver lists no GPU");
    for (VkPhysicalDevice pd : pds) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(pd, &p);
        LOGR("GPU: %s, Vulkan %u.%u.%u, driver %08X", p.deviceName, VK_API_VERSION_MAJOR(p.apiVersion),
             VK_API_VERSION_MINOR(p.apiVersion), VK_API_VERSION_PATCH(p.apiVersion), p.driverVersion);
        if (p.apiVersion < VK_API_VERSION_1_1) {
            LOGE("vulkan: %s is below Vulkan 1.1", p.deviceName);
            continue;
        }
        uint32_t en = 0;
        vkEnumerateDeviceExtensionProperties(pd, nullptr, &en, nullptr);
        std::vector<VkExtensionProperties> ext(en);
        vkEnumerateDeviceExtensionProperties(pd, nullptr, &en, ext.data());
        uint32_t api = std::min<uint32_t>(p.apiVersion, VK_API_VERSION_1_3);
        bool swapchain = HasExtension(ext, VK_KHR_SWAPCHAIN_EXTENSION_NAME);
        bool dynamic = api >= VK_API_VERSION_1_3 || HasExtension(ext, VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME);
        // Adreno's vkCmdBeginRendering allocates on every call: a sixth of the render thread in the rain, where Most
        // Wanted's screen drops ping-pong between the frame and a 32x32 target 20 times a frame. Its render passes,
        // made once and cleared by their load ops, cost a quarter of that
        constexpr uint32_t kQualcomm = 0x5143;
        if (dynamic && p.vendorID == kQualcomm) {
            dynamic = false;
            LOGR("vulkan: Adreno, render passes over dynamic rendering");
        }
        if (!swapchain) {
            LOGE("vulkan: %s lacks swapchain", p.deviceName);
            continue;
        }
        uint32_t qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qs(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, qs.data());
        for (uint32_t q = 0; q < qn; q++) {
            VkBool32 present = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(pd, q, surface_, &present);
            if (!(qs[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !present) continue;
            pd_ = pd;
            props_ = p;
            api_ = api;
            qfam_ = q;
            time_bits_ = qs[q].timestampValidBits;
            dev_exts_ = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
            auto want = [&](const char* name) {
                if (HasExtension(ext, name)) dev_exts_.push_back(name);
            };
            if (api < VK_API_VERSION_1_3) {
                want(VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME);
                want(VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME);
                want(VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME);
            }
            dynamic_ = dynamic;
            // the 1.1 drivers' timeline extension lost the device on the first submit (Mali-G76): fences there
            timeline_ok_ = api >= VK_API_VERSION_1_2;
            if (!dynamic_) LOGR("vulkan: no dynamic rendering, using render passes");
            if (!timeline_ok_) LOGR("vulkan: Vulkan 1.1, using fences for timeline semaphores");
            return true;
        }
        LOGE("vulkan: %s has no graphics queue that can present", p.deviceName);
    }
    LOGE("vulkan: no GPU with Vulkan 1.1 that can present");
    return false;
}

bool VulkanBackend::CreateDevice() {
    VkPhysicalDeviceTimelineSemaphoreFeaturesKHR ts{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES_KHR};
    VkPhysicalDeviceDynamicRenderingFeaturesKHR dr{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR};
    // the chain holds only what is used: a 1.1 driver may not know the rest
    auto chain = [&]() -> void* {
        ts.pNext = nullptr;
        dr.pNext = timeline_ok_ ? &ts : nullptr;
        return dynamic_ ? (void*)&dr : timeline_ok_ ? (void*)&ts : nullptr;
    };
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, chain()};
    vkGetPhysicalDeviceFeatures2(pd_, &f2);
    if (timeline_ok_ && !ts.timelineSemaphore) {
        LOGR("vulkan: timeline semaphores not supported, using fences");
        timeline_ok_ = false;
    }
    if (dynamic_ && !dr.dynamicRendering) {
        LOGR("vulkan: dynamic rendering listed but not supported, using render passes");
        dynamic_ = false;
    }
    feats_ = {};
    feats_.samplerAnisotropy = f2.features.samplerAnisotropy;
    feats_.fillModeNonSolid = f2.features.fillModeNonSolid;
    feats_.textureCompressionBC = f2.features.textureCompressionBC;
    feats_.depthClamp = f2.features.depthClamp;
    bc_ = feats_.textureCompressionBC;
    VkPhysicalDeviceFeatures2 on{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, chain()};
    on.features = feats_;
    dr.dynamicRendering = VK_TRUE;
    ts.timelineSemaphore = VK_TRUE;
    float prio = 1;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = qfam_;
    qi.queueCount = 1;
    qi.pQueuePriorities = &prio;
    VkDeviceCreateInfo ci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &on};
    ci.queueCreateInfoCount = 1;
    ci.pQueueCreateInfos = &qi;
    ci.enabledExtensionCount = uint32_t(dev_exts_.size());
    ci.ppEnabledExtensionNames = dev_exts_.data();
    VK_CHECK(vkCreateDevice(pd_, &ci, nullptr, &dev_));
    vkGetDeviceQueue(dev_, qfam_, 0, &queue_);
    bool core13 = api_ >= VK_API_VERSION_1_3, core12 = api_ >= VK_API_VERSION_1_2;
    begin_rendering_ = reinterpret_cast<PFN_vkCmdBeginRenderingKHR>(
        vkGetDeviceProcAddr(dev_, core13 ? "vkCmdBeginRendering" : "vkCmdBeginRenderingKHR"));
    end_rendering_ = reinterpret_cast<PFN_vkCmdEndRenderingKHR>(
        vkGetDeviceProcAddr(dev_, core13 ? "vkCmdEndRendering" : "vkCmdEndRenderingKHR"));
    wait_semaphores_ = reinterpret_cast<PFN_vkWaitSemaphoresKHR>(
        vkGetDeviceProcAddr(dev_, core12 ? "vkWaitSemaphores" : "vkWaitSemaphoresKHR"));
    counter_value_ = reinterpret_cast<PFN_vkGetSemaphoreCounterValueKHR>(
        vkGetDeviceProcAddr(dev_, core12 ? "vkGetSemaphoreCounterValue" : "vkGetSemaphoreCounterValueKHR"));
    if ((dynamic_ && (!begin_rendering_ || !end_rendering_)) || (timeline_ok_ && (!wait_semaphores_ || !counter_value_))) {
        LOGE("vulkan: device functions missing");
        return false;
    }
    // the depth buffer: 24 bit with stencil as on the console where the GPU has it
    auto usable = [&](VkFormat f) {
        VkFormatProperties fp;
        vkGetPhysicalDeviceFormatProperties(pd_, f, &fp);
        VkFormatFeatureFlags need = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        return (fp.optimalTilingFeatures & need) == need;
    };
    depth_fmt_ = usable(VK_FORMAT_D24_UNORM_S8_UINT) ? VK_FORMAT_D24_UNORM_S8_UINT : VK_FORMAT_D32_SFLOAT_S8_UINT;
    VkFormatProperties fp;
    vkGetPhysicalDeviceFormatProperties(pd_, depth_fmt_, &fp);
    depth_linear_ = fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    vkGetPhysicalDeviceFormatProperties(pd_, VK_FORMAT_R32_SFLOAT, &fp);
    r32f_linear_ = fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    LOGI("vulkan: depth %s, BC textures %s", depth_fmt_ == VK_FORMAT_D24_UNORM_S8_UINT ? "D24S8" : "D32S8",
         bc_ ? "on the GPU" : "decoded on the CPU");
    return true;
}

bool VulkanBackend::CreateSwapchain() {
    if (!surface_) return false;
    VkSurfaceCapabilitiesKHR caps;
    VkResult cr = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(pd_, surface_, &caps);
    if (cr != VK_SUCCESS) {
        if (cr == VK_ERROR_SURFACE_LOST_KHR) surface_lost_ = true;
        LOGE("vulkan: surface capabilities failed (%d)", int(cr));
        return false;
    }
    uint32_t n = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(pd_, surface_, &n, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(n);
    vkGetPhysicalDeviceSurfaceFormatsKHR(pd_, surface_, &n, formats.data());
    if (formats.empty()) return false;
    VkSurfaceFormatKHR chosen = formats[0];
    for (const auto& f : formats)
        if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
            f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = f;
            break;
        }
    // the window's own size, landscape; Android's compositor turns the picture with the screen
    int w, h;
    host::WindowPixels(w, h);
    if (w <= 0 || h <= 0) {
        w = int(caps.currentExtent.width);
        h = int(caps.currentExtent.height);
    }
#ifndef __ANDROID__
    // X11 and most desktop drivers fix the extent to the window's; Wayland leaves it to the app (0xFFFFFFFF)
    if (caps.currentExtent.width != 0xFFFFFFFFu) {
        w = int(caps.currentExtent.width);
        h = int(caps.currentExtent.height);
    }
    w = std::clamp(w, int(caps.minImageExtent.width), int(std::max(caps.maxImageExtent.width, 1u)));
    h = std::clamp(h, int(caps.minImageExtent.height), int(std::max(caps.maxImageExtent.height, 1u)));
#endif
    if (w <= 0 || h <= 0) return false;
    vsync_ = WantFifo();
    uint32_t pn = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(pd_, surface_, &pn, nullptr);
    std::vector<VkPresentModeKHR> modes(pn);
    vkGetPhysicalDeviceSurfacePresentModesKHR(pd_, surface_, &pn, modes.data());
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    if (!vsync_) {
        for (VkPresentModeKHR m : {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR})
            if (std::find(modes.begin(), modes.end(), m) != modes.end()) {
                mode = m;
                break;
            }
    }
    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = surface_;
    ci.minImageCount = std::max(caps.minImageCount, 3u);
    if (caps.maxImageCount) ci.minImageCount = std::min(ci.minImageCount, caps.maxImageCount);
    ci.imageFormat = chosen.format;
    ci.imageColorSpace = chosen.colorSpace;
    ci.imageExtent = {uint32_t(w), uint32_t(h)};
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
                          ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
                          : caps.currentTransform;
    ci.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
                            ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                            : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    ci.presentMode = mode;
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = swap_;
    // retiring the old chain gives its images back to the window: the GPU must be done drawing them
    if (swap_) vkQueueWaitIdle(queue_);
    VkSwapchainKHR fresh = VK_NULL_HANDLE;
    VkResult sr = vkCreateSwapchainKHR(dev_, &ci, nullptr, &fresh);
    if (sr != VK_SUCCESS) {
        if (sr == VK_ERROR_SURFACE_LOST_KHR || sr == VK_ERROR_NATIVE_WINDOW_IN_USE_KHR) surface_lost_ = true;
        LOGE("vulkan: swap chain %dx%d failed (%d)", w, h, int(sr));
        return false;
    }
    DestroySwapchain();
    swap_ = fresh;
    swap_fmt_ = chosen.format;
    swap_extent_ = ci.imageExtent;
    uint32_t count = 0;
    vkGetSwapchainImagesKHR(dev_, swap_, &count, nullptr);
    swap_images_.resize(count);
    vkGetSwapchainImagesKHR(dev_, swap_, &count, swap_images_.data());
    for (VkImage im : swap_images_) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = im;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = swap_fmt_;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageView v = VK_NULL_HANDLE;
        vkCreateImageView(dev_, &vi, nullptr, &v);
        swap_views_.push_back(v);
        VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkSemaphore s = VK_NULL_HANDLE;
        vkCreateSemaphore(dev_, &si, nullptr, &s);
        swap_done_.push_back(s);
    }
    swap_stale_ = false;
    rate_hint_ = ~0u;  // a new chain: the frame rate is asked again
    LOGI("vulkan: swap chain %ux%u, %u images, %s", w, h, count, vsync_ ? "vsync" : "no vsync");
    return true;
}

// the old chain's views and semaphores; the chain itself when it is not being replaced
void VulkanBackend::DestroySwapchain() {
    if (!swap_) return;
    vkQueueWaitIdle(queue_);
    for (VkImageView v : swap_views_) {
        DropFramebuffers(v);
        vkDestroyImageView(dev_, v, nullptr);
    }
    for (VkSemaphore s : swap_done_) vkDestroySemaphore(dev_, s, nullptr);
    swap_views_.clear();
    swap_done_.clear();
    swap_images_.clear();
    vkDestroySwapchainKHR(dev_, swap_, nullptr);
    swap_ = VK_NULL_HANDLE;
}

bool VulkanBackend::CreateLayouts() {
    VkDescriptorSetLayoutBinding b[vkshader::kBindings] = {};
    for (uint32_t i = 0; i < vkshader::kBindings; i++) {
        b[i].binding = i;
        b[i].descriptorCount = 1;
        b[i].descriptorType = i < 2 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
                              : i < vkshader::kBindingSamplers ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
                                                               : VK_DESCRIPTOR_TYPE_SAMPLER;
        b[i].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = vkshader::kBindings;
    li.pBindings = b;
    VK_CHECK(vkCreateDescriptorSetLayout(dev_, &li, nullptr, &set_layout_));
    VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pi.setLayoutCount = 1;
    pi.pSetLayouts = &set_layout_;
    VK_CHECK(vkCreatePipelineLayout(dev_, &pi, nullptr, &layout_));
    // pipelines from earlier runs: building them is what stutters on a phone
    std::vector<char> blob;
    std::ifstream f(app::ExeDir() / "shadercache" / "pipelines.bin", std::ios::binary);
    if (f) blob.assign(std::istreambuf_iterator<char>(f), {});
    VkPipelineCacheCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    ci.initialDataSize = blob.size();
    ci.pInitialData = blob.data();
    if (vkCreatePipelineCache(dev_, &ci, nullptr, &cache_) != VK_SUCCESS) {
        ci.initialDataSize = 0;
        VK_CHECK(vkCreatePipelineCache(dev_, &ci, nullptr, &cache_));
    }
    cache_saved_ = blob.size();
    LoadPreloadList();
    return true;
}

bool VulkanBackend::CreateFrames() {
    VkSemaphoreTypeCreateInfoKHR ti{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO_KHR};
    ti.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE_KHR;
    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &ti};
    if (timeline_ok_) VK_CHECK(vkCreateSemaphore(dev_, &si, nullptr, &timeline_));
    for (Frame& f : frames_) {
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        // its buffer is recorded anew each frame: the driver's reset of the pool was a sixth of a present
        pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        pi.queueFamilyIndex = qfam_;
        VK_CHECK(vkCreateCommandPool(dev_, &pi, nullptr, &f.pool));
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = f.pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        VK_CHECK(vkAllocateCommandBuffers(dev_, &ai, &f.cb));
        if (!CreateBuffer(f.upload, kUploadSize,
                          VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                              VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                          true))
            return false;
        VkSemaphoreCreateInfo bi{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK_CHECK(vkCreateSemaphore(dev_, &bi, nullptr, &f.acquire));
        if (time_bits_) {
            VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
            qi.queryCount = 2;
            if (vkCreateQueryPool(dev_, &qi, nullptr, &f.times) != VK_SUCCESS) f.times = VK_NULL_HANDLE;
        }
    }
    if (timeline_ok_) std::thread([this] { ResetPools(); }).detach();
    return true;
}

void VulkanBackend::ResetPools() {
    pthread_setname_np(pthread_self(), "vk pool reset");
    for (;;) {
        Frame* f;
        {
            std::unique_lock lock(reset_m_);
            reset_work_cv_.wait(lock, [&] { return !resets_.empty(); });
            f = resets_.front();
            resets_.pop_front();
        }
        if (WaitValue(f->value)) {
            VkResult r = vkResetCommandPool(dev_, f->pool, 0);
            if (r != VK_SUCCESS) FailGpu("vkResetCommandPool", r, f->value);
        }
        {
            std::lock_guard lock(reset_m_);
            f->pool_clean = true;
        }
        reset_done_cv_.notify_all();
    }
}

// f was just submitted: the render thread records into it again only after AwaitPoolReset
void VulkanBackend::QueuePoolReset(Frame& f) {
    {
        std::lock_guard lock(reset_m_);
        f.pool_clean = false;
        resets_.push_back(&f);
    }
    reset_work_cv_.notify_one();
}

void VulkanBackend::AwaitPoolReset(Frame& f) {
    std::unique_lock lock(reset_m_);
    reset_done_cv_.wait(lock, [&] { return f.pool_clean || gpu_failed_; });
}

bool VulkanBackend::CreateFixedImages() {
    constexpr VkImageUsageFlags kSampled = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (!CreateImage(lut_, kBgra, 256, 1, 1, 1, 1, kSampled, VK_IMAGE_VIEW_TYPE_2D) ||
        !CreateImage(dummy_[0], kBgra, 1, 1, 1, 1, 1, kSampled, VK_IMAGE_VIEW_TYPE_2D) ||
        !CreateImage(dummy_[1], kBgra, 1, 1, 1, 1, 1, kSampled, VK_IMAGE_VIEW_TYPE_3D) ||
        !CreateImage(dummy_[2], kBgra, 1, 1, 1, 6, 1, kSampled, VK_IMAGE_VIEW_TYPE_CUBE, true))
        return false;
    VkSamplerCreateInfo sc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sc.magFilter = sc.minFilter = VK_FILTER_LINEAR;
    sc.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sc.addressModeU = sc.addressModeV = sc.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sc.maxLod = VK_LOD_CLAMP_NONE;
    linear_ = Sampler(sc);
    sc.magFilter = sc.minFilter = VK_FILTER_NEAREST;
    sc.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    point_ = Sampler(sc);
    // the first frame's commands: the fixed images cleared to black, the ramp the identity
    Begin();
    if (gpu_failed_) return false;
    VkClearColorValue black{};
    for (Image* im : {&lut_, &dummy_[0], &dummy_[1], &dummy_[2]}) {
        Transition(*im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageSubresourceRange r{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, im->layers};
        vkCmdClearColorImage(Cb(), im->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &r);
        Transition(*im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    for (int i = 0; i < 768; i++) ramp_[i] = uint8_t(i & 255);
    UploadGammaRamp();
    if (gpu_failed_ || !Submit(true, false)) return false;
    // Submit(true) began the next recording; Init begins once more
    VkResult end = vkEndCommandBuffer(Cb());
    if (end != VK_SUCCESS) {
        FailGpu("vkEndCommandBuffer", end, value_);
        return false;
    }
    VkResult reset = vkResetCommandPool(dev_, CurrentFrame().pool, 0);
    if (reset != VK_SUCCESS) {
        FailGpu("vkResetCommandPool", reset, value_);
        return false;
    }
    return true;
}

bool VulkanBackend::InitUi() {
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pi.maxSets = 16;
    pi.poolSizeCount = 1;
    pi.pPoolSizes = &ps;
    if (vkCreateDescriptorPool(dev_, &pi, nullptr, &ui_pool_) != VK_SUCCESS) return false;
    std::lock_guard lock(app::UiLock());
    if (!ImGui::GetCurrentContext()) return false;
    ImGui_ImplVulkan_InitInfo ii{};
    ii.Instance = instance_;
    ii.PhysicalDevice = pd_;
    ii.Device = dev_;
    ii.QueueFamily = qfam_;
    ii.Queue = queue_;
    ii.DescriptorPool = ui_pool_;
    ii.MinImageCount = 2;
    ii.ImageCount = uint32_t(std::max<size_t>(swap_images_.size(), 2));
    ii.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    ii.UseDynamicRendering = dynamic_;
    ii.PipelineRenderingCreateInfo = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR};
    ii.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    ii.PipelineRenderingCreateInfo.pColorAttachmentFormats = &swap_fmt_;
    if (!dynamic_) ii.RenderPass = Pass(swap_fmt_, VK_FORMAT_UNDEFINED);
    ImGui::GetIO().BackendRendererName = "vulkan";
    return ImGui_ImplVulkan_Init(&ii);
}

// ---- memory and objects

bool VulkanBackend::CreateImage(Image& im, VkFormat fmt, uint32_t w, uint32_t h, uint32_t d, uint32_t layers,
                                uint32_t levels, VkImageUsageFlags usage, VkImageViewType vt, bool cube) {
    im = {};
    im.fmt = fmt;
    im.w = w;
    im.h = h;
    im.d = d;
    im.layers = layers;
    im.levels = levels;
    im.depth = fmt == depth_fmt_;
    im.stencil = im.depth && HasStencil(fmt);
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.flags = cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
    ci.imageType = d > 1 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent = {w, h, d};
    ci.mipLevels = levels;
    ci.arrayLayers = layers;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(dev_, &ci, nullptr, &im.image) != VK_SUCCESS) return false;
    VkMemoryRequirements r;
    vkGetImageMemoryRequirements(dev_, im.image, &r);
    if (!alloc_.Get(r, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0, false, im.mem) ||
        vkBindImageMemory(dev_, im.image, im.mem.mem, im.mem.off) != VK_SUCCESS) {
        Destroy(im);
        return false;
    }
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = im.image;
    vi.viewType = vt;
    vi.format = fmt;
    vi.subresourceRange = {VkImageAspectFlags(im.depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0,
                           levels, 0, layers};
    if (usage & VK_IMAGE_USAGE_SAMPLED_BIT) vkCreateImageView(dev_, &vi, nullptr, &im.view);
    if (usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)) {
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.subresourceRange = {VkImageAspectFlags(im.depth ? VK_IMAGE_ASPECT_DEPTH_BIT | (im.stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0)
                                                           : VK_IMAGE_ASPECT_COLOR_BIT),
                               0, 1, 0, 1};
        vkCreateImageView(dev_, &vi, nullptr, &im.attach);
    }
    return true;
}

bool VulkanBackend::CreateBuffer(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage, bool host) {
    b = {};
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ci.size = size;
    ci.usage = usage;
    if (vkCreateBuffer(dev_, &ci, nullptr, &b.buf) != VK_SUCCESS) return false;
    VkMemoryRequirements r;
    vkGetBufferMemoryRequirements(dev_, b.buf, &r);
    VkMemoryPropertyFlags want = host ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
                                      : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    VkMemoryPropertyFlags nice = host && (usage & VK_BUFFER_USAGE_TRANSFER_DST_BIT) ? VK_MEMORY_PROPERTY_HOST_CACHED_BIT : 0;
    if (!alloc_.Get(r, want, nice, true, b.mem) || vkBindBufferMemory(dev_, b.buf, b.mem.mem, b.mem.off) != VK_SUCCESS) {
        Destroy(b);
        return false;
    }
    return true;
}

void VulkanBackend::Destroy(Image& im) {
    if (im.view || im.attach) view_gen_++;  // kept descriptor sets may name it (Set)
    if (im.view) vkDestroyImageView(dev_, im.view, nullptr);
    DropFramebuffers(im.attach);
    if (im.attach) vkDestroyImageView(dev_, im.attach, nullptr);
    if (im.image) vkDestroyImage(dev_, im.image, nullptr);
    alloc_.Free(im.mem);
    im = {};
}

void VulkanBackend::Destroy(Buffer& b) {
    if (b.buf) vkDestroyBuffer(dev_, b.buf, nullptr);
    alloc_.Free(b.mem);
    b = {};
}

// bytes in this frame's ring; a big upload gets a buffer of its own, released with the frame. A full ring flushes:
// callers upload before they begin rendering and bind
VulkanBackend::Alloc VulkanBackend::Upload(VkDeviceSize size, VkDeviceSize align) {
    if (gpu_failed_) return {VK_NULL_HANDLE, 0, nullptr};
    if (size > kUploadSize / 4) {
        Buffer b;
        if (!CreateBuffer(b, size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                                       VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                          true))
            return {VK_NULL_HANDLE, 0, nullptr};
        Alloc a{b.buf, 0, b.mem.map};
        CurrentFrame().buffers.push_back(b);
        return a;
    }
    Frame* f = &CurrentFrame();
    VkDeviceSize o = (f->used + align - 1) / align * align;
    if (o + size > kUploadSize) {
        if (!Submit(true, false)) return {VK_NULL_HANDLE, 0, nullptr};
        f = &CurrentFrame();
        o = 0;
    }
    f->used = o + size;
    return {f->upload.buf, o, f->upload.mem.map + o};
}

VulkanBackend::Alloc VulkanBackend::Constants(const void* data, size_t bytes) {
    Alloc a = Upload(kUboRange, kUboAlign);
    if (!a.cpu) return a;
    std::memcpy(a.cpu, data, std::min<size_t>(bytes, kUboRange));
    return a;
}

// ---- command recording

void VulkanBackend::Begin() {
    if (gpu_failed_) return;
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VkResult r = vkBeginCommandBuffer(Cb(), &bi);
    if (r != VK_SUCCESS) {
        FailGpu("vkBeginCommandBuffer", r, value_);
        return;
    }
    if (VkQueryPool q = CurrentFrame().times) {
        vkCmdResetQueryPool(Cb(), q, 0, 2);
        vkCmdWriteTimestamp(Cb(), VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, q, 0);
    }
    rendering_ = false;
    rend_color_ = rend_depth_ = nullptr;
}

void VulkanBackend::FailGpu(const char* operation, VkResult result, uint64_t value) {
    if (!gpu_failed_.exchange(true, std::memory_order_relaxed))
        LOGE("vulkan: %s failed for GPU value %llu (%d); rendering stopped", operation,
             (unsigned long long)value, int(result));
}

uint64_t VulkanBackend::Completed() {
    if (gpu_failed_) return 0;
    if (!timeline_ok_) {
        std::lock_guard lock(fence_lock_);
        PollFences();
        return fenced_;
    }
    uint64_t v = 0;
    VkResult r = counter_value_(dev_, timeline_, &v);
    if (r != VK_SUCCESS) FailGpu("vkGetSemaphoreCounterValue", r, 0);
    return v;
}

// the signalled fences, oldest first, back to the spares; called with fence_lock_ held
void VulkanBackend::PollFences() {
    size_t done = 0;
    while (done < pending_.size()) {
        VkResult r = vkGetFenceStatus(dev_, pending_[done].fence);
        if (r == VK_NOT_READY) break;
        if (r != VK_SUCCESS) {
            FailGpu("vkGetFenceStatus", r, pending_[done].value);
            break;
        }
        VkResult reset = vkResetFences(dev_, 1, &pending_[done].fence);
        if (reset != VK_SUCCESS) {
            FailGpu("vkResetFences", reset, pending_[done].value);
            break;
        }
        fenced_ = pending_[done].value;
        spare_fences_.push_back(pending_[done].fence);
        done++;
    }
    pending_.erase(pending_.begin(), pending_.begin() + done);
}

// an unsignalled fence for the next submit; called with fence_lock_ held
VkFence VulkanBackend::SubmitFence(VkResult& result) {
    VkFence f = VK_NULL_HANDLE;
    if (!spare_fences_.empty()) {
        f = spare_fences_.back();
        spare_fences_.pop_back();
        result = VK_SUCCESS;
    } else {
        VkFenceCreateInfo ci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        result = vkCreateFence(dev_, &ci, nullptr, &f);
        if (result != VK_SUCCESS) return VK_NULL_HANDLE;
    }
    return f;
}

bool VulkanBackend::WaitValue(uint64_t v) {
    constexpr uint64_t kGpuWaitTimeoutNs = 5'000'000'000ull;
    if (gpu_failed_) return false;
    if (!v) return true;
    if (Completed() >= v) return !gpu_failed_;
    if (gpu_failed_) return false;
    if (!timeline_ok_) {
        // The lock stays held through the bounded wait so no other thread can reset this fence.
        std::lock_guard lock(fence_lock_);
        if (fenced_ >= v) return true;
        auto it = std::find_if(pending_.begin(), pending_.end(), [v](const Pending& p) { return p.value >= v; });
        if (it == pending_.end()) {
            FailGpu("missing pending fence", VK_NOT_READY, v);
            return false;
        }
        VkResult r = vkWaitForFences(dev_, 1, &it->fence, VK_TRUE, kGpuWaitTimeoutNs);
        if (r != VK_SUCCESS) {
            FailGpu(r == VK_TIMEOUT ? "GPU fence wait timed out" : "vkWaitForFences", r, v);
            return false;
        }
        PollFences();
        return !gpu_failed_ && fenced_ >= v;
    }
    VkSemaphoreWaitInfoKHR wi{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO_KHR};
    wi.semaphoreCount = 1;
    wi.pSemaphores = &timeline_;
    wi.pValues = &v;
    VkResult r = wait_semaphores_(dev_, &wi, kGpuWaitTimeoutNs);
    if (r != VK_SUCCESS) {
        FailGpu(r == VK_TIMEOUT ? "GPU timeline wait timed out" : "vkWaitSemaphores", r, v);
        return false;
    }
    return true;
}

// the frame's garbage freed and its pools reset, once the GPU is past it
bool VulkanBackend::ResetFrame(Frame& f) {
    if (!WaitValue(f.value)) return false;
    if (f.timed) {
        f.timed = false;
        uint64_t t[2];
        if (vkGetQueryPoolResults(dev_, f.times, 0, 2, sizeof(t), t, sizeof(t[0]), VK_QUERY_RESULT_64_BIT) ==
            VK_SUCCESS) {
            uint64_t mask = time_bits_ >= 64 ? ~0ull : (1ull << time_bits_) - 1;
            double ns = double((t[1] - t[0]) & mask) * props_.limits.timestampPeriod;
            gpu_ns_ += ns;
            g_perf.gpu_ns += uint64_t(ns);
        }
    }
    for (Image& im : f.images) Destroy(im);
    for (Buffer& b : f.buffers) Destroy(b);
    f.images.clear();
    f.buffers.clear();
    constexpr size_t kMaxKeptSets = 4096;
    if (f.pools_dirty || f.set_gen != view_gen_ || f.sets.size() > kMaxKeptSets) {
        for (VkDescriptorPool p : f.pools) vkResetDescriptorPool(dev_, p, 0);
        f.pool_at = 0;
        f.sets.clear();
        f.set_gen = view_gen_;
        f.pools_dirty = false;
    }
    f.used = 0;
    upload_epoch_++;
    return true;
}

// present: the frame's last commands, waiting on the acquired image and signalling its present semaphore
bool VulkanBackend::Submit(bool wait, bool present) {
    if (gpu_failed_) return false;
    EndRender();
    Frame& f = CurrentFrame();
    if (f.times) {
        vkCmdWriteTimestamp(f.cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, f.times, 1);
        f.timed = true;
    }
    VkResult end = vkEndCommandBuffer(f.cb);
    if (end != VK_SUCCESS) {
        FailGpu("vkEndCommandBuffer", end, value_);
        return false;
    }
    uint64_t signal = value_ + 1;
    // without the timeline only the present semaphore is signalled, and a fence tells when the GPU is past
    VkSemaphore signals[2] = {timeline_, VK_NULL_HANDLE};
    uint64_t values[2] = {signal, 0};
    uint32_t first = timeline_ok_ ? 0 : 1;
    VkTimelineSemaphoreSubmitInfoKHR ti{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO_KHR};
    ti.signalSemaphoreValueCount = present ? 2 : 1;
    ti.pSignalSemaphoreValues = values;
    uint64_t wait_value = 0;
    ti.waitSemaphoreValueCount = present ? 1 : 0;
    ti.pWaitSemaphoreValues = &wait_value;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, timeline_ok_ ? &ti : nullptr};
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    if (present) {
        signals[1] = swap_done_[present_index_];
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &f.acquire;
        si.pWaitDstStageMask = &stage;
    }
    si.commandBufferCount = 1;
    si.pCommandBuffers = &f.cb;
    si.signalSemaphoreCount = (present ? 2 : 1) - first;
    si.pSignalSemaphores = signals + first;
    VkResult r = VK_SUCCESS;
    const char* failed_operation = "vkQueueSubmit";
    if (timeline_ok_) {
        r = vkQueueSubmit(queue_, 1, &si, VK_NULL_HANDLE);
    } else {
        std::lock_guard lock(fence_lock_);
        VkFence fence = SubmitFence(r);
        if (fence) {
            r = vkQueueSubmit(queue_, 1, &si, fence);
            if (r == VK_SUCCESS) pending_.push_back({signal, fence});
            else spare_fences_.push_back(fence);
        } else failed_operation = "vkCreateFence";
    }
    if (r != VK_SUCCESS) {
        FailGpu(failed_operation, r, signal);
        return false;
    }
    value_ = signal;
    f.value = signal;
    g_perf.submits++;
    if (wait) {
        auto t = std::chrono::steady_clock::now();
        if (!ResetFrame(f)) return false;
        g_perf.stall_ns += SinceNs(t);
        g_perf.stalls++;
        VkResult reset = vkResetCommandPool(dev_, f.pool, 0);
        if (reset != VK_SUCCESS) {
            FailGpu("vkResetCommandPool", reset, signal);
            return false;
        }
        Begin();
    }
    return !gpu_failed_;
}

void VulkanBackend::Transition(Image& im, VkImageLayout to) {
    // read, copied or written another way: a clear left for a rendering is done first
    if (im.pending && to != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL && to != VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL)
        FlushClear(im);
    if (im.layout == to) return;
    EndRender();
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    VkPipelineStageFlags src, dst;
    LayoutMasks(im.layout, src, b.srcAccessMask);
    LayoutMasks(to, dst, b.dstAccessMask);
    if (im.layout == VK_IMAGE_LAYOUT_UNDEFINED) src = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    b.oldLayout = im.layout;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = im.image;
    VkImageAspectFlags aspect = im.depth ? VK_IMAGE_ASPECT_DEPTH_BIT | (im.stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0)
                                         : VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange = {aspect, 0, im.levels, 0, im.layers};
    vkCmdPipelineBarrier(Cb(), src, dst, 0, 0, nullptr, 0, nullptr, 1, &b);
    im.layout = to;
}

// a clear left on the image, in a rendering of its own
void VulkanBackend::FlushClear(Image& im) {
    if (im.depth) BeginRender(nullptr, &im);
    else BeginRender(&im, nullptr);
    EndRender();
}

// a rendering over the whole of the attachments, which keep what they hold or load a clear left on them; the one under
// way carries on when it has the same ones
void VulkanBackend::BeginRender(Image* color, Image* depth) {
    if (rendering_ && color == rend_color_ && depth == rend_depth_) return;
    EndRender();
    // the area is the target's: a depth larger than it is cleared whole on its own
    if (depth && depth->pending && color && (depth->w != color->w || depth->h != color->h)) FlushClear(*depth);
    if (color) Transition(*color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    if (depth) Transition(*depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    // the renderings before wrote the same attachments: their writes come first
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                       VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    VkPipelineStageFlags st = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                              VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    vkCmdPipelineBarrier(Cb(), st, st, 0, 1, &mb, 0, nullptr, 0, nullptr);
    rendering_ = true;
    rend_color_ = color;
    rend_depth_ = depth;
    rend_w_ = color ? color->w : depth->w;
    rend_h_ = color ? color->h : depth->h;
    g_perf.passes++;
    {
        Image* any = color ? color : depth;
        g_perf.pass_px += uint64_t(any->w) * any->h * ((color ? 1 : 0) + (depth ? 1 : 0));
        if (g_hud_draw.load(std::memory_order_relaxed)) {  // 0.2.6: a rendering begun by a HUD draw
            g_hud.passes++;
            g_hud.pass_px += uint64_t(any->w) * any->h * ((color ? 1 : 0) + (depth ? 1 : 0));
        }
        if (pass_log_ && pass_times_ && pass_stamps_ < kPassStamps - 1) {
            char line[64];
            std::snprintf(line, sizeof(line), "%s%s", color ? "c" : "", depth ? "d" : "");
            std::snprintf(line + std::strlen(line), sizeof(line) - std::strlen(line), " %ux%u", any->w, any->h);
            pass_list_.push_back(line);
            vkCmdWriteTimestamp(Cb(), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pass_times_, pass_stamps_++);
        }
    }
    if (!dynamic_) {
        Image* any = color ? color : depth;
        VkFormat cf = color ? color->fmt : VK_FORMAT_UNDEFINED, df = depth ? depth->fmt : VK_FORMAT_UNDEFINED;
        // a clear left on an attachment is the pass's load op, as with dynamic rendering: a rendering of its own for
        // it loaded and stored the whole target once more
        VkImageAspectFlags clears = 0;
        VkClearValue values[2] = {};
        uint32_t n = 0;
        if (color) {
            clears |= color->pending & VK_IMAGE_ASPECT_COLOR_BIT;
            values[n++] = color->clear;
            color->pending = 0;
        }
        if (depth) {
            clears |= depth->pending & (VK_IMAGE_ASPECT_DEPTH_BIT | (depth->stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0));
            values[n++] = depth->clear;
            depth->pending = 0;
        }
        VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        bi.renderPass = Pass(cf, df, clears);
        bi.framebuffer = Framebuffer(cf, df, color ? color->attach : VK_NULL_HANDLE, depth ? depth->attach : VK_NULL_HANDLE,
                                     any->w, any->h);
        bi.renderArea = {{0, 0}, {any->w, any->h}};
        bi.clearValueCount = clears ? n : 0;
        bi.pClearValues = values;
        vkCmdBeginRenderPass(Cb(), &bi, VK_SUBPASS_CONTENTS_INLINE);
        return;
    }
    VkRenderingAttachmentInfoKHR ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR};
    VkRenderingAttachmentInfoKHR da{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR};
    VkRenderingInfoKHR ri{VK_STRUCTURE_TYPE_RENDERING_INFO_KHR};
    Image* any = color ? color : depth;
    ri.renderArea = {{0, 0}, {any->w, any->h}};
    ri.layerCount = 1;
    auto load = [](const Image& im, VkImageAspectFlags aspect) {
        return (im.pending & aspect) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    };
    if (color) {
        ca.imageView = color->attach;
        ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        ca.loadOp = load(*color, VK_IMAGE_ASPECT_COLOR_BIT);
        ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        ca.clearValue = color->clear;
        ri.colorAttachmentCount = 1;
        ri.pColorAttachments = &ca;
        color->pending = 0;
    }
    VkRenderingAttachmentInfoKHR sa;
    if (depth) {
        da.imageView = depth->attach;
        da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        da.loadOp = load(*depth, VK_IMAGE_ASPECT_DEPTH_BIT);
        da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        da.clearValue = depth->clear;
        ri.pDepthAttachment = &da;
        sa = da;
        sa.loadOp = load(*depth, VK_IMAGE_ASPECT_STENCIL_BIT);
        if (depth->stencil) ri.pStencilAttachment = &sa;
        depth->pending = 0;
    }
    begin_rendering_(Cb(), &ri);
}

void VulkanBackend::EndRender() {
    if (!rendering_) return;
    if (dynamic_)
        end_rendering_(Cb());
    else
        vkCmdEndRenderPass(Cb());
    rendering_ = false;
    rend_color_ = rend_depth_ = nullptr;
}

// the layouts stay the attachment ones throughout, as with dynamic rendering: barriers outside do the transitions.
// pipelines only need a compatible pass, which load ops are not part of
VkRenderPass VulkanBackend::Pass(VkFormat color, VkFormat depth, VkImageAspectFlags clears) {
    const uint64_t k[3] = {uint64_t(color), uint64_t(depth), uint64_t(clears)};
    auto load = [&](VkImageAspectFlags aspect) {
        return (clears & aspect) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    };
    uint64_t key = Hash(k, sizeof(k));
    if (auto it = passes_.find(key); it != passes_.end()) return it->second;
    VkAttachmentDescription at[2] = {};
    VkAttachmentReference cr{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference dr{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp{};
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    uint32_t n = 0;
    if (color != VK_FORMAT_UNDEFINED) {
        at[n] = {0, color, VK_SAMPLE_COUNT_1_BIT, load(VK_IMAGE_ASPECT_COLOR_BIT), VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        cr.attachment = n++;
        sp.colorAttachmentCount = 1;
        sp.pColorAttachments = &cr;
    }
    if (depth != VK_FORMAT_UNDEFINED) {
        at[n] = {0, depth, VK_SAMPLE_COUNT_1_BIT, load(VK_IMAGE_ASPECT_DEPTH_BIT), VK_ATTACHMENT_STORE_OP_STORE,
                 load(VK_IMAGE_ASPECT_STENCIL_BIT), VK_ATTACHMENT_STORE_OP_STORE,
                 VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        dr.attachment = n++;
        sp.pDepthStencilAttachment = &dr;
    }
    VkRenderPassCreateInfo ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ci.attachmentCount = n;
    ci.pAttachments = at;
    ci.subpassCount = 1;
    ci.pSubpasses = &sp;
    VkRenderPass rp = VK_NULL_HANDLE;
    if (vkCreateRenderPass(dev_, &ci, nullptr, &rp) != VK_SUCCESS) LOGE("vulkan: render pass failed");
    passes_[key] = rp;
    return rp;
}

VkFramebuffer VulkanBackend::Framebuffer(VkFormat color_fmt, VkFormat depth_fmt, VkImageView color, VkImageView depth,
                                         uint32_t w, uint32_t h) {
    const uint64_t k[4] = {uint64_t(color), uint64_t(depth), w, h};
    uint64_t key = Hash(k, sizeof(k));
    if (auto it = framebuffers_.find(key); it != framebuffers_.end()) return it->second.fb;
    VkImageView views[2];
    uint32_t n = 0;
    if (color) views[n++] = color;
    if (depth) views[n++] = depth;
    VkFramebufferCreateInfo ci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    ci.renderPass = Pass(color_fmt, depth_fmt);
    ci.attachmentCount = n;
    ci.pAttachments = views;
    ci.width = w;
    ci.height = h;
    ci.layers = 1;
    VkFramebuffer fb = VK_NULL_HANDLE;
    if (vkCreateFramebuffer(dev_, &ci, nullptr, &fb) != VK_SUCCESS) LOGE("vulkan: framebuffer %ux%u failed", w, h);
    framebuffers_[key] = {color, depth, fb};
    return fb;
}

// a view's framebuffers go with it, once the GPU is past them
void VulkanBackend::DropFramebuffers(VkImageView v) {
    if (!v || framebuffers_.empty()) return;
    for (auto it = framebuffers_.begin(); it != framebuffers_.end();) {
        if (it->second.color == v || it->second.depth == v) {
            vkDestroyFramebuffer(dev_, it->second.fb, nullptr);
            it = framebuffers_.erase(it);
        } else {
            ++it;
        }
    }
}

// in the D3D convention, y down from the top: a negative height turns Vulkan's clip space the same way up
void VulkanBackend::SetViewport(float x, float y, float w, float h) {
    VkViewport vp{x, y + h, w, -h, 0, 1};
    vkCmdSetViewport(Cb(), 0, 1, &vp);
}

void VulkanBackend::SetScissor(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    VkRect2D r{{std::max(x0, 0), std::max(y0, 0)}, {uint32_t(std::max(x1 - std::max(x0, 0), 0)), uint32_t(std::max(y1 - std::max(y0, 0), 0))}};
    vkCmdSetScissor(Cb(), 0, 1, &r);
}

// the draw's descriptor set: the ring at b0 and b1 (offsets bound with it), the views and samplers; one per
// combination a frame
VkDescriptorSet VulkanBackend::Set(const VkImageView views[4], const VkSampler samplers[4]) {
    Frame& f = CurrentFrame();
    if (f.set_gen != view_gen_) {
        // a view went since these were made: new ones from here, the pools reset with the frame
        f.sets.clear();
        f.set_gen = view_gen_;
        f.pools_dirty = true;
    }
    uint64_t key = Hash(views, sizeof(VkImageView) * 4, Hash(samplers, sizeof(VkSampler) * 4));
    if (auto it = f.sets.find(key); it != f.sets.end()) return it->second;
    VkDescriptorSet set = VK_NULL_HANDLE;
    for (;;) {
        if (f.pool_at == f.pools.size()) {
            VkDescriptorPoolSize sizes[3] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, kSetsPerPool * 2},
                                             {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kSetsPerPool * 4},
                                             {VK_DESCRIPTOR_TYPE_SAMPLER, kSetsPerPool * 4}};
            VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            pi.maxSets = kSetsPerPool;
            pi.poolSizeCount = 3;
            pi.pPoolSizes = sizes;
            VkDescriptorPool p = VK_NULL_HANDLE;
            if (vkCreateDescriptorPool(dev_, &pi, nullptr, &p) != VK_SUCCESS) return VK_NULL_HANDLE;
            f.pools.push_back(p);
        }
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = f.pools[f.pool_at];
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &set_layout_;
        if (vkAllocateDescriptorSets(dev_, &ai, &set) == VK_SUCCESS) break;
        f.pool_at++;
    }
    VkDescriptorBufferInfo bi{f.upload.buf, 0, kUboRange};
    VkDescriptorImageInfo ii[4], si[4];
    VkWriteDescriptorSet w[vkshader::kBindings];
    for (uint32_t i = 0; i < vkshader::kBindings; i++) {
        w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w[i].dstSet = set;
        w[i].dstBinding = i;
        w[i].descriptorCount = 1;
        if (i < 2) {
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            w[i].pBufferInfo = &bi;
        } else if (i < vkshader::kBindingSamplers) {
            uint32_t s = i - vkshader::kBindingTextures;
            ii[s] = {VK_NULL_HANDLE, views[s] ? views[s] : dummy_[0].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            w[i].pImageInfo = &ii[s];
        } else {
            uint32_t s = i - vkshader::kBindingSamplers;
            si[s] = {samplers[s] ? samplers[s] : point_, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
            w[i].pImageInfo = &si[s];
        }
    }
    vkUpdateDescriptorSets(dev_, vkshader::kBindings, w, 0, nullptr);
    f.sets[key] = set;
    return set;
}

void VulkanBackend::BindSet(VkDescriptorSet set, VkDeviceSize vc, VkDeviceSize dc) {
    uint32_t offs[2] = {uint32_t(vc), uint32_t(dc)};
    vkCmdBindDescriptorSets(Cb(), VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &set, 2, offs);
}

// ---- shaders and pipelines

VkShaderModule VulkanBackend::Module(const std::string& src, const char* entry, vkshader::Stage stage, uint64_t& hash) {
    uint64_t seed = Hash(entry, std::strlen(entry), stage == vkshader::Stage::Vertex ? 1 : 2);
    hash = Hash(src.data(), src.size(), seed);
    if (auto it = modules_.find(hash); it != modules_.end()) return it->second;
    auto t = std::chrono::steady_clock::now();
    std::vector<uint32_t> spirv;
    VkShaderModule m = VK_NULL_HANDLE;
    if (vkshader::Compile(src, entry, stage, hash, spirv)) {
        VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        ci.codeSize = spirv.size() * 4;
        ci.pCode = spirv.data();
        if (vkCreateShaderModule(dev_, &ci, nullptr, &m) != VK_SUCCESS) m = VK_NULL_HANDLE;
    }
    modules_[hash] = m;
    g_perf.shader_ns += SinceNs(t);
    g_perf.shaders++;
    return m;
}

// a full screen pass: the triangle from SV_VertexID, solid, no culling; depth set: writes depth only
VkPipeline VulkanBackend::FullScreenPipeline(const char* hlsl, const char* ps_entry, VkFormat color, VkFormat depth,
                                             bool over) {
    uint64_t key = Hash(hlsl, std::strlen(hlsl), uint64_t(color) << 32 | uint64_t(depth) << 1 | (over ? 1 : 0));
    key = Hash(ps_entry, std::strlen(ps_entry), key);
    if (auto it = pipelines_.find(key); it != pipelines_.end()) return it->second;
    uint64_t hv, hp;
    VkShaderModule vs = Module(hlsl, "vs", vkshader::Stage::Vertex, hv);
    VkShaderModule ps = Module(hlsl, ps_entry, vkshader::Stage::Pixel, hp);
    VkPipeline pipe = VK_NULL_HANDLE;
    if (vs && ps) {
        VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
        st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        st[0].module = vs;
        st[0].pName = "main";
        st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        st[1].module = ps;
        st[1].pName = "main";
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.lineWidth = 1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        ds.depthTestEnable = ds.depthWriteEnable = depth != VK_FORMAT_UNDEFINED;
        ds.depthCompareOp = VK_COMPARE_OP_ALWAYS;
        VkPipelineColorBlendAttachmentState ba{};
        ba.colorWriteMask = 0xF;
        if (over) {
            ba.blendEnable = VK_TRUE;
            ba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
            ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        }
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = color != VK_FORMAT_UNDEFINED ? 1 : 0;
        cb.pAttachments = &ba;
        VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dy.dynamicStateCount = 2;
        dy.pDynamicStates = dyn;
        VkPipelineRenderingCreateInfoKHR rinfo{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR};
        rinfo.colorAttachmentCount = cb.attachmentCount;
        rinfo.pColorAttachmentFormats = &color;
        rinfo.depthAttachmentFormat = depth;
        rinfo.stencilAttachmentFormat = HasStencil(depth) ? depth : VK_FORMAT_UNDEFINED;
        VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, dynamic_ ? &rinfo : nullptr};
        if (!dynamic_) pi.renderPass = Pass(color, depth);
        pi.stageCount = 2;
        pi.pStages = st;
        pi.pVertexInputState = &vi;
        pi.pInputAssemblyState = &ia;
        pi.pViewportState = &vp;
        pi.pRasterizationState = &rs;
        pi.pMultisampleState = &ms;
        pi.pDepthStencilState = &ds;
        pi.pColorBlendState = &cb;
        pi.pDynamicState = &dy;
        pi.layout = layout_;
        if (vkCreateGraphicsPipelines(dev_, cache_, 1, &pi, nullptr, &pipe) != VK_SUCCESS) pipe = VK_NULL_HANDLE;
    }
    pipelines_[key] = pipe;
    return pipe;
}

// shadercache/preload.bin: its header, then records, each a tag and what it lists
constexpr uint32_t kListMagic = 0x4C50574D;  // "MWPL"
constexpr uint32_t kListVersion = 1;
constexpr uint32_t kListShader = 1, kListPipeline = 2;  // a record's tag: a shader's key and hash, a PsoKey

VkPipeline VulkanBackend::EnsurePipeline(const PsoKey& k, VkShaderModule vs, VkShaderModule ps) {
    uint64_t h = Hash(&k, sizeof(k));
    if (auto it = pipelines_.find(h); it != pipelines_.end()) return it->second;
    {
        std::lock_guard lock(pre_lock_);
        if (auto it = pre_pipes_.find(h); it != pre_pipes_.end()) return pipelines_[h] = it->second;
        pre_claimed_.insert(h);
    }
    auto t = std::chrono::steady_clock::now();
    VkPipeline pipe = BuildPipeline(k, vs, ps, PipelinePass(k));
    if (!pipe) LOGE("vulkan: pipeline creation failed");
    g_perf.pipe_ns += SinceNs(t);
    g_perf.pipes++;
    pipelines_[h] = pipe;
    if (pipe && listed_.insert(h).second) Record(kListPipeline, &k, sizeof(k));
    return pipe;
}

// the render pass a pipeline is made for, with render passes; none with dynamic rendering. Render thread
VkRenderPass VulkanBackend::PipelinePass(const PsoKey& k) {
    if (dynamic_) return VK_NULL_HANDLE;
    return Pass(k.has_rt ? VkFormat(k.rtfmt) : VK_FORMAT_UNDEFINED, k.has_ds ? depth_fmt_ : VK_FORMAT_UNDEFINED);
}

// a pipeline as its key says: what it reads is set at Init, so the preload thread makes them too
VkPipeline VulkanBackend::BuildPipeline(const PsoKey& k, VkShaderModule vs, VkShaderModule ps, VkRenderPass pass) {
    VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                             {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = vs;
    st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    st[1].module = ps;
    st[1].pName = "main";
    // the attributes at their register's location, as vk_shader.cpp numbers the inputs
    VkVertexInputBindingDescription vb[16];
    VkVertexInputAttributeDescription va[16];
    uint32_t na = 0;
    for (uint32_t i = 0; i < k.buffers; i++) vb[i] = {i, k.strides[i], VK_VERTEX_INPUT_RATE_VERTEX};
    for (uint32_t r = 0; r < 16; r++) {
        if (!((k.regs >> r) & 1)) continue;
        uint32_t e = k.elements[r];
        va[na++] = {r, (e >> 8) & 0xFF, VertexFormat(e & 0xFF), e >> 16};
    }
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = k.buffers;
    vi.pVertexBindingDescriptions = vb;
    vi.vertexAttributeDescriptionCount = na;
    vi.pVertexAttributeDescriptions = va;
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    Topology topo = Topology(k.topo & 0xF);
    bool strip = k.topo >> 4;
    ia.topology = topo == Topology::Points ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST
                  : topo == Topology::Lines ? (strip ? VK_PRIMITIVE_TOPOLOGY_LINE_STRIP : VK_PRIMITIVE_TOPOLOGY_LINE_LIST)
                                            : (strip ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    constexpr uint32_t kFillWireframe = 0x1B01;
    rs.polygonMode = k.fill == kFillWireframe && feats_.fillModeNonSolid ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    rs.cullMode = k.cull ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    rs.frontFace = k.ccw ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
    rs.depthBiasEnable = k.zbias != 0 || k.zslope != 0;
    rs.depthBiasConstantFactor = float(k.zbias);
    rs.depthBiasSlopeFactor = k.zslope;
    rs.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = k.zen;
    ds.depthWriteEnable = k.zwrite;
    ds.depthCompareOp = Cmp(k.zfunc);
    ds.stencilTestEnable = k.sten;
    VkStencilOpState so{StencilOp(k.sfail), StencilOp(k.spass), StencilOp(k.szfail), Cmp(k.sfunc), k.smask, k.swmask, 0};
    ds.front = ds.back = so;
    VkPipelineColorBlendAttachmentState ba{};
    ba.blendEnable = k.blend;
    ba.srcColorBlendFactor = Blend(k.src, false);
    ba.dstColorBlendFactor = Blend(k.dst, false);
    ba.colorBlendOp = BlendOp(k.op);
    ba.srcAlphaBlendFactor = Blend(k.src, true);
    ba.dstAlphaBlendFactor = Blend(k.dst, true);
    ba.alphaBlendOp = BlendOp(k.op);
    ba.colorWriteMask = k.wmask;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = k.has_rt ? 1 : 0;
    cb.pAttachments = &ba;
    VkDynamicState dyn[4] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_BLEND_CONSTANTS,
                             VK_DYNAMIC_STATE_STENCIL_REFERENCE};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dy.dynamicStateCount = 4;
    dy.pDynamicStates = dyn;
    VkFormat color = VkFormat(k.rtfmt);
    VkPipelineRenderingCreateInfoKHR rinfo{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR};
    rinfo.colorAttachmentCount = cb.attachmentCount;
    rinfo.pColorAttachmentFormats = &color;
    rinfo.depthAttachmentFormat = k.has_ds ? depth_fmt_ : VK_FORMAT_UNDEFINED;
    rinfo.stencilAttachmentFormat = k.has_ds && HasStencil(depth_fmt_) ? depth_fmt_ : VK_FORMAT_UNDEFINED;
    VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, dynamic_ ? &rinfo : nullptr};
    if (!dynamic_) pi.renderPass = pass;
    pi.stageCount = 2;
    pi.pStages = st;
    pi.pVertexInputState = &vi;
    pi.pInputAssemblyState = &ia;
    pi.pViewportState = &vp;
    pi.pRasterizationState = &rs;
    pi.pMultisampleState = &ms;
    pi.pDepthStencilState = &ds;
    pi.pColorBlendState = &cb;
    pi.pDynamicState = &dy;
    pi.layout = layout_;
    VkPipeline pipe = VK_NULL_HANDLE;
    if (vkCreateGraphicsPipelines(dev_, cache_, 1, &pi, nullptr, &pipe) != VK_SUCCESS) pipe = VK_NULL_HANDLE;
    return pipe;
}

// ---- Shader preloading

std::filesystem::path PreloadListPath() { return app::ExeDir() / "shadercache" / "preload.bin"; }

// the list as earlier runs left it, then open to add to; one of another version or key size is started again
void VulkanBackend::LoadPreloadList() {
    const uint32_t header[4] = {kListMagic, kListVersion, uint32_t(sizeof(PsoKey)), 0};
    std::filesystem::path p = PreloadListPath();
    bool fresh = true;
    if (std::ifstream f{p, std::ios::binary}) {
        uint32_t h[4] = {};
        if (f.read(reinterpret_cast<char*>(h), sizeof(h)) && !std::memcmp(h, header, sizeof(h))) {
            fresh = false;
            uint32_t tag;
            while (f.read(reinterpret_cast<char*>(&tag), 4)) {
                if (tag == kListShader) {
                    uint64_t rec[2];
                    if (!f.read(reinterpret_cast<char*>(rec), sizeof(rec))) break;
                    if (listed_.insert(rec[0]).second) listed_shaders_.emplace_back(rec[0], rec[1]);
                } else if (tag == kListPipeline) {
                    PsoKey k;
                    if (!f.read(reinterpret_cast<char*>(&k), sizeof(k))) break;
                    if (listed_.insert(Hash(&k, sizeof(k))).second) listed_pipes_.push_back(k);
                } else {
                    break;  // a record cut short by the app's end: the rest is written again as it is met
                }
            }
        }
    }
    if (fresh) {
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
        list_.open(p, std::ios::binary | std::ios::trunc);
        list_.write(reinterpret_cast<const char*>(header), sizeof(header));
    } else {
        list_.open(p, std::ios::binary | std::ios::app);
    }
    list_.flush();
    LOGR("vulkan: %zu shaders and %zu pipelines listed for preloading", listed_shaders_.size(), listed_pipes_.size());
}

// a shader or pipeline made for the first time, added to the list; written at once, as the app may be killed
void VulkanBackend::Record(uint32_t tag, const void* data, size_t size) {
    if (!list_) return;
    list_.write(reinterpret_cast<const char*>(&tag), 4);
    list_.write(static_cast<const char*>(data), std::streamsize(size));
    list_.flush();
}

// the preload thread's module for a shader's key, now the render thread's
bool VulkanBackend::TakePreloadedShader(uint64_t key, uint64_t& hash, VkShaderModule& module) {
    std::lock_guard lock(pre_lock_);
    auto it = pre_shaders_.find(key);
    if (it == pre_shaders_.end()) return false;
    hash = it->second;
    VkShaderModule& m = modules_[hash];
    if (!m) m = pre_modules_[hash];
    module = m;
    return module != VK_NULL_HANDLE;
}

// render thread, once the game has started: the render passes the listed pipelines need, made here as Pass is the
// render thread's, then the thread that makes the rest
void VulkanBackend::StartPreload() {
    preload_started_ = true;
    if (listed_shaders_.empty() && listed_pipes_.empty()) return;
    std::unordered_map<uint64_t, VkRenderPass> passes;
    for (const PsoKey& k : listed_pipes_) {
        uint64_t key = uint64_t(k.has_rt ? k.rtfmt : 0) << 1 | (k.has_ds ? 1 : 0);
        if (!passes.count(key)) passes[key] = PipelinePass(k);
    }
    std::thread([this, shaders = listed_shaders_, pipes = listed_pipes_, passes = std::move(passes)]() mutable {
        Preload(std::move(shaders), std::move(pipes), std::move(passes));
    }).detach();
    listed_shaders_.clear();
    listed_pipes_.clear();
}

// the preload thread: the shaders' modules from the cached SPIR-V, then the pipelines; one the render thread made
// first is skipped, and one it makes meanwhile wins over this thread's
void VulkanBackend::Preload(std::vector<std::pair<uint64_t, uint64_t>> shaders, std::vector<PsoKey> pipes,
                            std::unordered_map<uint64_t, VkRenderPass> passes) {
    auto t = std::chrono::steady_clock::now();
    std::unordered_map<uint64_t, VkShaderModule> modules;
    auto module = [&](uint64_t hash) {
        if (auto it = modules.find(hash); it != modules.end()) return it->second;
        std::vector<uint32_t> spirv;
        VkShaderModule m = VK_NULL_HANDLE;
        if (vkshader::Cached(hash, spirv)) {
            VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            ci.codeSize = spirv.size() * 4;
            ci.pCode = spirv.data();
            if (vkCreateShaderModule(dev_, &ci, nullptr, &m) != VK_SUCCESS) m = VK_NULL_HANDLE;
        }
        return modules[hash] = m;
    };
    size_t made_shaders = 0, made_pipes = 0;
    for (const auto& [key, hash] : shaders) {
        VkShaderModule m = module(hash);
        if (!m) continue;
        std::lock_guard lock(pre_lock_);
        pre_modules_.emplace(hash, m);
        pre_shaders_.emplace(key, hash);
        made_shaders++;
    }
    for (const PsoKey& k : pipes) {
        uint64_t h = Hash(&k, sizeof(k));
        {
            std::lock_guard lock(pre_lock_);
            if (pre_claimed_.count(h)) continue;
        }
        VkShaderModule vs = module(k.vs), ps = module(k.ps);
        if (!vs || !ps) continue;
        uint64_t pass = uint64_t(k.has_rt ? k.rtfmt : 0) << 1 | (k.has_ds ? 1 : 0);
        VkPipeline pipe = BuildPipeline(k, vs, ps, passes[pass]);
        if (!pipe) continue;
        std::lock_guard lock(pre_lock_);
        if (pre_claimed_.count(h)) {
            vkDestroyPipeline(dev_, pipe, nullptr);
            continue;
        }
        pre_pipes_[h] = pipe;
        made_pipes++;
    }
    LOGR("vulkan: preloaded %zu shaders and %zu pipelines in %.1f s", made_shaders, made_pipes,
         double(SinceNs(t)) / 1e9);
}

VkSampler VulkanBackend::Sampler(const VkSamplerCreateInfo& ci) {
    constexpr size_t kAt = offsetof(VkSamplerCreateInfo, magFilter), kBytes = sizeof(VkSamplerCreateInfo) - kAt;
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&ci) + kAt;
    for (size_t i = 0; i < recent_count_; i++) {
        if (std::memcmp(recent_samplers_[i].ci, bytes, kBytes)) continue;
        RecentSampler hit = recent_samplers_[i];
        std::memmove(&recent_samplers_[1], &recent_samplers_[0], i * sizeof(RecentSampler));
        recent_samplers_[0] = hit;
        return hit.sampler;
    }
    uint64_t key = Hash(bytes, kBytes);
    VkSampler s = VK_NULL_HANDLE;
    if (auto it = samplers_.find(key); it != samplers_.end()) {
        s = it->second;
    } else {
        vkCreateSampler(dev_, &ci, nullptr, &s);
        samplers_[key] = s;
    }
    recent_count_ = std::min(recent_count_ + 1, recent_samplers_.size());
    std::memmove(&recent_samplers_[1], &recent_samplers_[0], (recent_count_ - 1) * sizeof(RecentSampler));
    std::memcpy(recent_samplers_[0].ci, bytes, kBytes);
    recent_samplers_[0].sampler = s;
    return s;
}

// fixed border colours only: the console's nearest
VkBorderColor Border(uint32_t argb) {
    if ((argb >> 24) < 128) return VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    uint32_t sum = ((argb >> 16) & 255) + ((argb >> 8) & 255) + (argb & 255);
    return sum >= 384 ? VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE : VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
}

VkSampler VulkanBackend::StageSampler(const State& s, int i, const DrawTextures& stages, bool clamp) {
    VkSamplerCreateInfo sd{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    const auto& t = s.tss[size_t(i)];
    uint32_t mag = t[kTssMagFilter], min = t[kTssMinFilter], mip = t[kTssMipFilter];
    auto lin = [](uint32_t f) { return f >= kTexfLinear; };
    bool filterable = stages.fmt[i] != VK_FORMAT_R32_SFLOAT || r32f_linear_;
    sd.minFilter = lin(min) && filterable ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    sd.magFilter = lin(mag) && filterable ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    sd.mipmapMode = mip == kTexfLinear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    bool anisotropic = min == kTexfAnisotropic || mag == kTexfAnisotropic;
    uint32_t an = anisotropic ? std::max<uint32_t>(t[kTssMaxAnisotropy], 1) : 1;
    bool mipped = mip && stages.levels[i] > 1;
    // GRAPHICS QUALITY: HIGH and ULTRA raise a mipmapped texture's filtering to their floor
    if (lin(min) && mipped && !stages.info[i].shadow) an = std::max(an, game::AnisoFloor(swap_extent_.height));
    if (uint32_t cap = game::AnisoCap()) an = std::min(an, cap);
    if (an > 1 && feats_.samplerAnisotropy) {
        sd.anisotropyEnable = VK_TRUE;
        sd.maxAnisotropy = std::min(float(an), props_.limits.maxSamplerAnisotropy);
    }
    uint32_t u = t[kTssAddressU], v = t[kTssAddressV];
    sd.addressModeU = Address(clamp && u == kTaddressWrap ? kTaddressClamp : u);
    sd.addressModeV = Address(clamp && v == kTaddressWrap ? kTaddressClamp : v);
    sd.addressModeW = Address(t[kTssAddressW]);
    float limit = props_.limits.maxSamplerLodBias;
    sd.mipLodBias = std::clamp(Bits(t[kTssMipLodBias]), -limit, limit);
    // GRAPHICS QUALITY: a mipmapped texture's sharpest sizes are not sampled, the three smallest always are; one with
    // no mip filter, a shadow map or a target (one level) is as the game set it
    uint32_t skip = 0;
    if (mipped && !stages.info[i].shadow && stages.levels[i] > 3) skip = std::min(game::TextureDetailSkip(), stages.levels[i] - 3);
    sd.minLod = std::min(float(std::max<uint32_t>(t[kTssMaxMipLevel], skip)), float(stages.levels[i] - 1));
    sd.maxLod = mip ? VK_LOD_CLAMP_NONE : sd.minLod;
    sd.borderColor = Border(t[kTssBorderColor]);
    if (stages.info[i].shadow) {
        // the console tests texel OP r, Vulkan r OP texel
        static const uint8_t swap[8] = {0, 4, 2, 6, 1, 5, 3, 7};
        bool linear = (lin(min) || lin(mag)) && depth_linear_;
        sd.minFilter = sd.magFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        sd.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sd.compareEnable = VK_TRUE;
        sd.compareOp = VkCompareOp(swap[CmpIndex(s.rs[kRsShadowFunc])]);
        sd.anisotropyEnable = VK_FALSE;
        sd.maxAnisotropy = 1;
    }
    return Sampler(sd);
}

// ---- targets

Target* VulkanBackend::FindTarget(const Surface& s, bool depth) {
    if (!s.header) return nullptr;
    uint32_t data = mem::VirtualFromPhysical(s.data), gw, gh;
    SurfaceSize(s, gw, gh);
    auto it = targets_.find(TargetMapKey(data, depth));
    if (it == targets_.end() || it->second.gw != gw || it->second.gh != gh) return nullptr;
    return &it->second;
}

void VulkanBackend::ReleaseTarget(std::unordered_map<uint64_t, Target>::iterator it) {
    if (draw_rt_ == &it->second) draw_rt_ = nullptr;
    if (draw_ds_ == &it->second) draw_ds_ = nullptr;
    Retire(it->second.img);
    Retire(it->second.fb);
    targets_.erase(it);
}

// The game's effect buffers, smaller than the frame and of its shape (the game's 320x240 glow and blur, its 80x60),
// near the console's size. Their passes sample the frame and each other with a box of taps that grows with the scale
// (FillTexelConstants), so at the frame's scale they cost its fourth power: most of the GPU's frame at 3x. They are
// blurred anyway; square ones (reflections) and those drawn with a frame sized depth keep the frame's scale
float VulkanBackend::TargetScale(uint64_t key, uint32_t gw, uint32_t gh) const {
    const bool frame_shaped = uint64_t(gw) * guest_h_ == uint64_t(gh) * guest_w_;
    bool effect = gw < guest_w_ && frame_shaped && !full_scale_.count(key);
    if (effect) return std::min(scale_, kEffectScale);
    // 0.2.6: below GRAPHICS QUALITY MAX, targets of another shape than the frame (the shadow maps and reflections) are drawn
    // two RESOLUTION steps lower, never below the console's own size
    // base_scale_, not scale_: a replay leaves these targets as they are (in a replay the frame is at the same lines)
    if (!frame_shaped && !secondary_full_) {
        const uint32_t lines = uint32_t(std::lround(base_scale_ * guest_h_));
        return std::max(1.0f, float(game::SecondaryLines(lines)) / float(guest_h_));
    }
    return scale_;
}

Target* VulkanBackend::EnsureTarget(const Surface& s, bool depth) {
    if (!s.header) return nullptr;
    uint32_t data = mem::VirtualFromPhysical(s.data), gw, gh;
    SurfaceSize(s, gw, gh);
    uint64_t key = TargetMapKey(data, depth);
    auto it = targets_.find(key);
    if (it != targets_.end() && it->second.gw == gw && it->second.gh == gh) return &it->second;
    if (it != targets_.end()) {
        LOG_FIRST(40, "vulkan: target %08X%s %ux%u made again as %ux%u (header %08X size %08X)", data, depth ? " depth" : "", it->second.gw,
                  it->second.gh, gw, gh, s.header, s.size);
        ReleaseTarget(it);
    }
    Target t;
    t.depth = depth;
    t.gw = gw;
    t.gh = gh;
    float sc = TargetScale(key, gw, gh);
    t.w = std::max(1u, uint32_t(std::lround(gw * sc)));
    t.h = std::max(1u, uint32_t(std::lround(gh * sc)));
    VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                              (depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    if (!CreateImage(t.img, depth ? depth_fmt_ : kBgra, t.w, t.h, 1, 1, 1, usage, VK_IMAGE_VIEW_TYPE_2D)) {
        LOGE("vulkan: no %ux%u target", t.w, t.h);
        return nullptr;
    }
    // a new target starts cleared
    Transition(t.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (depth) {
        VkClearDepthStencilValue one{1, 0};
        VkImageSubresourceRange r{VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT | (t.img.stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0)), 0, 1, 0, 1};
        vkCmdClearDepthStencilImage(Cb(), t.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &one, 1, &r);
    } else {
        VkClearColorValue black{};
        VkImageSubresourceRange r{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(Cb(), t.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &r);
    }
    t.data = data;
    t.bytes = depth ? gw * gh * 4 : GuestPitch(gw) * gh;
    t.epoch = DirtyEpoch(data);
    t.sig = MemSig(data, t.bytes);
    Target& ref = targets_[key];
    ref = std::move(t);
    return &ref;
}

// A colour surface over rows of a presented frame buffer, as wide and so of its pitch: split screen's halves, the top
// one at the frame's own address and the bottom one 240 rows in, where each player's visual treatment is drawn. A
// target of their own never reached the frame, and the top one, at the frame's key, made the frame again every frame
// (black under the HUD). Drawn into the frame instead, rows down; sub_h is the surface's height
Target* VulkanBackend::FrameRegion(const Surface& s, uint32_t& rows, uint32_t& sub_h) {
    if (!s.header) return nullptr;
    uint32_t data = mem::VirtualFromPhysical(s.data), gw, gh;
    SurfaceSize(s, gw, gh);
    for (uint32_t f : presented_) {
        if (!f || data < f) continue;
        auto it = targets_.find(TargetMapKey(f, false));
        if (it == targets_.end()) continue;
        Target& t = it->second;
        uint32_t pitch = GuestPitch(gw), off = data - f;
        if (t.gw != gw || gh >= t.gh || off % pitch || off / pitch + gh > t.gh) continue;
        rows = off / pitch;
        sub_h = gh;
        return &t;
    }
    return nullptr;
}

// a colour target to draw or clear: a presented frame's rows (FrameRegion), else the surface's own
Target* VulkanBackend::EnsureColor(const Surface& s, uint32_t& rows, uint32_t& sub_h) {
    rows = sub_h = 0;
    if (Target* t = FrameRegion(s, rows, sub_h)) return t;
    return EnsureTarget(s, false);
}

// BGRA pixels into a new w x h image, left readable
bool VulkanBackend::PixelImage(Image& im, const std::vector<uint8_t>& px, uint32_t pitch, uint32_t w, uint32_t h) {
    if (!CreateImage(im, kBgra, w, h, 1, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                     VK_IMAGE_VIEW_TYPE_2D))
        return false;
    Alloc a = Upload(VkDeviceSize(w) * h * 4, 16);
    if (!a.cpu) return false;
    for (uint32_t y = 0; y < h; y++) std::memcpy(a.cpu + size_t(y) * w * 4, &px[size_t(y) * pitch], w * 4);
    Transition(im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy c{a.off, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {w, h, 1}};
    vkCmdCopyBufferToImage(Cb(), a.buf, im.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    Transition(im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return true;
}

// CPU pixels of a colour surface into its target, scaled; after a Sync only the changed ones, over the picture
void VulkanBackend::UploadTarget(Target& t, const Surface& s) {
    TextureDesc d;
    if (!DescribeSurface(s, d) && !Describe(s.header, d)) return;
    if (Format(d.format).depth) return;
    std::vector<uint8_t> px;
    uint32_t pitch;
    bool over = !t.drawn && d.width == t.gw && d.height == t.gh && t.read.size() == size_t(t.gw) * t.gh * 4;
    if (over) {
        pitch = t.gw * 4;
        px = LatchCpuChanges(t);
    } else {
        DecodeLevel(d, 0, 0, static_cast<const uint8_t*>(kernel::HostPtr(d.data)), nullptr, px, pitch);
    }
    Image tex;
    if (!PixelImage(tex, px, pitch, d.width, d.height)) return;
    float uv[4] = {0, 0, 1, 1};
    Blit(t.img, {{0, 0}, {t.w, t.h}}, tex, uv, {.alpha = true, .over = over});
    Retire(tex);
    t.epoch = DirtyEpoch(t.data);
    t.sig = MemSig(t.data, t.bytes);
}

// src over the rect of dst through the blit shader: its constants first, then the rendering
void VulkanBackend::Blit(Image& dst, const VkRect2D& to, Image& src, const float uvrect[4], const BlitOptions& o) {
    float c[8] = {uvrect[0], uvrect[1], uvrect[2], uvrect[3], o.gamma ? 1.0f : 0.0f, o.alpha ? 1.0f : 0.0f,
                  float(o.taps), o.mul};
    Alloc cb = Constants(c, sizeof(c));
    if (!cb.cpu) return;
    VkPipeline pipe = FullScreenPipeline(kBlitHlsl, "psmain", dst.fmt, VK_FORMAT_UNDEFINED, o.over);
    if (!pipe) return;
    Transition(src, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    Transition(lut_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    const VkImageView views[4] = {src.view, lut_.view, VK_NULL_HANDLE, VK_NULL_HANDLE};
    const VkSampler samplers[4] = {linear_, point_, point_, point_};
    VkDescriptorSet set = Set(views, samplers);
    BeginRender(&dst, nullptr);
    vkCmdBindPipeline(Cb(), VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    BindSet(set, cb.off, cb.off);
    SetViewport(float(to.offset.x), float(to.offset.y), float(to.extent.width), float(to.extent.height));
    SetScissor(0, 0, int32_t(dst.w), int32_t(dst.h));
    vkCmdDraw(Cb(), 3, 1, 0, 0);
}

// a copy of the target to read while drawing to it
Image* VulkanBackend::Feedback(Target& t) {
    if (!t.fb && !CreateImage(t.fb, t.img.fmt, t.w, t.h, 1, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                              VK_IMAGE_VIEW_TYPE_2D))
        return nullptr;
    Transition(t.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    Transition(t.fb, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageAspectFlags aspect = t.depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    VkImageCopy c{{aspect, 0, 0, 1}, {0, 0, 0}, {aspect, 0, 0, 1}, {0, 0, 0}, {t.w, t.h, 1}};
    vkCmdCopyImage(Cb(), t.img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t.fb.image,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    Transition(t.fb, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return &t.fb;
}

// a depth buffer drawn as colour into another depth buffer's memory: copied as depth
bool VulkanBackend::DepthCopy(const State& s) {
    TextureDesc d;
    if (!s.rt.header || !s.textures[0] || !Describe(s.textures[0], d) || Format(d.format).depth || d.cube ||
        d.depth != 1)
        return false;
    auto di = targets_.find(TargetMapKey(mem::VirtualFromPhysical(s.rt.data), true));
    auto si = targets_.find(TargetMapKey(d.data, true));
    if (di == targets_.end() || si == targets_.end() || di == si) return false;
    Target& dst = di->second;
    Target& src = si->second;
    Alloc cb = Constants(nullptr, 0);
    if (!cb.cpu) return false;
    VkPipeline pipe = FullScreenPipeline(kDepthHlsl, "psmain", VK_FORMAT_UNDEFINED, depth_fmt_, false);
    if (!pipe) return false;
    Transition(src.img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    const VkImageView views[4] = {src.img.view, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE};
    const VkSampler samplers[4] = {linear_, point_, point_, point_};
    VkDescriptorSet set = Set(views, samplers);
    BeginRender(nullptr, &dst.img);
    vkCmdBindPipeline(Cb(), VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    BindSet(set, cb.off, cb.off);
    SetViewport(0, 0, float(dst.w), float(dst.h));
    SetScissor(0, 0, int32_t(dst.w), int32_t(dst.h));
    vkCmdDraw(Cb(), 3, 1, 0, 0);
    dst.drawn = true;
    return true;
}

// src filtered into a new w x h BGRA image, left as a copy source
bool VulkanBackend::Shrink(Image& src, uint32_t w, uint32_t h, Image& down, uint32_t taps) {
    if (!down || down.w != w || down.h != h) {
        Retire(down);
        if (!CreateImage(down, kBgra, w, h, 1, 1, 1,
                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_VIEW_TYPE_2D))
            return false;
    }
    float uv[4] = {0, 0, 1, 1};
    Blit(down, {{0, 0}, {w, h}}, src, uv, {.alpha = true, .taps = taps});
    Transition(down, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    return true;
}

// the target as a guest sized BGRA copy source: itself, or shrunk into down
Image* VulkanBackend::CopySource(Target& t, Image& down) {
    if (t.depth) return nullptr;
    if (t.w != t.gw || t.h != t.gh) {
        uint32_t taps = uint32_t(std::ceil(float(t.w) / t.gw - 1e-3f));
        return Shrink(t.img, t.gw, t.gh, down, std::max(taps, 1u)) ? &down : nullptr;
    }
    Transition(t.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    return &t.img;
}

// a copy source to the CPU, rows packed; waits for the GPU
bool VulkanBackend::ReadBack(Image& im, uint32_t w, uint32_t h, std::vector<uint8_t>& out) {
    Buffer rb;
    if (!CreateBuffer(rb, VkDeviceSize(w) * h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true)) return false;
    VkBufferImageCopy c{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {w, h, 1}};
    vkCmdCopyImageToBuffer(Cb(), im.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb.buf, 1, &c);
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(Cb(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    if (!Submit(true, false)) return false;
    out.assign(rb.mem.map, rb.mem.map + size_t(w) * h * 4);
    Destroy(rb);
    return true;
}

// ---- draws

void VulkanBackend::EnsureVertexShader(const State& s, const Assembled& a, DrawShaders& sh) {
    if (auto it = shader_src_.find(sh.vkey); it != shader_src_.end()) {
        sh.vh = it->second;
        sh.vs = modules_[sh.vh];
        return;
    }
    if (TakePreloadedShader(sh.vkey, sh.vh, sh.vs)) {
        shader_src_[sh.vkey] = sh.vh;
        return;
    }
    std::string src = VertexHlsl(s, a, sh);
    const char* entry = "main";
    if (a.topology == Topology::Points) {
        std::string points = PointsHlsl(src);
        if (!points.empty()) {
            src = std::move(points);
            entry = "main_points";
        }
    }
    sh.vs = Module(src, entry, vkshader::Stage::Vertex, sh.vh);
    shader_src_[sh.vkey] = sh.vh;
    if (sh.vs && listed_.insert(sh.vkey).second) {
        const uint64_t rec[2] = {sh.vkey, sh.vh};
        Record(kListShader, rec, sizeof(rec));
    }
}

void VulkanBackend::EnsurePixelShader(const PixelKey& pk, DrawShaders& sh) {
    if (auto it = shader_src_.find(sh.pkey ^ kPixelKeySalt); it != shader_src_.end()) {
        sh.ph = it->second;
        sh.ps = modules_[sh.ph];
        return;
    }
    uint64_t key = sh.pkey ^ kPixelKeySalt;
    if (TakePreloadedShader(key, sh.ph, sh.ps)) {
        shader_src_[key] = sh.ph;
        return;
    }
    sh.ps = Module(PixelHlsl(pk), "main", vkshader::Stage::Pixel, sh.ph);
    shader_src_[key] = sh.ph;
    if (sh.ps && listed_.insert(key).second) {
        const uint64_t rec[2] = {key, sh.ph};
        Record(kListShader, rec, sizeof(rec));
    }
}

constexpr float kUpscaledMin = 1.01f;

VkImageView VulkanBackend::BindTargetTexture(const State& s, int stage, const TextureDesc& d, Target& t, bool box,
                                             DrawTextures& stages) {
    TexInfo& info = stages.info[stage];
    if (&t == draw_ds_) return VK_NULL_HANDLE;
    bool feedback = &t == draw_rt_;
    stages.rt[stage] = true;
    // 2026-12-17: the target the shadows' multiply draw samples is a shadow map; any other non-frame target is the ground's
    // reflection map (the puddles), which REFLECTIONS off cuts even while SHADOWS are on (DUGAAN: the multiply samples the map)
    if (!t.shadow_map && SimpleState(s, kMBlendEnable) && SimpleState(s, kMSrcBlend) == 0x306 && SimpleState(s, kMDestBlend) == 0x300) {
        t.shadow_map = true;
        hudlog::Hit(0, "shadowmap-seen");
    }
    if (!t.depth && LatchCpuWrite(t)) {
        Surface su;
        su.header = s.textures[size_t(stage)];
        UploadTarget(t, su);
    }
    info.kind = kTex2D;
    Target* rt = draw_rt_;
    float k = float(t.w) / (t.gw * stages.k[stage]);
    bool blur = rt && t.gw < guest_w_ && rt->gw < guest_w_;
    if (!t.depth && t.gw < guest_w_) stages.small = true;
    if (!t.depth && box && k > kUpscaledMin && rt && rt != &t && (blur || t.gw > rt->gw || t.gh > rt->gh)) {
        stages.wide[stage] = k;
        stages.blur[stage] = blur;
        info.flags |= kTexWide;
    }
    stages.fmt[stage] = t.img.fmt;
    if (feedback) {
        Image* fb = Feedback(t);
        return fb ? fb->view : VK_NULL_HANDLE;
    }
    if (t.depth) info.shadow = ShadowDepthKind(d.format);
    Transition(t.img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return t.img.view;
}

bool VulkanBackend::CreateTexture(Tex& tx, const TextureDesc& d, const FormatInfo& fi, uint64_t key) {
    Retire(tx.img);
    tx = Tex{};
    tx.d = d;
    bool bc = fi.compressed;
    tx.decode = bc && !bc_;
    switch (fi.host) {
        case Host::BC1: tx.fmt = VK_FORMAT_BC1_RGBA_UNORM_BLOCK; break;
        case Host::BC2: tx.fmt = VK_FORMAT_BC2_UNORM_BLOCK; break;
        case Host::BC3: tx.fmt = VK_FORMAT_BC3_UNORM_BLOCK; break;
        case Host::R32F: tx.fmt = VK_FORMAT_R32_SFLOAT; break;
        default: tx.fmt = kBgra; break;
    }
    if (tx.decode) tx.fmt = kBgra;
    // 0.2.8: GPUs without DXT (Mali, PowerVR) got every DXT1 texture as 32-bit BGRA, 8 times its size. Below GRAPHICS QUALITY MAX the
    // CPU packs it to 16 bits instead (half the texture memory and bandwidth the GPU reads each frame): R5G6B5, the shape DXT1's own
    // colours already have, or A1R5G5B5 when the texture uses the 1-bit alpha. MAX keeps 8-bit BGRA
    tx.max_q = game::TextureFull();
    if (tx.decode && !tx.max_q && fi.host == Host::BC1 && !d.cube && d.depth <= 1) {
        tx.pack = Bc1HasAlpha(static_cast<const uint8_t*>(kernel::HostPtr(d.data)), TotalSize(d)) ? 2 : 1;
        tx.fmt = tx.pack == 2 ? VK_FORMAT_A1R5G5B5_UNORM_PACK16 : VK_FORMAT_R5G6B5_UNORM_PACK16;
    }
    uint32_t w = d.width, h = d.height;
    tx.levels = d.levels;
    if (bc && ((w & 3) || (h & 3))) {
        w = (w + 3) & ~3u;
        h = (h + 3) & ~3u;
        tx.levels = 1;
    }
    VkImageViewType vt = d.cube ? VK_IMAGE_VIEW_TYPE_CUBE : d.depth > 1 ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D;
    if (!CreateImage(tx.img, tx.fmt, w, h, d.cube ? 1 : d.depth, d.cube ? 6 : 1, tx.levels,
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, vt, d.cube)) {
        textures_.erase(key);
        return false;
    }
    return true;
}

void VulkanBackend::UploadTexture(Tex& tx, const TextureDesc& d, const FormatInfo& fi, const uint8_t* p,
                                  const uint32_t* colours) {
    auto t = std::chrono::steady_clock::now();
    if (hudlog::On()) {
        hudlog::Count("upload");
        if (d.format == 0x0B) hudlog::Count("upload_p8");
    }
    if (p && d.width <= 1024 && d.height <= 1024 && !d.cube && hudlog::Budget(d.data, d.format == 0x0B && game::InMatch() ? 40 : 6)) {
        // what the texture holds as the game wrote it: all zero bytes means an empty font sheet or a missed upload
        const uint32_t n = std::min<uint32_t>(LevelSize(d, 0), 262144);
        uint32_t nz = 0, mx = 0;
        for (uint32_t i = 0; i < n; i++)
            if (p[i]) nz++, mx = std::max<uint32_t>(mx, p[i]);
        hudlog::Line("tex %08X %s %ux%u lv%u uploaded: %u of %u bytes not zero, largest byte %u", d.data, fi.name, d.width, d.height,
                     d.levels, nz, n, mx);
        // a P8 texture's palette (the strings of the match HUD are P8): without one, or with alpha 0 for the indexes the
        // texture uses, the text is invisible. Colours as the guest wrote them (ARGB); index 0 is usually clear.
        if (d.format == 0x0B) {
            if (!colours) {
                hudlog::Line("  pal %08X: NO PALETTE bound to this P8 texture", d.data);
            } else {
                uint32_t nza = 0, used_clear = 0;
                bool seen[256] = {};
                for (uint32_t i = 0; i < n; i++) seen[p[i]] = true;
                for (uint32_t i = 0; i < 256; i++) {
                    if (colours[i] >> 24) nza++;
                    if (seen[i] && !(colours[i] >> 24)) used_clear++;
                }
                hudlog::Line("  pal %08X: %u of 256 entries have alpha>0; %u used indexes have alpha 0; [0]=%08X [1]=%08X [2]=%08X [64]=%08X [126]=%08X [127]=%08X [255]=%08X",
                             d.data, nza, used_clear, colours[0], colours[1], colours[2], colours[64], colours[126], colours[127], colours[255]);
            }
        }
    }
    Transition(tx.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    uint32_t faces = d.cube ? 6 : 1;
    std::vector<uint8_t> px, decoded, packed;
    bool bc = fi.compressed && !tx.decode;
    uint32_t block = fi.host == Host::BC1 ? 8 : 16;
    for (uint32_t f = 0; f < faces; f++)
        for (uint32_t l = 0; l < tx.levels; l++) {
            uint32_t pitch;
            DecodeLevel(d, l, f, p, colours, px, pitch);
            uint32_t mw = std::max(tx.img.w >> l, 1u), mh = std::max(tx.img.h >> l, 1u), md = std::max(tx.img.d >> l, 1u);
            const std::vector<uint8_t>* src = &px;
            if (tx.decode) {
                DecodeDxt(fi.host, px, pitch, mw, mh, md, decoded);
                pitch = mw * 4;
                src = &decoded;
                if (tx.pack) {
                    // 0.2.8: BGRA bytes to 16 bits (rounded), rows of mw * 2 bytes
                    const size_t n = decoded.size() / 4;
                    packed.resize(n * 2);
                    const uint8_t* q = decoded.data();
                    for (size_t i = 0; i < n; i++, q += 4) {
                        const uint32_t b = q[0], g = q[1], r = q[2], a = q[3];
                        uint32_t v;
                        if (tx.pack == 1) v = ((r * 31 + 127) / 255) << 11 | ((g * 63 + 127) / 255) << 5 | ((b * 31 + 127) / 255);
                        else v = (a >= 128 ? 0x8000u : 0u) | ((r * 31 + 127) / 255) << 10 | ((g * 31 + 127) / 255) << 5 | ((b * 31 + 127) / 255);
                        packed[i * 2] = uint8_t(v);
                        packed[i * 2 + 1] = uint8_t(v >> 8);
                    }
                    pitch = mw * 2;
                    src = &packed;
                }
            }
            // rows as Vulkan reads them packed: block rows for DXT, texel rows else
            uint32_t row = bc ? std::max(1u, (mw + 3) / 4) * block : mw * (tx.pack ? 2u : 4u);
            uint32_t rows = bc ? std::max(1u, (mh + 3) / 4) : mh;
            size_t src_rows = pitch ? src->size() / pitch / md : 0;
            Alloc a = Upload(VkDeviceSize(row) * rows * md, 16);
            if (!a.cpu) {
                if (gpu_failed_) return;
                continue;
            }
            g_perf.tex_bytes += uint64_t(row) * rows * md;
            for (uint32_t z = 0; z < md; z++)
                for (uint32_t y = 0; y < rows; y++) {
                    uint8_t* dst = a.cpu + (size_t(z) * rows + y) * row;
                    if (y < src_rows) std::memcpy(dst, &(*src)[(size_t(z) * src_rows + y) * pitch], std::min(pitch, row));
                    else std::memset(dst, 0, row);
                }
            VkBufferImageCopy c{a.off, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, l, f, 1}, {0, 0, 0}, {mw, mh, md}};
            vkCmdCopyBufferToImage(Cb(), a.buf, tx.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        }
    Transition(tx.img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    g_perf.tex_ns += SinceNs(t);
    g_perf.texes++;
}

VkImageView VulkanBackend::BindGuestTexture(const State& s, int stage, const TextureDesc& d, const FormatInfo& fi,
                                            DrawTextures& stages) {
    TexInfo& info = stages.info[stage];
    StagePalette palette;
    ReadStagePalette(s, stage, d, palette);
    const uint64_t key = uint64_t(palette.va) << 32 | d.data;
    Tex& tx = textures_[key];
    bool same = SameTexture(tx, d) && tx.max_q == game::TextureFull();  // 0.2.8: made again when MAX is switched
    if (!same && !CreateTexture(tx, d, fi, key)) return VK_NULL_HANDLE;
    Tex& t = textures_[key];
    if (t.frame != presents_ + 1 || !same || t.palette != palette.hash) {
        t.frame = presents_ + 1;
        t.palette = palette.hash;
        // sampled each frame, whole every kWholeEvery frames, staggered: every texture hashed whole each frame was most
        // of the render thread's hashing. A change in place without a lock that the samples miss shows a few frames late.
        // One whole hash found the same kCalmTurns times running waits kWholeCalm frames: most of a race's textures never
        // change, and hashing them whole was still a twentieth of the render thread on a Mali phone
        constexpr uint64_t kWholeEvery = 8, kWholeCalm = 32;
        constexpr uint8_t kCalmTurns = 4;
        uint32_t total = TotalSize(d);
        uint64_t extra = DirtyEpoch(d.data) ^ palette.hash;
        uint64_t sig = MemSig(d.data, total, kSigSamples * kSigSampleBytes) ^ extra;
        uint64_t every = t.calm >= kCalmTurns ? kWholeCalm : kWholeEvery;
        bool turn = total > kSigSamples * kSigSampleBytes && (presents_ + (d.data >> 7)) % every == 0;
        uint64_t whole = turn ? MemSig(d.data, total) ^ extra : t.whole;
        // 0.2.0.devbug (bug #19, rev log-lengkap-2): with HUD LOG on, a small P8 texture (the HUD strips) is hashed WHOLE each
        // frame it is drawn. A change of its content counts as chg_p8; one that the sampled hash and the periodic whole hash
        // above would have shown only frames later is logged as MISSED CHANGE and uploaded at once (the experiment: if the
        // text appears with HUD LOG on, a late upload was the cause).
        bool hud_force = false;
        if (hudlog::On() && d.format == 0x0B && total <= kSigWholeMax) {
            const uint64_t content = MemSig(d.data, total);
            hudlog::Count("bind_p8");
            if (t.hudfull && content != t.hudfull) {
                hudlog::Count("chg_p8");
                if (same && sig == t.sig && whole == t.whole) {
                    hud_force = true;
                    hudlog::Count("missed_p8");
                    if (hudlog::Budget(uint64_t(d.data) << 8 | 77, 20))
                        hudlog::Line("MISSED CHANGE tex %08X P8 %ux%u: the sampled and periodic hashes saw no change, the whole content differs (uploaded now)", d.data, d.width, d.height);
                }
            }
            t.hudfull = content;
        }
        if (sig != t.sig || whole != t.whole || !same || hud_force) {
            t.sig = sig;
            t.whole = turn ? whole : MemSig(d.data, total) ^ extra;
            t.calm = 0;
            UploadTexture(t, d, fi, static_cast<const uint8_t*>(kernel::HostPtr(d.data)), palette.va ? palette.colours : nullptr);
        } else if (turn && t.calm < kCalmTurns) {
            t.calm++;
        }
    }
    Transition(t.img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (fi.depth) info.shadow = ShadowDepthKind(d.format);
    stages.fmt[stage] = t.fmt;
    stages.levels[stage] = t.levels;
    return t.img.view;
}

VkImageView VulkanBackend::BindTexture(const State& s, int stage, DrawTextures& stages) {
    TexInfo& info = stages.info[stage];
    info = {};
    stages.rt[stage] = false;
    stages.k[stage] = 1;
    stages.wide[stage] = 0;
    stages.fmt[stage] = kBgra;
    stages.levels[stage] = 1;
    TextureDesc d;
    if (!s.textures[size_t(stage)]) return VK_NULL_HANDLE;
    if (!Describe(s.textures[size_t(stage)], d)) {
        if (hudlog::Budget(uint64_t(d.data ? d.data : s.textures[size_t(stage)]) << 8 | 106, 1)) hudlog::Once("tex header %08X (stage %d): Describe FAILED, a black texture is used", s.textures[size_t(stage)], stage);
        return VK_NULL_HANDLE;
    }
    const FormatInfo& fi = Format(d.format);
    if (fi.host == Host::None) if (hudlog::Budget(uint64_t(d.data ? d.data : s.textures[size_t(stage)]) << 8 | 167, 1)) hudlog::Once("tex %08X format %02X (%s) is NOT SUPPORTED by the renderer", d.data, d.format, fi.name);
    info.kind = TextureKind(d);
    info.rect = d.linear;
    if (!d.cube && d.depth == 1 && !fi.compressed && !fi.depth)
        if (VkImageView v = BindFrameRegion(stage, d, stages)) {
            if (hudlog::Budget(uint64_t(d.data ? d.data : s.textures[size_t(stage)]) << 8 | 93, 1)) hudlog::Once("tex %08X %s %ux%u read from a presented frame (region)", d.data, fi.name, d.width, d.height);
            return v;
        }
    auto tit = targets_.find(TargetMapKey(d.data, fi.depth));
    // Diagnosis lapangan pelangi: hanya di Creation Zone (bar "Hide Menu"), tiap tekstur sekali, maks 80 baris di crash.log
    if (game::FeBarHideMenu()) {
        static std::set<uint64_t> seen;
        if (seen.size() < 300 && seen.insert(uint64_t(d.data) << 8 | (d.format & 0xFF)).second)
            crashlog::Line("pitch-tex: s%d %08X fmt=%02X(%s) %ux%u pitch=%u linear=%d rt=%d depth=%d", stage, d.data, unsigned(d.format),
                           fi.name, unsigned(d.width), unsigned(d.height), unsigned(d.pitch), int(d.linear), int(tit != targets_.end()),
                           int(fi.depth));
    }
    if (tit != targets_.end() && !d.cube && d.depth == 1 && !fi.compressed) {
        if (hudlog::Budget(uint64_t(d.data ? d.data : s.textures[size_t(stage)]) << 8 | 108, 1)) hudlog::Once("tex %08X %s %ux%u read from a RENDER TARGET (not from guest memory)", d.data, fi.name, d.width, d.height);
        return BindTargetTexture(s, stage, d, tit->second, true, stages);
    }
    if (tit != targets_.end() && d.cube && !fi.depth && !fi.compressed)
        if (VkImageView v = BindCubeTargets(stage, d, stages)) return v;
    return BindGuestTexture(s, stage, d, fi, stages);
}

// A presented frame's rows read as a texture of their own (FrameRegion's surfaces: split screen's visual treatment
// reads each player's half of the frame): the top half has the frame's address and bound the whole frame, both views
// squeezed into it, and the bottom one matched no target and read guest memory, black. Copied out of the frame, at
// each bind as Feedback is, since the pass draws over the rows it reads
VkImageView VulkanBackend::BindFrameRegion(int stage, const TextureDesc& d, DrawTextures& stages) {
    for (uint32_t f : presented_) {
        if (!f || d.data < f) continue;
        auto it = targets_.find(TargetMapKey(f, false));
        if (it == targets_.end()) continue;
        Target& t = it->second;
        uint32_t pitch = GuestPitch(d.width), off = d.data - f;
        if (t.gw != d.width || d.height >= t.gh || off % pitch || off / pitch + d.height > t.gh) continue;
        float sc = float(t.h) / t.gh;
        uint32_t y = std::min(t.h - 1, uint32_t(std::lround(off / pitch * sc)));
        uint32_t h = std::clamp(uint32_t(std::lround(d.height * sc)), 1u, t.h - y);
        Image& im = regions_[d.data];
        if (im && (im.w != t.w || im.h != h || im.fmt != t.img.fmt)) Retire(im);
        if (!im && !CreateImage(im, t.img.fmt, t.w, h, 1, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                VK_IMAGE_VIEW_TYPE_2D))
            return VK_NULL_HANDLE;
        Transition(t.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        Transition(im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageCopy c{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, int32_t(y), 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                      {0, 0, 0}, {t.w, h, 1}};
        vkCmdCopyImage(Cb(), t.img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, im.image,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        Transition(im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        stages.rt[stage] = true;
        stages.info[stage].kind = kTex2D;
        stages.fmt[stage] = im.fmt;
        return im.view;
    }
    return VK_NULL_HANDLE;
}

// a cube drawn face by face as six targets: guest memory never sees those draws, so the faces are copied into a cube
// of their scale, again when any of them was drawn since
VkImageView VulkanBackend::BindCubeTargets(int stage, const TextureDesc& d, DrawTextures& stages) {
    Target* faces[6];
    for (uint32_t f = 0; f < 6; f++) {
        auto it = targets_.find(TargetMapKey(d.data + f * FaceSize(d), false));
        if (it == targets_.end() || it->second.gw != d.width || it->second.gh != d.height) return VK_NULL_HANDLE;
        faces[f] = &it->second;
        faces[f]->cube_face = true;  // 0.2.9: Draw leaves it out when REFLECTIONS are off
        if (faces[f]->w != faces[0]->w || faces[f]->h != faces[0]->h) return VK_NULL_HANDLE;
    }
    CubeOfTargets& c = cubes_[d.data];
    uint32_t w = faces[0]->w, h = faces[0]->h;
    if (!c.img || c.img.w != w || c.img.h != h) {
        Retire(c.img);
        c = CubeOfTargets{};
        if (!CreateImage(c.img, kBgra, w, h, 1, 6, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                         VK_IMAGE_VIEW_TYPE_CUBE, true)) {
            cubes_.erase(d.data);
            return VK_NULL_HANDLE;
        }
        for (uint64_t& n : c.writes) n = ~0ull;
    }
    for (uint32_t f = 0; f < 6; f++) {
        Target& t = *faces[f];
        if (c.writes[f] == t.writes) continue;
        Transition(t.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        Transition(c.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageCopy r{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, f, 1}, {0, 0, 0}, {w, h, 1}};
        vkCmdCopyImage(Cb(), t.img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, c.img.image,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
        c.writes[f] = t.writes;
    }
    Transition(c.img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    stages.fmt[stage] = kBgra;
    stages.levels[stage] = 1;
    return c.img.view;
}

bool VulkanBackend::BindStageTextures(const State& s, DrawTextures& stages) {
    for (int i = 0; i < 4; i++) stages.view[i] = BindTexture(s, i, stages);
    // a stage without a texture reads a black one of its kind
    for (int i = 0; i < 4; i++) {
        if (stages.view[i]) continue;
        uint8_t kind = stages.info[i].kind;
        stages.view[i] = dummy_[kind == kTex3D ? 1 : kind == kTexCube ? 2 : 0].view;
        if (stages.info[i].shadow) stages.info[i].shadow = 0;
    }
    return true;
}

constexpr float kDepth24Max = 16777215.0f;

void VulkanBackend::KeyDepthStencil(const State& s, const Assembled& a, PsoKey& k) {
    k.zen = s.rs[kRsZEnable] != 0;
    if (k.zen) {
        k.zwrite = SimpleState(s, kMZWriteEnable) != 0;
        k.zfunc = SimpleState(s, kMZFunc);
    }
    k.sten = s.rs[kRsStencilEnable] != 0;
    if (k.sten) {
        k.sfunc = SimpleState(s, kMStencilFunc);
        k.smask = SimpleState(s, kMStencilMask) & 0xFF;
        k.swmask = SimpleState(s, kMStencilWriteMask) & 0xFF;
        k.sfail = s.rs[kRsStencilFail];
        k.szfail = SimpleState(s, kMStencilZFail);
        k.spass = SimpleState(s, kMStencilPass);
    }
    if (a.topology == Topology::Triangles && SimpleState(s, kMSolidOffsetEnable)) {
        k.zbias = int32_t(std::lround(Bits(SimpleState(s, kMDepthOffset)) * kDepth24Max / s.zscale));
        k.zslope = Bits(SimpleState(s, kMSlopeScale)) * (draw_ds_ ? float(draw_ds_->w) / draw_ds_->gw : 1.0f);
    }
}

void VulkanBackend::BuildPipelineKey(const State& s, const Assembled& a, const DrawShaders& sh, PsoKey& k) {
    std::memset(&k, 0, sizeof(k));
    k.vs = sh.vh;
    k.ps = sh.ph;
    k.regs = a.regs;
    for (int r = 0; r < 16; r++)
        if ((a.regs >> r) & 1) {
            const VertexElement& e = a.elements[size_t(r)];
            k.elements[r] = e.format | uint32_t(e.buffer) << 8 | uint32_t(e.offset) << 16;
        }
    k.buffers = a.buffer_count;
    for (uint32_t i = 0; i < a.buffer_count; i++) k.strides[i] = a.buffers[i].stride;
    k.topo = uint32_t(a.topology) | (a.strip ? 0x10 : 0);
    k.has_rt = draw_rt_ != nullptr;
    k.has_ds = draw_ds_ != nullptr;
    k.rtfmt = draw_rt_ ? uint32_t(draw_rt_->img.fmt) : 0;
    KeyBlend(s, k);
    if (k.has_ds) KeyDepthStencil(s, a, k);
    KeyRasterizer(s, a, k);
}


// 0.2.0.devbug: the diagnosis of the missing match HUD (src/common/hudlog.h). What a draw is made of, hashed; the text of it
// is written once, the first time the same draw is seen. Nothing here changes how anything is drawn.
struct HudKey {
    uint32_t tex[4][4];  // guest address, format, width | height << 16, levels | rt << 8 | describe failed << 9 | linear << 10
    uint32_t blend, src, dst, op, atest, afunc, aref, cwrite, zen, zwrite, cull;
    uint32_t topo, pretransformed, regs, stride, prog, ps, rtw, rth, combiners;
    uint32_t tss[10];
};

int HudSig(const State& s, const Assembled& a, const DrawShaders& sh, const DrawTextures& st, const Target* rt) {
    if (!hudlog::On()) return 0;  // HUD LOG off: no hashing, no text per draw
    HudKey k;
    std::memset(&k, 0, sizeof(k));
    for (int i = 0; i < 4; i++) {
        if (!s.textures[size_t(i)]) continue;
        TextureDesc d;
        if (!Describe(s.textures[size_t(i)], d)) {
            k.tex[i][0] = s.textures[size_t(i)];
            k.tex[i][3] = 1u << 9;
            continue;
        }
        k.tex[i][0] = d.data;
        k.tex[i][1] = d.format;
        k.tex[i][2] = d.width | d.height << 16;
        k.tex[i][3] = d.levels | uint32_t(st.rt[i]) << 8 | uint32_t(d.linear) << 10 | uint32_t(d.cube) << 11;
    }
    k.blend = SimpleState(s, kMBlendEnable);
    k.src = SimpleState(s, kMSrcBlend);
    k.dst = SimpleState(s, kMDestBlend);
    k.op = SimpleState(s, kMBlendOp);
    k.atest = SimpleState(s, kMAlphaTestEnable);
    k.afunc = SimpleState(s, kMAlphaFunc);
    k.aref = SimpleState(s, kMAlphaRef);
    k.cwrite = SimpleState(s, kMColorWriteEnable);
    k.zen = s.rs[kRsZEnable];
    k.zwrite = SimpleState(s, kMZWriteEnable);
    k.cull = s.rs[kRsCullMode];
    k.topo = uint32_t(a.topology) | (a.strip ? 0x10u : 0);
    k.pretransformed = a.pretransformed;
    k.regs = a.regs;
    k.stride = a.buffer_count ? a.buffers[0].stride : 0;
    k.prog = sh.prog;
    k.ps = s.ps ? 1 : 0;
    k.rtw = rt ? rt->gw : 0;
    k.rth = rt ? rt->gh : 0;
    k.combiners = SimpleState(s, kMPsCombinerCount);
    const auto& t0 = s.tss[0];
    k.tss[0] = t0[kTssColorOp], k.tss[1] = t0[kTssColorArg1], k.tss[2] = t0[kTssColorArg2], k.tss[3] = t0[kTssAlphaOp];
    k.tss[4] = t0[kTssAlphaArg1], k.tss[5] = t0[kTssAlphaArg2], k.tss[6] = t0[kTssAlphaKill], k.tss[7] = t0[kTssAddressU];
    k.tss[8] = t0[kTssMagFilter], k.tss[9] = t0[kTssTexCoordIndex];
    uint64_t h = 1469598103934665603ull;
    const uint8_t* b = reinterpret_cast<const uint8_t*>(&k);
    for (size_t i = 0; i < sizeof(k); i++) h = (h ^ b[i]) * 1099511628211ull;
    if (int id = hudlog::Find(h); id >= 0) return id;
    char text[900];
    int n = 0;
    for (int i = 0; i < 4; i++) {
        if (!k.tex[i][0]) continue;
        if (k.tex[i][3] & (1u << 9)) {
            n += std::snprintf(text + n, sizeof(text) - size_t(n), "tex%d=hdr%08X DESCRIBE-FAILED(black used) ", i, k.tex[i][0]);
            continue;
        }
        const FormatInfo& fi = Format(k.tex[i][1]);
        n += std::snprintf(text + n, sizeof(text) - size_t(n), "tex%d=%08X %s(%02X)%s %ux%u lv%u%s%s%s ", i, k.tex[i][0], fi.name,
                           k.tex[i][1], fi.host == Host::None ? "(UNSUPPORTED)" : "", k.tex[i][2] & 0xFFFF, k.tex[i][2] >> 16,
                           k.tex[i][3] & 0xFF, (k.tex[i][3] & 0x100) ? " TARGET" : "", (k.tex[i][3] & 0x400) ? " lin" : "",
                           (k.tex[i][3] & 0x800) ? " CUBE" : "");
    }
    if (!k.tex[0][0] && !k.tex[1][0] && !k.tex[2][0] && !k.tex[3][0]) n += std::snprintf(text + n, sizeof(text) - size_t(n), "notex ");
    n += std::snprintf(text + n, sizeof(text) - size_t(n),
                       "| blend=%u src=%X dst=%X op=%X atest=%u func=%X ref=%X colorwrite=%X z=%u zw=%u cull=%X | topo=%X rhw=%u regs=%04X "
                       "stride=%u prog=%u ps=%u comb=%u | target=%ux%u | tss0 col=%X/%X/%X alpha=%X/%X/%X kill=%X addr=%X mag=%X uv=%X",
                       k.blend, k.src, k.dst, k.op, k.atest, k.afunc, k.aref, k.cwrite, k.zen, k.zwrite, k.cull, k.topo,
                       k.pretransformed, k.regs, k.stride, k.prog, k.ps, k.combiners, k.rtw, k.rth, k.tss[0], k.tss[1], k.tss[2],
                       k.tss[3], k.tss[4], k.tss[5], k.tss[6], k.tss[7], k.tss[8], k.tss[9]);
    return hudlog::Add(h, text);
}

// 2026-12-17: FX TABLE and manual cut (HUD LOG on, in a match). Finding which draws make the wet ground by reading the log:
//  1) every ~5 s the draws into the frame since the last table are summed per signature: "fxtab ..." header, then the busiest 30
//     "  S<id> n=<draws> (<per frame>/frame) cube=<0|1> blend=<0|1> src=<X> dst=<X> z=<0|1>"; S<id>'s text (textures with CUBE/TARGET,
//     formats, sizes, texgen `uv=`) is the line "S<id>: ..." written the first time the draw is seen;
//  2) the file logs/cut_sig (numbers = S<id>, spaces or lines apart, # starts a comment) is read again every ~1 s; in a match, a draw
//     with one of those signatures is left out ("cut-manual" in the sum: line). Put the ids of one suspect group, watch the ground,
//     take them out, try the next: the group that removes the puddles is the reflection.
struct FxStat {
    uint32_t n = 0;
    uint8_t cube = 0, blend = 0, zen = 0;
    uint32_t src = 0, dst = 0;
};

std::vector<int> ReadCutSigs() {
    std::vector<int> v;
    std::FILE* f = std::fopen("/storage/emulated/0/PrdnID/Burnout3/logs/cut_sig", "rb");
    if (!f) f = std::fopen("logs/cut_sig", "rb");
    if (!f) return v;
    char line[256];
    while (std::fgets(line, sizeof(line), f)) {
        for (char* c = line; *c; c++)
            if (*c == '#') {
                *c = 0;
                break;
            }
        for (const char* c = line; *c;) {
            if (*c >= '0' && *c <= '9') {
                char* end = nullptr;
                v.push_back(int(std::strtol(c, &end, 10)));
                c = end;
            } else {
                c++;
            }
        }
    }
    std::fclose(f);
    return v;
}

bool ManualCutSig(int sig, uint64_t present) {
    static std::vector<int> ids;
    static uint64_t read_at = ~0ull;
    if (present / 60 != read_at) {
        read_at = present / 60;
        std::vector<int> now = ReadCutSigs();
        if (now != ids) {
            ids = now;
            hudlog::Line("cut_sig: %zu tanda tangan dipotong di pertandingan", ids.size());
        }
    }
    return std::find(ids.begin(), ids.end(), sig) != ids.end();
}

// 0.2.0.devbug, bug #19: everything still suspected, gathered by one build. Only with HUD LOG on.
// The experiment: in a match the text draws (24-byte vertices) go through 6 phases of 8 s each (48 s a round):
// 0 = as is, 1 = depth and stencil off, 2 = + the pixel shader replaced by texture x vertex colour, 3 and 4 = + blend and
// alpha test off (the strips show as solid boxes; 3 and 4 are identical in code), 5 = as 0 but the game's own depth-only
// plates (colour write 0, depth write on: S609) are skipped. The first phase the text appears in names the cause.
// [devbug9] a text draw is now a P8 strip (format 0x0B) OR the A8R8G8B8 glyph atlas (0x06: S606, S609, S610), which carries the
// match text; before, only P8 strips went through the phases.
bool HudTextDraw(const State& s, const Assembled& a) {
    if (!hudlog::On() || !a.buffer_count || !a.buffers[0].src || a.buffers[0].stride != 24 || !s.textures[0]) return false;
    TextureDesc d;
    return Describe(s.textures[0], d) && (d.format == 0x0B || d.format == 0x06);
}

int HudPhase() {
    // [devbug13] the phase experiment (depth/shader/blend off) found nothing (user: no text in any phase) and its artefacts
    // (opaque boxes) mislead screenshots: phase 0 always, unless the empty file logs/hud_phase exists.
    static const bool cycle = [] {
        std::FILE* f = std::fopen("/storage/emulated/0/PrdnID/Burnout3/logs/hud_phase", "rb");
        if (!f) f = std::fopen("logs/hud_phase", "rb");
        if (f) std::fclose(f);
        return f != nullptr;
    }();
    if (!cycle) return 0;
    static const auto t0 = std::chrono::steady_clock::now();
    static int last = -1;
    const int phase = int(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - t0).count() / 8 % 6);
    if (phase != last) {
        last = phase;
        const std::time_t now = std::time(nullptr);
        std::tm tm{};
        localtime_r(&now, &tm);
        hudlog::Line("PHASE %d begins at clock %02d:%02d:%02d", phase, tm.tm_hour, tm.tm_min, tm.tm_sec);
    }
    return phase;
}

// 0.2.0.devbug8 [rev log-lengkap-8] (bug #19): the HUD text of a match is drawn as QUADS (24-byte vertices) that sample a 512x512
// A8R8G8B8 glyph atlas (first a black copy, then a white one with alpha 0x64). This reads the atlas as the host sees it (decoded
// from guest memory, as UploadTexture does) and counts, inside the texcoord rectangle of THIS draw, the texels with alpha > 0.
// Empty rectangle = the glyphs are not in the texture the host reads (late or missed update); filled rectangle with the text
// still invisible = the fault is in the pixel path. The rectangle's hash is logged so a later line shows whether it changed.
void HudAtlasProbe(const State& s, const Assembled& a, int hsig, uint64_t present) {
    if (!hudlog::On() || !game::InMatch() || !a.buffer_count || !a.buffers[0].src || a.buffers[0].stride != 24 || !s.textures[0]) return;
    const bool first = hudlog::Budget(uint64_t(hsig) << 8 | 210, 2);
    const bool later = !first && present % 1200 < 120 && hudlog::Budget((present / 1200) << 24 | uint64_t(hsig) << 8 | 211, 1);
    // [devbug13] replay-only detail: one fresh look per signature while the REPLAY hud is up (the X/A icons and the replay's text)
    const bool rp = hudlog::Replay();
    const bool rfirst = rp && hudlog::Budget(0x5250000000ull | uint64_t(hsig) << 8 | 212, 1);
    if (!first && !later && !rfirst) return;
    TextureDesc d;
    if (!Describe(s.textures[0], d) || d.format != 0x06 || d.cube || d.depth > 1 || d.width > 1024 || d.height > 1024) return;
    const uint32_t nvert = std::min<uint32_t>(a.buffers[0].bytes / 24, 64);
    if (!nvert) return;
    float u0 = 1e30f, v0 = 1e30f, u1 = -1e30f, v1 = -1e30f;
    for (uint32_t v = 0; v < nvert; v++) {
        float uv[2];
        std::memcpy(uv, a.buffers[0].src + size_t(v) * 24 + 16, 8);
        u0 = std::min(u0, uv[0]), u1 = std::max(u1, uv[0]), v0 = std::min(v0, uv[1]), v1 = std::max(v1, uv[1]);
    }
    uint32_t col = 0;
    std::memcpy(&col, a.buffers[0].src + 12, 4);
    std::vector<uint8_t> out;
    uint32_t pitch = 0;
    DecodeLevel(d, 0, 0, static_cast<const uint8_t*>(kernel::HostPtr(d.data)), nullptr, out, pitch);
    if (out.size() < size_t(pitch) * d.height || pitch < d.width * 4) {
        hudlog::Line("S%d atlas: decode FAILED tex=%08X %ux%u", hsig, d.data, d.width, d.height);
        return;
    }
    auto clampi = [](float f, uint32_t hi) { return uint32_t(std::clamp(int32_t(f), 0, int32_t(hi))); };
    const uint32_t x0 = clampi(u0 * float(d.width), d.width), x1 = clampi(u1 * float(d.width) + 1.0f, d.width);
    const uint32_t y0 = clampi(v0 * float(d.height), d.height), y1 = clampi(v1 * float(d.height) + 1.0f, d.height);
    uint32_t texels = 0, alpha_on = 0, rgb_on = 0, amax = 0;
    uint64_t h = 1469598103934665603ull;
    for (uint32_t y = y0; y < y1; y++)
        for (uint32_t x = x0; x < x1; x++) {
            const uint8_t* px = out.data() + size_t(y) * pitch + size_t(x) * 4;  // B G R A
            texels++;
            if (px[3]) alpha_on++;
            if (px[0] | px[1] | px[2]) rgb_on++;
            amax = std::max<uint32_t>(amax, px[3]);
            h = (h ^ (uint64_t(px[3]) << 8 | px[0])) * 1099511628211ull;
        }
    uint32_t whole_alpha = 0;
    for (uint32_t y = 0; y < d.height; y++)
        for (uint32_t x = 0; x < d.width; x++) whole_alpha += out[size_t(y) * pitch + size_t(x) * 4 + 3] != 0;
    hudlog::Count(alpha_on ? "atlas_full" : "atlas_empty");
    hudlog::Line("S%d atlas%s: tex=%08X %ux%u linear=%d vcol0=%08X uv=(%.4f,%.4f)-(%.4f,%.4f) texels=%u alpha>0=%u rgb>0=%u alphamax=%u rect_hash=%016llX whole_alpha>0=%u of %u",
                 hsig, first ? "" : " (later)", d.data, d.width, d.height, d.linear ? 1 : 0, col, double(u0), double(v0), double(u1), double(v1),
                 texels, alpha_on, rgb_on, amax, static_cast<unsigned long long>(h), whole_alpha, d.width * d.height);
    // [devbug10] ASCII picture of the rectangle (alpha as ' .:-=+*#%@', 'o' where alpha is 0 but rgb is not): shows if the glyphs the host
    // decodes are letters or scrambled (swizzle/pitch fault). At most 8 pictures per log, only rectangles the size of a text run.
    if (texels >= (rp ? 16u : 200u) && texels <= 9000 && x1 > x0 && y1 > y0 && (rp ? hudlog::Budget(0xA5C12000ull, 30) : hudlog::Budget(0xA5C11000ull, 8))) {
        const uint32_t cols = std::min<uint32_t>(x1 - x0, 96), rows = std::min<uint32_t>((y1 - y0 + 1) / 2, 24);
        static const char kRamp[] = " .:-=+*#%@";
        std::string pic = "=== ATLAS PICTURE S" + std::to_string(hsig) + " rect x" + std::to_string(x0) + ".." + std::to_string(x1) + " y" +
                          std::to_string(y0) + ".." + std::to_string(y1) + "\n";
        for (uint32_t r = 0; r < rows; r++) {
            for (uint32_t c = 0; c < cols; c++) {
                const uint32_t x = x0 + c * (x1 - x0) / cols, y = y0 + r * (y1 - y0) / rows;
                const uint8_t* px = out.data() + size_t(y) * pitch + size_t(x) * 4;
                pic += px[3] ? kRamp[px[3] * 9 / 255] : ((px[0] | px[1] | px[2]) ? 'o' : ' ');
            }
            pic += '\n';
        }
        pic += "=== END";
        hudlog::Block(pic.c_str());
    }
}

std::string HudHex(const void* p, size_t n) {
    static const char kDigit[] = "0123456789ABCDEF";
    const uint8_t* b = static_cast<const uint8_t*>(p);
    std::string out;
    for (size_t i = 0; i < n; i++) {
        out += kDigit[b[i] >> 4];
        out += kDigit[b[i] & 15];
        if (i % 64 == 63 && i + 1 < n) out += '\n';
    }
    return out;
}

void HudDeep(const State& s, const Assembled& a, const DrawShaders& sh, const PixelKey& pk, int hsig) {
    char line[800];
    // the shaders the translator made, once each
    const std::string vs = VertexHlsl(s, a, sh);
    const uint64_t vh = Hash(vs.data(), vs.size());
    if (hudlog::Budget(vh ^ 0x5653, 1)) {
        std::snprintf(line, sizeof(line), "=== VS %016llX (first used by S%d)", static_cast<unsigned long long>(vh), hsig);
        hudlog::Block(line);
        hudlog::Block(vs.c_str());
        hudlog::Block("=== END");
    }
    const std::string ps = PixelHlsl(pk);
    const uint64_t ph = Hash(ps.data(), ps.size());
    if (hudlog::Budget(ph ^ 0x5053, 1)) {
        std::snprintf(line, sizeof(line), "=== PS %016llX (first used by S%d)", static_cast<unsigned long long>(ph), hsig);
        hudlog::Block(line);
        hudlog::Block(ps.c_str());
        hudlog::Block("=== END");
    }
    if (!hudlog::Budget(uint64_t(hsig) << 8 | 202, 1)) return;
    hudlog::Line("S%d deep: vs=%016llX ps=%016llX", hsig, static_cast<unsigned long long>(vh), static_cast<unsigned long long>(ph));
    for (int i = 0; i < 8; i++)
        hudlog::Line("S%d comb%d: rgb_in=%08X a_in=%08X rgb_out=%08X a_out=%08X c0=%08X c1=%08X", hsig, i, pk.rgb_in[i], pk.a_in[i],
                     pk.rgb_out[i], pk.a_out[i], SimpleState(s, kMPsConstant0 + i * 4), SimpleState(s, kMPsConstant1 + i * 4));
    hudlog::Line("S%d final: abcd=%08X efg=%08X fc0=%08X fc1=%08X count=%X modes=%X input=%X dot=%X compare=%X alphakill=%X tfactor=%08X",
                 hsig, pk.final_abcd, pk.final_efg, SimpleState(s, kMPsFinalConstant0), SimpleState(s, kMPsFinalConstant1), pk.count,
                 pk.tex_modes, pk.input_texture, pk.dot_mapping, pk.compare_mode, pk.alphakill, s.rs[kRsTextureFactor]);
    hudlog::Line("S%d depth: zenable=%u zfunc=%X zwrite=%u stencil=%u sfunc=%X sref=%u zoffset=%u alphatest=%u afunc=%X aref=%u", hsig,
                 s.rs[kRsZEnable], SimpleState(s, kMZFunc), SimpleState(s, kMZWriteEnable), s.rs[kRsStencilEnable],
                 SimpleState(s, kMStencilFunc), SimpleState(s, kMStencilRef), SimpleState(s, kMSolidOffsetEnable),
                 SimpleState(s, kMAlphaTestEnable), SimpleState(s, kMAlphaFunc), SimpleState(s, kMAlphaRef));
    // all 192 vertex constants (c-96..c95, the viewport's among them)
    std::string cs = "=== VSC S" + std::to_string(hsig);
    for (size_t r = 0; r < s.vsc.size(); r++) {
        const auto& q = s.vsc[r];
        if (q[0] == 0 && q[1] == 0 && q[2] == 0 && q[3] == 0) continue;
        std::snprintf(line, sizeof(line), "\nc%d=(%g,%g,%g,%g)", int(r) - 96, double(q[0]), double(q[1]), double(q[2]), double(q[3]));
        cs += line;
    }
    hudlog::Block(cs.c_str());
    const uint32_t vbytes = std::min<uint32_t>(a.buffers[0].bytes, 24 * 40);
    std::snprintf(line, sizeof(line), "=== VERTICES S%d (%u bytes, regs %X)", hsig, vbytes, unsigned(a.regs));
    hudlog::Block(line);
    hudlog::Block(HudHex(a.buffers[0].src, vbytes).c_str());
    // the texture as the game holds it now and the palette of this very draw, to render the string off the phone
    TextureDesc d;
    if (!game::InMatch() || !s.textures[0] || !Describe(s.textures[0], d) || d.format != 0x0B) return;  // dump cap kept for the match
    StagePalette palette;
    ReadStagePalette(s, 0, d, palette);
    const uint32_t n = LevelSize(d, 0);
    static uint32_t dumped = 0;
    if (dumped + n > 1536 * 1024 || !hudlog::Budget(uint64_t(d.data) << 32 | palette.va, 1)) return;
    dumped += n;
    std::snprintf(line, sizeof(line), "=== PALETTE S%d va=%08X", hsig, palette.va);
    hudlog::Block(line);
    hudlog::Block(HudHex(palette.colours, sizeof(palette.colours)).c_str());
    std::snprintf(line, sizeof(line), "=== TEXTURE S%d data=%08X %ux%u linear=%d pitch=%u bytes=%u", hsig, d.data, d.width, d.height,
                  int(d.linear), d.pitch, n);
    hudlog::Block(line);
    hudlog::Block(HudHex(kernel::HostPtr(d.data), n).c_str());
    hudlog::Block("=== END");
}

void VulkanBackend::Draw(const State& s, uint32_t prim, uint32_t start, uint32_t count, const uint8_t* indices) {
    int hsig = 0;
    if (gpu_failed_) return;
    if (DepthCopy(s)) {
        hudlog::Hit(0, "depthcopy");
        return;
    }
    Assembled& a = asm_;
    if (!Assemble(s, prim, start, count, indices, a)) {
        hudlog::Hit(0, "assemble-empty");
        return;
    }

    // the targets, CPU writes to them first
    uint32_t rows, sub_h;
    Target* rt = EnsureColor(s.rt, rows, sub_h);
    Target* ds = s.rs[kRsZEnable] || s.rs[kRsStencilEnable] ? EnsureTarget(s.zs, true) : nullptr;
    // the zeta has a pitch of its own: a depth buffer wider than the target (the game's is the multisampled 1280x480
    // under its 640x480 frame) serves its top left corner; one smaller cannot
    if (rt && ds && (rt->w > ds->w || rt->h > ds->h)) {
        LOG_FIRST(16, "vulkan: depth %08X %ux%u dropped for the larger target %08X %ux%u", s.zs.data, ds->w, ds->h, s.rt.data, rt->w, rt->h);
        ds = nullptr;
    }
    // a target and depth of different scales (an effect sized one with the other): the smaller is made again at the
    // frame's scale, as it is from then on
    if (rt && ds && std::fabs(float(rt->w) / rt->gw - float(ds->w) / ds->gw) > 0.01f) {
        bool depth_smaller = float(ds->w) / ds->gw < float(rt->w) / rt->gw;
        const Surface& su = depth_smaller ? s.zs : s.rt;
        uint64_t key = TargetMapKey(mem::VirtualFromPhysical(su.data), depth_smaller);
        LOG_FIRST(16, "vulkan: %s %08X drawn with a %s of another scale, made at the frame's", depth_smaller ? "depth" : "target",
                  su.data, depth_smaller ? "target" : "depth");
        full_scale_.insert(key);
        ReleaseTarget(targets_.find(key));
        rt = EnsureColor(s.rt, rows, sub_h);
        ds = EnsureTarget(s.zs, true);
        if (rt && ds && (rt->w > ds->w || rt->h > ds->h)) ds = nullptr;
    }
    if (!rt && !ds) {
        hudlog::Hit(0, "no-target");
        return;
    }
    // 0.2.9: REFLECTIONS off (GRAPHICS QUALITY LOW, or CUSTOM), in a match: nothing is drawn into a face of the car's reflection
    // cube, and, with SHADOWS off too, nothing into any other target of another shape than the frame (shadow maps, the ground's
    // reflection map). The 320x240 style effect targets are frame shaped and stay (BLOOM has its own switch). DUGAAN: that every
    // such target in a match is one of those; a face left as it was made (cleared) is sampled as is, so a reflection comes out empty.
    // A cube face is known only once it has been sampled as one (cube_face), so the first frame draws it
    if (!game::ReflectionsOn() && game::MatchRenderTweaks()) {
        const Target* dst = rt ? rt : ds;
        if (uint64_t(dst->gw) * guest_h_ != uint64_t(dst->gh) * guest_w_ && (dst->cube_face || !game::ShadowsOn() || !dst->shadow_map)) {
            hudlog::Hit(0, "cut-secondary");
            return;
        }
    }
    // a frame's rows: the CPU's pixels are the frame's, its own upload
    if (rt && !sub_h && LatchCpuWrite(*rt)) UploadTarget(*rt, s.rt);
    draw_rt_ = rt;
    draw_ds_ = ds;

    DrawShaders sh = ClassifyShaders(s, a);
    if (sh.prog) EnsureProgramHash(s);
    sh.vkey = VertexKey(s, a, sh);
    EnsureVertexShader(s, a, sh);

    DrawTextures stages;
    if (!BindStageTextures(s, stages) || !draw_rt_ && !draw_ds_) {
        hudlog::Hit(0, "bind-failed");
        return;
    }
    hsig = HudSig(s, a, sh, stages, draw_rt_);
    // 2026-12-17: FX TABLE and cut_sig (see ManualCutSig). Needs HUD LOG on (hsig is 0 without it)
    if (hsig > 0 && game::MatchRenderTweaks()) {
        static std::unordered_map<int, FxStat> tab;
        static uint64_t since = 0;
        static bool cut_seen = false;
        if (draw_rt_ && draw_rt_->gw == guest_w_ && draw_rt_->gh == guest_h_) {
            FxStat& st = tab[hsig];
            if (!st.n) {
                st.blend = SimpleState(s, kMBlendEnable) ? 1 : 0;
                st.src = SimpleState(s, kMSrcBlend), st.dst = SimpleState(s, kMDestBlend);
                st.zen = s.rs[kRsZEnable] ? 1 : 0;
                for (int i = 0; i < 4; i++)
                    if (stages.info[i].kind == kTexCube) st.cube = 1;
            }
            st.n++;
        }
        if (presents_ % 300 == 0 && presents_ != since) {
            const uint64_t frames = since ? presents_ - since : 300;
            since = presents_;
            std::vector<std::pair<int, FxStat>> rows(tab.begin(), tab.end());
            std::sort(rows.begin(), rows.end(), [](const auto& x, const auto& y) { return x.second.n > y.second.n; });
            uint32_t total = 0;
            for (const auto& r : rows) total += r.second.n;
            hudlog::Line("fxtab: frame=%llu jendela=%llu frame draw_ke_frame=%u tanda_tangan=%zu REFLECTIONS=%s SHADOWS=%s",
                         static_cast<unsigned long long>(presents_), static_cast<unsigned long long>(frames), total, rows.size(),
                         game::ReflectionsOn() ? "ON" : "OFF", game::ShadowsOn() ? "ON" : "OFF");
            for (size_t i = 0; i < rows.size() && i < 30; i++) {
                const FxStat& st = rows[i].second;
                hudlog::Line("  S%d n=%u (%.1f/frame) cube=%u blend=%u src=%X dst=%X z=%u", rows[i].first, st.n,
                             double(st.n) / double(frames ? frames : 1), st.cube, st.blend, st.src, st.dst, st.zen);
            }
            tab.clear();
        }
        (void)cut_seen;
        if (ManualCutSig(hsig, presents_)) {
            hudlog::Hit(hsig, "cut-manual");
            return;
        }
    }
    // the whole draw order of 4 frames of a match: what is drawn over the text, and into which surface
    if (hudlog::On() && game::InMatch()) {
        static uint64_t frame = ~0ull;
        static int frames = 0;
        if (frames < 4 && presents_ % 600 == 0 && presents_ != frame) frame = presents_, frames++;
        if (presents_ == frame)
            hudlog::Line("F%llu S%d rt=%p %ux%u ds=%p", static_cast<unsigned long long>(frame), hsig, static_cast<const void*>(draw_rt_),
                         draw_rt_ ? draw_rt_->gw : 0, draw_rt_ ? draw_rt_->gh : 0, static_cast<const void*>(draw_ds_));
    }
    // BLOOM off: the glow, the frame shrunk to 160x120 and blurred, is not added back onto the frame (ONE + ONE)
    if (!game::BloomOn() && stages.small && draw_rt_ && draw_rt_->gw == guest_w_ && draw_rt_->gh == guest_h_ &&
        SimpleState(s, kMBlendEnable) && SimpleState(s, kMSrcBlend) == kBlendOne && SimpleState(s, kMDestBlend) == kBlendOne) {
        hudlog::Hit(hsig, "cut-bloom");
        return;
    }
    // SHADOWS off: the trees' and buildings' shadows on the road are the frame's one 2x multiply (DST_COLOR, SRC_COLOR)
    constexpr uint32_t kBlendDstColor = 0x306, kBlendSrcColor = 0x300;
    if (!game::ShadowsOn() && draw_rt_ && draw_rt_->gw == guest_w_ && draw_rt_->gh == guest_h_ &&
        SimpleState(s, kMBlendEnable) && SimpleState(s, kMSrcBlend) == kBlendDstColor &&
        SimpleState(s, kMDestBlend) == kBlendSrcColor) {
        hudlog::Hit(hsig, "cut-shadow");
        return;
    }
    // 2026-12-17: REFLECTIONS off, in a match: the ground's wet look is not a render target (a log of a match shows one pass,
    // the frame) but the materials' own "reflection" (an environment map sampled in the frame). A draw into the frame that
    // samples a cube texture and is blended ADDITIVELY (dest ONE) is such a reflection laid over the surface: left out.
    // The same draws are counted by blend (cube_src_dst) so a HUD LOG shows which ones a match has. DUGAAN: that the ground's
    // puddle reflection is such an overlay; a reflection done in the surface's one pass (no blend) is not touched.
    if (game::MatchRenderTweaks() && draw_rt_ && draw_rt_->gw == guest_w_ && draw_rt_->gh == guest_h_) {
        bool cube = false;
        for (int i = 0; i < 4; i++)
            if (stages.info[i].kind == kTexCube) cube = true;
        if (cube) {
            char key[32];
            std::snprintf(key, sizeof(key), "cube_%u_%u", SimpleState(s, kMBlendEnable) ? SimpleState(s, kMSrcBlend) : 0xFFu,
                          SimpleState(s, kMBlendEnable) ? SimpleState(s, kMDestBlend) : 0xFFu);
            hudlog::Count(key);
            if (!game::ReflectionsOn() && SimpleState(s, kMBlendEnable) && SimpleState(s, kMDestBlend) == kBlendOne) {
                hudlog::Hit(hsig, "cut-reflect-add");
                return;
            }
        }
    }
    PixelKey pk = MakePixelKey(s, stages.info);
    const PixelKey pk_game = pk;
    const bool text = HudTextDraw(s, a);
    bool text_p8 = false;
    if (text) {
        TextureDesc td0;
        text_p8 = Describe(s.textures[0], td0) && td0.format == 0x0B;
    }
    const int phase = text && game::MatchRenderTweaks() ? HudPhase() : 0;
    // phase 5 is "as is" except for the depth-only plates, so the cumulative steps below use fx, not phase
    const int fx = phase == 5 ? 0 : phase;
    if (phase >= 0 && text && game::MatchRenderTweaks()) {
        char key[16];
        std::snprintf(key, sizeof(key), "ph%d_txt", phase);
        hudlog::Count(key);
    }
    if (fx >= 2) {
        // texture x vertex colour, fixed function (D3DTOP_MODULATE 4, D3DTA_TEXTURE 2, D3DTA_CURRENT 1, DISABLE 1)
        const uint32_t modulate[9] = {4, 2, 1, 0, 4, 2, 1, 0, 1};
        pk.programmable = pk.count = pk.final_abcd = pk.final_efg = 0;
        pk.tex_modes = pk.dot_mapping = pk.input_texture = pk.compare_mode = 0;
        std::memset(pk.rgb_in, 0, sizeof(pk.rgb_in));
        std::memset(pk.rgb_out, 0, sizeof(pk.rgb_out));
        std::memset(pk.a_in, 0, sizeof(pk.a_in));
        std::memset(pk.a_out, 0, sizeof(pk.a_out));
        std::memcpy(pk.ff[0], modulate, sizeof(modulate));
        pk.ff[1][0] = 1;
        pk.proj = 3;
    }
    if (last_ps_ && !std::memcmp(&pk, &last_pk_, sizeof(pk))) {
        sh.pkey = last_pkey_;
        sh.ph = last_ph_;
        sh.ps = last_ps_;
    } else {
        sh.pkey = Hash(&pk, sizeof(pk));
        EnsurePixelShader(pk, sh);
        last_pk_ = pk;
        last_pkey_ = sh.pkey, last_ph_ = sh.ph, last_ps_ = sh.ps;
    }
    if (!sh.vs || !sh.ps) {
        hudlog::Hit(hsig, "no-shader");
        return;
    }

    PsoKey k;
    BuildPipelineKey(s, a, sh, k);
    if (phase == 5 && k.wmask == 0 && k.zwrite) {
        // the game's own depth-only plate (layers 3 and 5 of the queue drain at 0x1485F0): skipped whole
        hudlog::Hit(hsig, "skip-plate");
        hudlog::Count("ph5_skip");
        return;
    }
    if (fx >= 1) k.zen = k.zwrite = k.zfunc = k.sten = 0;
    // [devbug10] blend off (phases 3 and 4) only for P8 strips: on the atlas it also hit plates and button icons (opaque boxes in the screenshots)
    if (fx >= 3 && text_p8) k.blend = 0;
    VkPipeline pipe = last_pipe_ && !std::memcmp(&k, &last_pso_, sizeof(k)) ? last_pipe_ : EnsurePipeline(k, sh.vs, sh.ps);
    last_pso_ = k;
    last_pipe_ = pipe;
    if (!pipe) {
        hudlog::Hit(hsig, "no-pipeline");
        return;
    }
    g_perf.draws++;
    if (g_hud_draw.load(std::memory_order_relaxed)) g_hud.draws++;

    // everything uploaded before the rendering: a full ring flushes
    VkDeviceSize need = 2 * kUboRange + 1024;
    for (uint32_t i = 0; i < a.buffer_count; i++) need += a.buffers[i].bytes + 16;
    need += VkDeviceSize(a.index_count) * 4 + 16;
    if (need < kUploadSize / 4 && CurrentFrame().used + need > kUploadSize && !Submit(true, false)) {
        hudlog::Hit(hsig, "ring-full");
        return;
    }
    GuestExtent size;
    SurfaceSize(draw_rt_ ? s.rt : s.zs, size.w, size.h);
    DrawConstants c{};
    FillSurfaceConstants(s, size, c);
    c.ext[0] = HudSqueezeFactor();
    // 0.2.9 (dari FIFA Street pertama 0.1.46): FIFA menggambar 2D-nya dengan depth test menyala, jadi syarat cukup tanpa depth WRITE;
    // w tepat 1 (ortografis) tetap syarat di shader.
    c.ext[1] = c.ext[0] < 1.0f && !k.zwrite ? 1.0f : 0.0f;
    // 0.2.9 (dari FIFA Street pertama 0.1.48): di luar pertandingan semua draw di target 4:3 adalah lapisan 2D (teks dan ikon menu menulis
    // depth, jadi lolos syarat di atas hanya sebagian dan menu tampak melebar): ext.y = 2 memampatkan SEMUANYA (titik di tepi tetap penuh).
    if (c.ext[0] < 1.0f && !game::InMatch()) c.ext[1] = 2.0f;
    {   // hud_diag.log, every 2 s in a match: how many draws the squeeze could touch (hudlog::On() is off in this build; Line still writes)
        static uint32_t n_all = 0, n_43 = 0, n_xrhw = 0, n_flag = 0, n_zen = 0, n_zw = 0;
        static std::chrono::steady_clock::time_point next{};
        n_all++;
        if (std::abs(size.w * 3.0f - size.h * 4.0f) < 1) n_43++;
        if (a.pretransformed) n_xrhw++;
        if (c.ext[1] > 0) n_flag++;
        if (k.zen) n_zen++;
        if (k.zwrite) n_zw++;
        const auto now = std::chrono::steady_clock::now();
        if (now >= next) {
            if (next.time_since_epoch().count() && c.ext[0] < 1.0f)
                hudlog::Line("hudk: k=%.3f aspek=%.3f hud=%.3f draw=%u di4:3=%u xrhw=%u tanpa_depth=%u zen=%u zwrite=%u surf=%ux%u", double(c.ext[0]), double(game::Aspect()), double(touch::HudAspect()),
                             n_all, n_43, n_xrhw, n_flag, n_zen, n_zw, size.w, size.h);
            n_all = n_43 = n_xrhw = n_flag = n_zen = n_zw = 0;
            next = now + std::chrono::seconds(2);
        }
    }
    FillFogConstants(s, c);
    FillCombinerConstants(s, c);
    FillTextureConstants(s, stages, c);
    if (sh.fixed_transform) {
        FillTransformConstants(s, size, c);
        FillLightConstants(s, sh.fk, c);
    }
    std::memcpy(c.vattr, s.vattr.data(), sizeof(c.vattr));
    // the vertex constants as the last draw's: its copy in this frame's ring serves
    const Frame* cf = &CurrentFrame();
    Alloc vc;
    bool same_vsc = g_vsc_counted ? last_vsc_changes_ == g_vsc_changes
                                  : !std::memcmp(s.vsc.data(), last_vsc_.data(), sizeof(s.vsc));
    if (last_vc_frame_ == cf && last_vc_epoch_ == upload_epoch_ && same_vsc) {
        vc = last_vc_;
    } else {
        vc = Constants(s.vsc.data(), sizeof(s.vsc));
        if (!vc.cpu) {
            hudlog::Hit(hsig, "no-vconst");
            return;
        }
        if (g_vsc_counted) last_vsc_changes_ = g_vsc_changes;
        else std::memcpy(last_vsc_.data(), s.vsc.data(), sizeof(s.vsc));
        last_vc_ = vc;
        last_vc_frame_ = &CurrentFrame();
        last_vc_epoch_ = upload_epoch_;
    }
    if (phase >= 3) c.misc[1] = kAlphaTestAlways;
    Alloc dc = Constants(&c, sizeof(c));
    if (!dc.cpu) {
        hudlog::Hit(hsig, "no-dconst");
        return;
    }
    VkBuffer vbufs[16];
    VkDeviceSize voffs[16];
    for (uint32_t i = 0; i < a.buffer_count; i++) {
        const VertexBuffer& b = a.buffers[i];
        Alloc v = Upload(std::max<uint32_t>(b.bytes, 4), 16);
        if (!v.cpu) {
            hudlog::Hit(hsig, "no-vbuf");
            return;
        }
        if (b.src && b.bytes) std::memcpy(v.cpu, b.src, b.bytes);
        vbufs[i] = v.buf;
        voffs[i] = v.off;
    }
    Alloc ib{};
    if (a.index_count) {
        uint32_t ibytes = a.index_count * (a.index16 ? 2 : 4);
        ib = Upload(ibytes, 4);
        if (!ib.cpu) {
            hudlog::Hit(hsig, "no-ibuf");
            return;
        }
        std::memcpy(ib.cpu, a.index_src, ibytes);
    }
    bool clamp = AnyStageWraps(s) && UnitTexcoords(a);
    VkSampler samplers[4];
    for (int i = 0; i < 4; i++) samplers[i] = StageSampler(s, i, stages, clamp);
    VkDescriptorSet set = Set(stages.view, samplers);

    // the rendering
    BeginRender(draw_rt_ ? &draw_rt_->img : nullptr, draw_ds_ ? &draw_ds_->img : nullptr);
    if (draw_rt_) draw_rt_->drawn = true, draw_rt_->writes++;
    if (draw_ds_) draw_ds_->drawn = true;
    vkCmdBindPipeline(Cb(), VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    BindSet(set, vc.off, dc.off);
    Target& bt = draw_rt_ ? *draw_rt_ : *draw_ds_;
    float W = float(bt.w), H = float(bt.h);
    float sc = W / size.w;
    // a frame's rows (FrameRegion): the surface's picture goes on them, clipped to them
    bool sub = draw_rt_ && sub_h;
    float oy = sub ? rows * sc : 0.0f;
    SetViewport(0, oy, W, sub ? sub_h * sc : H);
    int32_t x0 = int32_t(s.viewport.x * sc), y0 = int32_t(s.viewport.y * sc);
    int32_t x1 = int32_t((s.viewport.x + s.viewport.w) * sc), y1 = int32_t((s.viewport.y + s.viewport.h) * sc);
    if (s.scissor_count) {
        x0 = std::max(x0, int32_t(s.scissors[0] * sc));
        y0 = std::max(y0, int32_t(s.scissors[1] * sc));
        x1 = std::min(x1, int32_t(s.scissors[2] * sc));
        y1 = std::min(y1, int32_t(s.scissors[3] * sc));
    }
    if (sub) {
        y0 = std::max(y0, 0) + int32_t(oy);
        y1 = std::min(y1 + int32_t(oy), int32_t(oy + sub_h * sc));
    }
    SetScissor(std::clamp(x0, 0, int32_t(W)), std::clamp(y0, 0, int32_t(H)), std::clamp(x1, 0, int32_t(W)),
               std::clamp(y1, 0, int32_t(H)));
    if (std::clamp(x1, 0, int32_t(W)) <= std::clamp(x0, 0, int32_t(W)) || std::clamp(y1, 0, int32_t(H)) <= std::clamp(y0, 0, int32_t(H)))
        hudlog::Hit(hsig, "empty-scissor");
    hudlog::Hit(hsig, "ok");
    if (hudlog::On()) {
        hudlog::Count("draw_ok");
        if (a.buffer_count && a.buffers[0].src && a.buffers[0].stride == 24) {
            hudlog::Count("draw_s24");
            if (HudTextDraw(s, a)) {
                TextureDesc td;
                hudlog::Count(Describe(s.textures[0], td) && td.format == 0x06 ? "draw_atl_24" : "draw_p8_24");
            }
            HudAtlasProbe(s, a, hsig, presents_);
        }
    }
    if (hudlog::NeedSample(hsig)) {
        // a sample of the draw: its size, where it is put, and the first vertex's bytes (position, colour, texcoord)
        char hex[100] = {};
        if (a.buffer_count && a.buffers[0].src)
            for (uint32_t i = 0; i < std::min<uint32_t>(a.buffers[0].bytes, 36); i++) std::snprintf(hex + i * 2, 3, "%02X", a.buffers[0].src[i]);
        hudlog::Line("S%d sample: prim=%u verts=%u idx=%u viewport=%u,%u,%u,%u scissor=%d,%d,%d,%d (%u) target=%ux%u zscale=%g vtx0=%s", hsig, prim,
                     a.draw_count, a.index_count, s.viewport.x, s.viewport.y, s.viewport.w, s.viewport.h, x0, y0, x1, y1, s.scissor_count,
                     draw_rt_ ? draw_rt_->gw : 0, draw_rt_ ? draw_rt_->gh : 0, double(s.zscale), hex);
    }
    // 0.2.0.devbug [rev log-lengkap-3]: where the game's vertex program puts a HUD text strip, worked out on the CPU.
    // vertex program: clip = v . c0..c3 (rows), then xyz = clip.xyz * c-38 / w + c-37 (the viewport constants, vsc[58], vsc[59]).
    // Logged once per draw signature: the constants, the first vertices and the strip's box in guest pixels. Phase 4 of the
    // HUD experiment paints that box magenta (vkCmdClearAttachments, no shader, no depth, no blend): a magenta box where the
    // text belongs means position, target and scissor are right; no box means the draw's target or place is wrong.
    if (text && hudlog::On() && a.buffer_count && a.buffers[0].src && s.vsc.size() >= 100) {
        const auto& r0 = s.vsc[96];
        const auto& r1 = s.vsc[97];
        const auto& r2 = s.vsc[98];
        const auto& r3 = s.vsc[99];
        const auto& vsc58 = s.vsc[58];
        const auto& vsc59 = s.vsc[59];
        const uint32_t nvert = std::min<uint32_t>(a.buffers[0].bytes / 24, 64);
        float minx = 1e30f, miny = 1e30f, maxx = -1e30f, maxy = -1e30f;
        int inside = 0, behind = 0;
        float szmin = 1e30f, szmax = -1e30f, czmin = 1e30f, czmax = -1e30f;  // [devbug9, roadmap point 3] real z of this draw
        const bool first = hudlog::Budget(uint64_t(hsig) << 8 | 203, 1);  // 202 is HudDeep's key
        for (uint32_t v = 0; v < nvert; v++) {
            float p[3];
            std::memcpy(p, a.buffers[0].src + size_t(v) * 24, sizeof(p));
            const float cx = p[0] * r0[0] + p[1] * r0[1] + p[2] * r0[2] + r0[3];
            const float cy = p[0] * r1[0] + p[1] * r1[1] + p[2] * r1[2] + r1[3];
            const float cz = p[0] * r2[0] + p[1] * r2[1] + p[2] * r2[2] + r2[3];
            const float cw = p[0] * r3[0] + p[1] * r3[1] + p[2] * r3[2] + r3[3];
            if (cw <= 0.0f) {
                behind++;
                continue;
            }
            const float sx = cx * vsc58[0] / cw + vsc59[0], sy = cy * vsc58[1] / cw + vsc59[1], sz = cz * vsc58[2] / cw + vsc59[2];
            minx = std::min(minx, sx), maxx = std::max(maxx, sx), miny = std::min(miny, sy), maxy = std::max(maxy, sy);
            szmin = std::min(szmin, sz), szmax = std::max(szmax, sz), czmin = std::min(czmin, cz), czmax = std::max(czmax, cz);
            if (sx >= 0 && sx <= 640 && sy >= 0 && sy <= 480) inside++;
            if (first && v < 6) {
                uint32_t col = 0;
                float uv[2];
                std::memcpy(&col, a.buffers[0].src + size_t(v) * 24 + 12, 4);
                std::memcpy(uv, a.buffers[0].src + size_t(v) * 24 + 16, 8);
                hudlog::Line("S%d proj v%u: pos=(%g,%g,%g) col=%08X uv=(%g,%g) clip=(%g,%g,%g,%g) screen=(%g,%g,z=%g)", hsig, v, double(p[0]),
                             double(p[1]), double(p[2]), col, double(uv[0]), double(uv[1]), double(cx), double(cy), double(cz), double(cw),
                             double(sx), double(sy), double(sz));
            }
        }
        if (first)
            hudlog::Line("S%d proj: c-38=(%g,%g,%g,%g) c-37=(%g,%g,%g,%g) verts=%u inside640x480=%d behind_camera=%d box=(%g,%g)-(%g,%g) host: W=%g H=%g sc=%g oy=%g",
                         hsig, double(vsc58[0]), double(vsc58[1]), double(vsc58[2]), double(vsc58[3]), double(vsc59[0]), double(vsc59[1]),
                         double(vsc59[2]), double(vsc59[3]), nvert, inside, behind, double(minx), double(miny), double(maxx), double(maxy),
                         double(W), double(H), double(sc), double(oy));
        // [devbug9, roadmap point 3] z of every text draw in a steady state (4 draws per signature per ~10 s, in draw order), with the
        // state that decides the depth test: the S610 text (LESS, no zwrite) against the S609 plate (colour 0, zwrite). In the order
        // of the log lines, a plate's z_ndc (= vertex z x c2.z) then the text's z_ndc shows whether the text is behind it.
        if (nvert && hudlog::Budget((presents_ / 600) << 24 | uint64_t(hsig) << 8 | 204, 4))
            hudlog::Line("S%d zdraw: present=%llu phase=%d clipz=[%g,%g] screenz=[%g,%g] zen=%u zw=%u zfunc=%X wmask=%X blend=%u stencil=%u", hsig,
                         (unsigned long long)presents_, phase, double(czmin), double(czmax), double(szmin), double(szmax), k.zen, k.zwrite, k.zfunc,
                         k.wmask, k.blend, k.sten);
        if (phase == 4 && draw_rt_ && maxx > minx && maxy > miny && maxx - minx <= 260 && maxy - miny <= 90) {  // [devbug10] skip big boxes
            hudlog::Count("text_box");
            VkClearAttachment ca{};
            ca.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            ca.colorAttachment = 0;
            ca.clearValue.color = {{1.0f, 0.0f, 1.0f, 1.0f}};
            const int32_t bl = std::clamp(int32_t(minx * sc), 0, int32_t(W)), bt2 = std::clamp(int32_t(miny * sc + oy), 0, int32_t(H));
            const int32_t br = std::clamp(int32_t(maxx * sc), 0, int32_t(W)), bb = std::clamp(int32_t(maxy * sc + oy), 0, int32_t(H));
            VkClearRect cr{};
            cr.rect = {{bl, bt2}, {uint32_t(std::max(br - bl, 0)), uint32_t(std::max(bb - bt2, 0))}};
            cr.layerCount = 1;
            if (cr.rect.extent.width && cr.rect.extent.height) vkCmdClearAttachments(Cb(), 1, &ca, 1, &cr);
        }
    }
    // the HUD text's draws (24-byte vertices, the game's own vertex program): where the strip's corners are put depends on
    // the vertex constants, so the first vertices are decoded and the constants that are not zero listed
    if (a.buffer_count && a.buffers[0].src && a.buffers[0].stride == 24 && hudlog::On() && hudlog::Budget(uint64_t(hsig) << 8 | 201, 2)) {
        char vb[600] = {};
        int n = 0;
        for (uint32_t v = 0; v < 4 && (v + 1) * 24 <= a.buffers[0].bytes; v++) {
            float f[6];
            std::memcpy(f, a.buffers[0].src + v * 24, sizeof(f));
            n += std::snprintf(vb + n, sizeof(vb) - size_t(n), " v%u=(%g,%g,%g | %08X %08X %08X)", v, double(f[0]), double(f[1]),
                               double(f[2]), a.buffers[0].src[v * 24 + 12] | a.buffers[0].src[v * 24 + 13] << 8 | a.buffers[0].src[v * 24 + 14] << 16 | uint32_t(a.buffers[0].src[v * 24 + 15]) << 24,
                               a.buffers[0].src[v * 24 + 16] | a.buffers[0].src[v * 24 + 17] << 8 | a.buffers[0].src[v * 24 + 18] << 16 | uint32_t(a.buffers[0].src[v * 24 + 19]) << 24,
                               a.buffers[0].src[v * 24 + 20] | a.buffers[0].src[v * 24 + 21] << 8 | a.buffers[0].src[v * 24 + 22] << 16 | uint32_t(a.buffers[0].src[v * 24 + 23]) << 24);
        }
        hudlog::Line("S%d verts%s", hsig, vb);
        char cb[900] = {};
        int m = 0, listed = 0;
        for (size_t r = 96; r < s.vsc.size() && listed < 24; r++) {
            const auto& q = s.vsc[r];
            if (q[0] == 0 && q[1] == 0 && q[2] == 0 && q[3] == 0) continue;
            m += std::snprintf(cb + m, sizeof(cb) - size_t(m), " c%zu=(%g,%g,%g,%g)", r - 96, double(q[0]), double(q[1]), double(q[2]), double(q[3]));
            listed++;
        }
        hudlog::Line("S%d vconst (first %d non-zero of c0..c95):%s", hsig, listed, cb);
    }
    if (hudlog::On() && a.buffer_count && a.buffers[0].src && a.buffers[0].stride == 24) HudDeep(s, a, sh, pk_game, hsig);
    float bf[4];
    Color(SimpleState(s, kMBlendColor), bf);
    vkCmdSetBlendConstants(Cb(), bf);
    vkCmdSetStencilReference(Cb(), VK_STENCIL_FACE_FRONT_AND_BACK, SimpleState(s, kMStencilRef) & 0xFF);
    if (a.buffer_count) vkCmdBindVertexBuffers(Cb(), 0, a.buffer_count, vbufs, voffs);
    if (a.index_count) {
        vkCmdBindIndexBuffer(Cb(), ib.buf, ib.off, a.index16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(Cb(), a.index_count, 1, 0, a.base_vertex, 0);
    } else {
        vkCmdDraw(Cb(), a.draw_count, 1, 0, 0);
    }
}

VkRect2D ScaledRect(const Target& t, int x0, int y0, int x1, int y1) {
    float sc = float(t.w) / t.gw;
    int32_t l = std::clamp(int32_t(x0 * sc), 0, int32_t(t.w)), tp = std::clamp(int32_t(y0 * sc), 0, int32_t(t.h));
    int32_t r = std::clamp(int32_t(x1 * sc), 0, int32_t(t.w)), b = std::clamp(int32_t(y1 * sc), 0, int32_t(t.h));
    return {{l, tp}, {uint32_t(std::max(r - l, 0)), uint32_t(std::max(b - tp, 0))}};
}

void VulkanBackend::ClearTarget(Target& t, const State& s, uint32_t count, const uint8_t* rects, uint32_t flags,
                                uint32_t color, float z, uint32_t stencil, uint32_t rows, uint32_t sub_h) {
    std::vector<VkClearRect> rs;
    // a frame's rows (FrameRegion): the surface's rects moved onto them, clipped to them
    auto add = [&](int x0, int y0, int x1, int y1) {
        if (sub_h) {
            y0 = std::max(y0, 0) + int(rows);
            y1 = std::min(y1, int(sub_h)) + int(rows);
        }
        VkRect2D r = ScaledRect(t, x0, y0, x1, y1);
        if (r.extent.width && r.extent.height) rs.push_back({r, 0, 1});
    };
    if (count && rects) {
        for (uint32_t i = 0; i < count; i++) {
            int32_t r[4];
            std::memcpy(r, rects + size_t(i) * sizeof(r), sizeof(r));
            add(r[0], r[1], r[2], r[3]);
        }
    } else {
        const auto& v = s.viewport;
        add(int(v.x), int(v.y), int(v.x + v.w), int(v.y + v.h));
    }
    t.drawn = true, t.writes++;
    if (rs.empty()) return;
    VkClearAttachment ca{};
    if (t.depth) {
        ca.aspectMask = ((flags & kClearZ) ? VK_IMAGE_ASPECT_DEPTH_BIT : 0) |
                        ((flags & kClearStencil) && t.img.stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
        if (!ca.aspectMask) return;
        ca.clearValue.depthStencil = {std::clamp(z, 0.0f, 1.0f), stencil & 0xFF};
    } else {
        // pixels the CPU wrote before this clear go in first, a later upload would paint over the clear
        if (!sub_h && LatchCpuWrite(t)) UploadTarget(t, s.rt);
        ca.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        Color(color, ca.clearValue.color.float32);
    }
    // each rendering loads and stores its attachments whole, which on a tiled GPU costs about as much as drawing over
    // them: a clear goes into the rendering under way when that has the image, or, when it is all of it, is left for
    // the next rendering on it to load as cleared (the load ops of dynamic rendering or of a render pass)
    bool inside = rendering_ && (&t.img == rend_color_ || &t.img == rend_depth_);
    for (const VkClearRect& r : rs)
        inside = inside && r.rect.offset.x + r.rect.extent.width <= rend_w_ && r.rect.offset.y + r.rect.extent.height <= rend_h_;
    if (!inside) {
        const VkRect2D& r = rs[0].rect;
        if (rs.size() == 1 && !r.offset.x && !r.offset.y && r.extent.width == t.w && r.extent.height == t.h) {
            if (!t.depth) t.img.clear = ca.clearValue;
            if (ca.aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT) t.img.clear.depthStencil.depth = ca.clearValue.depthStencil.depth;
            if (ca.aspectMask & VK_IMAGE_ASPECT_STENCIL_BIT) t.img.clear.depthStencil.stencil = ca.clearValue.depthStencil.stencil;
            t.img.pending |= ca.aspectMask;
            return;
        }
        if (t.depth) BeginRender(nullptr, &t.img);
        else BeginRender(&t.img, nullptr);
    }
    vkCmdClearAttachments(Cb(), 1, &ca, uint32_t(rs.size()), rs.data());
}

void VulkanBackend::Clear(const State& s, uint32_t count, const uint8_t* rects, uint32_t flags, uint32_t color,
                          float z, uint32_t stencil) {
    if (gpu_failed_) return;
    uint32_t rows = 0, sub_h = 0;
    Target* rt = (flags & kClearTarget) ? EnsureColor(s.rt, rows, sub_h) : nullptr;
    Target* ds = (flags & (kClearZ | kClearStencil)) ? EnsureTarget(s.zs, true) : nullptr;
    if (rt) ClearTarget(*rt, s, count, rects, flags, color, z, stencil, rows, sub_h);
    if (ds) ClearTarget(*ds, s, count, rects, flags, color, z, stencil);
}

void VulkanBackend::Copy(const Surface& src, const Surface& dst, uint32_t count, uint32_t src_rects,
                         uint32_t dst_points) {
    if (gpu_failed_) return;
    Target* src_t = FindTarget(src, false);
    // pixels the CPU made: the copy happens in memory, textures and targets pick it up from there
    if (!src_t || !src_t->drawn) {
        if (!CopySurfaceMemory(src, dst, count, src_rects, dst_points)) {
            LOG_FIRST(8, "vulkan: CopyRects %08X to %08X skipped", src.data, dst.data);
        } else if (Target* dst_t = FindTarget(dst, false)) {
            UploadTarget(*dst_t, dst);
        }
        return;
    }
    Target* dst_t = EnsureTarget(dst, false);
    src_t = FindTarget(src, false);
    if (!dst_t || !src_t || src_t == dst_t) return;
    float dst_scale = float(dst_t->w) / dst_t->gw;
    bool listed = count && src_rects;
    // of different scales (an effect sized target, TargetScale): drawn over, in guest coordinates
    float src_scale = float(src_t->w) / src_t->gw;
    if (std::fabs(src_scale - dst_scale) > 0.01f) {
        for (uint32_t i = 0, n = listed ? count : 1; i < n; i++) {
            int32_t l = 0, t = 0, r = int32_t(src_t->gw), b = int32_t(src_t->gh), dx = 0, dy = 0;
            if (listed) {
                GuestRect g = ReadGuestRect(src_rects, i);
                l = g.left, t = g.top, r = g.right, b = g.bottom, dx = l, dy = t;
                if (dst_points) ReadGuestPoint(dst_points, i, dx, dy);
            }
            if (r <= l || b <= t) continue;
            float uv[4] = {float(l) / src_t->gw, float(t) / src_t->gh, float(r - l) / src_t->gw, float(b - t) / src_t->gh};
            VkRect2D to = ScaledRect(*dst_t, dx, dy, dx + r - l, dy + b - t);
            if (!to.extent.width || !to.extent.height) continue;
            uint32_t taps = uint32_t(std::max(1.0f, std::ceil(src_scale / dst_scale - 1e-3f)));
            Blit(dst_t->img, to, src_t->img, uv, {.alpha = true, .taps = taps});
        }
        dst_t->drawn = true, dst_t->writes++;
        return;
    }
    Transition(src_t->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    Transition(dst_t->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    uint32_t n = listed ? count : 1;
    std::vector<VkImageCopy> regions;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t l = 0, t = 0, r = std::min(src_t->w, dst_t->w), b = std::min(src_t->h, dst_t->h), dx = 0, dy = 0;
        if (listed) {
            GuestRect g = ReadGuestRect(src_rects, i);
            l = ScaleUnsigned(g.left, dst_scale);
            t = ScaleUnsigned(g.top, dst_scale);
            r = std::min(ScaleUnsigned(g.right, dst_scale), src_t->w);
            b = std::min(ScaleUnsigned(g.bottom, dst_scale), src_t->h);
            dx = l;
            dy = t;
            if (dst_points) {
                int32_t px, py;
                ReadGuestPoint(dst_points, i, px, py);
                dx = ScaleUnsigned(px, dst_scale);
                dy = ScaleUnsigned(py, dst_scale);
            }
        }
        if (r <= l || b <= t || dx >= dst_t->w || dy >= dst_t->h) continue;
        r = std::min(r, l + dst_t->w - dx);
        b = std::min(b, t + dst_t->h - dy);
        regions.push_back({{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                           {int32_t(l), int32_t(t), 0},
                           {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                           {int32_t(dx), int32_t(dy), 0},
                           {r - l, b - t, 1}});
    }
    if (!regions.empty())
        vkCmdCopyImage(Cb(), src_t->img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst_t->img.image,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(regions.size()), regions.data());
    dst_t->drawn = true, dst_t->writes++;
}

// ---- read-backs

void VulkanBackend::Sync(uint32_t data, uint32_t) {
    if (gpu_failed_) return;
    auto it = targets_.find(TargetMapKey(data, false));
    if (it == targets_.end() || !it->second.drawn) return;
    Target& t = it->second;
    Image down;
    Image* src = CopySource(t, down);
    std::vector<uint8_t> px;
    bool ok = src && ReadBack(*src, t.gw, t.gh, px);
    Retire(down);  // kept until its recorded use has safely finished
    if (!ok) return;
    uint32_t pitch = GuestPitch(t.gw);
    uint8_t* guest = static_cast<uint8_t*>(kernel::HostPtr(data));
    for (uint32_t y = 0; y < t.gh; y++) std::memcpy(guest + size_t(y) * pitch, &px[size_t(y) * t.gw * 4], t.gw * 4);
    t.read = std::move(px);
    t.drawn = false;
    t.sig = MemSig(t.data, t.bytes);
}

void VulkanBackend::SyncLate(uint32_t data) {
    if (gpu_failed_) return;
    if (!DeliverLate(data)) Sync(data, 0);
    RecordLate(data);
}

bool VulkanBackend::DeliverLate(uint32_t data) {
    if (gpu_failed_) return false;
    std::lock_guard lock(late_lock_);
    auto it = late_.find(data);
    if (it == late_.end()) return false;
    Late& l = it->second;
    uint64_t done = Completed(), now = presents_seen_.load();
    int best = -1;
    for (int i = 0; i < kFrames; i++) {
        bool finished = l.fence[i] && l.fence[i] <= done;
        bool recent = now - l.frame[i] <= uint64_t(kFrames) + 1;
        if (finished && recent && (best < 0 || l.fence[i] > l.fence[best])) best = i;
    }
    if (best < 0) return false;
    if (l.fence[best] > l.delivered) {
        const uint8_t* p = l.rb[best].mem.map;
        uint32_t pitch = GuestPitch(l.gw);
        uint8_t* dst = static_cast<uint8_t*>(kernel::HostPtr(data));
        for (uint32_t y = 0; y < l.gh; y++) std::memcpy(dst + size_t(y) * pitch, p + size_t(y) * l.gw * 4, l.gw * 4);
        l.delivered = l.fence[best];
    }
    return true;
}

void VulkanBackend::RecordLate(uint32_t data) {
    if (gpu_failed_) return;
    auto it = targets_.find(TargetMapKey(data, false));
    if (it == targets_.end()) return;
    Target& t = it->second;
    t.sig = MemSig(t.data, t.bytes);
    t.read.clear();
    std::lock_guard lock(late_lock_);
    Late& l = late_[data];
    if (l.gw != t.gw || l.gh != t.gh) {
        for (Buffer& b : l.rb) Retire(b);
        Retire(l.down);
        l = Late{};
        l.gw = t.gw;
        l.gh = t.gh;
    }
    uint32_t slot = l.next;
    if (l.fence[slot] > Completed()) return;
    Image* src = CopySource(t, l.down);
    if (!src) return;
    if (!l.rb[slot].buf && !CreateBuffer(l.rb[slot], VkDeviceSize(t.gw) * t.gh * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true))
        return;
    EndRender();
    VkBufferImageCopy c{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {t.gw, t.gh, 1}};
    vkCmdCopyImageToBuffer(Cb(), src->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, l.rb[slot].buf, 1, &c);
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(Cb(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    l.fence[slot] = value_ + 1;  // the next Submit carries it
    l.frame[slot] = presents_;
    l.next = (slot + 1) % kFrames;
}

// ---- present

// Android always presents FIFO. MAILBOX and IMMEDIATE are async there: a frame that lands while another still waits for its
// refresh replaces it, so it is dropped before it is shown and the system's fps counter reads under what the app counts
// (bug #12). Elsewhere VERTICAL SYNC chooses.
bool VulkanBackend::WantFifo() const {
#ifdef __ANDROID__
    return true;
#else
    return app::Get().vsync;
#endif
}

// asks Android to run the screen at the rate GAME FPS caps the game to, so a 90 Hz screen shows 60 fps as 60 even and not as
// frames landing unevenly on its refreshes (and the system's own fps counters read what is shown). API 30: found by name,
// the app still starts on API 29, where this does nothing. no cap leaves the system to choose
void VulkanBackend::ApplyFrameRate() {
#ifdef __ANDROID__
    uint32_t cap = app::Get().fps_cap;
    if (cap == rate_hint_ || !surface_) return;
    using SetFrameRate = int32_t (*)(void*, float, int8_t);
    static SetFrameRate set = reinterpret_cast<SetFrameRate>(dlsym(RTLD_DEFAULT, "ANativeWindow_setFrameRate"));
    SDL_PropertiesID props = SDL_GetWindowProperties(host::Window());
    void* window = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr);
    if (!window) return;
    rate_hint_ = cap;
    if (!set) return;
    // the caps are real rates from 20 up; 0 (none) and the old "just under the refresh" marker (1) leave the choice to the system
    float rate = cap >= 20 ? float(cap) : 0.0f;
    int32_t r = set(window, rate, 1);  // 1: ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_FIXED_SOURCE
    LOGI("vulkan: frame rate hint %.0f fps (result %d)", double(rate), int(r));
#endif
}

// the swap chain made again when Android gave a new window, the size or vsync changed; the surface too when the
// window is new, lost, or could not be made last time. false: nothing to show on, the frame is dropped
bool VulkanBackend::AcquireImage(uint32_t& index) {
    if (!host::Foreground()) return false;
    if (!surface_ || surface_lost_ || host::SurfaceEpoch() != surface_epoch_) {
        if (surface_) LOGI("vulkan: new surface (%s)", surface_lost_ ? "lost" : "new window");
        DestroySwapchain();
        if (surface_) vkDestroySurfaceKHR(instance_, surface_, nullptr);
        surface_ = VK_NULL_HANDLE;
        if (!CreateSurface()) return false;
        swap_stale_ = true;
    }
    int w, h;
    host::WindowPixels(w, h);
    if (!swap_ || swap_stale_ || uint32_t(w) != swap_extent_.width || uint32_t(h) != swap_extent_.height ||
        WantFifo() != vsync_) {
        if (!CreateSwapchain()) return false;
    }
    ApplyFrameRate();
    // a bounded wait: a window Android is taking away may never hand an image back
    constexpr uint64_t kAcquireTimeout = 500'000'000;
    for (int tries = 0; tries < 2; tries++) {
        VkResult r = vkAcquireNextImageKHR(dev_, swap_, kAcquireTimeout, CurrentFrame().acquire, VK_NULL_HANDLE, &index);
        // suboptimal is left alone: Android says so every frame on a turned screen, where only the compositor's
        // rotation differs, and making the chain again each frame freed images the GPU was still drawing (Mali)
        if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) return true;
        if (r == VK_TIMEOUT || r == VK_NOT_READY) return false;
        if (r == VK_ERROR_SURFACE_LOST_KHR) {
            surface_lost_ = true;
            return false;
        }
        if (r != VK_ERROR_OUT_OF_DATE_KHR || !CreateSwapchain()) return false;
    }
    return false;
}


// ---- cut scene bars (0.2.4)

namespace {
constexpr uint32_t kBarCols = 3;          // columns read: a quarter, half and three quarters across
constexpr uint8_t kBarBlack = 6;          // a pixel this dark in every channel counts as the bar's black
constexpr float kBarMin = 0.04f;          // each bar at least this share of the height (a fade's edge is not a bar)
constexpr float kBarMax = 0.22f;          // and at most this (an EA logo on black is not a bar)
constexpr float kBarSkew = 0.05f;         // the two bars differ by this much at most (the game's measured: under 1%)
constexpr int kBarNeeded = 10;            // readings in a row with the same bars before the crop starts
}  // namespace

void VulkanBackend::BarsProbe(Image& frame) {
    BarState& b = bars_;
    // 1. the oldest finished copy that was not read yet: rows of kBarCols columns, each h pixels of BGRA
    const uint64_t done = Completed();
    int best = -1;
    for (int i = 0; i < kFrames; i++)
        if (b.fence[i] && b.fence[i] <= done && b.fence[i] > b.delivered && (best < 0 || b.fence[i] > b.fence[best])) best = i;
    if (best >= 0 && b.rb[best].mem.map && b.h) {
        const uint8_t* p = b.rb[best].mem.map;
        const uint32_t h = b.h;
        b.delivered = b.fence[best];
        auto black = [&](uint32_t y) {
            for (uint32_t c = 0; c < kBarCols; c++) {
                const uint8_t* px = p + (size_t(c) * h + y) * 4;
                if (px[0] > kBarBlack || px[1] > kBarBlack || px[2] > kBarBlack) return false;
            }
            return true;
        };
        uint32_t top = 0, bottom = 0;
        while (top < h && black(top)) top++;
        if (top >= h) {
            // all black (a fade, a load): keep what is shown, nothing to learn
        } else {
            while (bottom < h && black(h - 1 - bottom)) bottom++;
            const float ft = float(top) / h, fb = float(bottom) / h;
            const bool ok = ft >= kBarMin && ft <= kBarMax && fb >= kBarMin && fb <= kBarMax && std::fabs(ft - fb) <= kBarSkew;
            if (ok) {
                const bool same = std::fabs(ft - b.seen_top) < 0.012f && std::fabs(fb - b.seen_bottom) < 0.012f;
                b.stable = same ? b.stable + 1 : 1;
                b.seen_top = ft;
                b.seen_bottom = fb;
                b.lost = 0;
                if (b.stable >= kBarNeeded) {
                    // a few rows inside the bars, so the bar's soft edge is not shown
                    const float inset = 3.0f / h;
                    b.want_top = ft + inset;
                    b.want_bottom = fb + inset;
                    b.on = true;
                }
            } else {
                b.stable = 0;
                if (b.on && ++b.lost >= 2) b.on = false;  // the bars left: the whole frame again
            }
        }
    }
    // 2. ask for a copy of this frame's columns (a slot whose last copy is still in flight is skipped)
    const uint32_t h = frame.h;
    if (h < 16 || frame.w < 16) return;
    if (b.h != h) {
        for (Buffer& r : b.rb) Retire(r);
        for (uint64_t& f : b.fence) f = 0;
        b.h = h;
        b.delivered = 0;
        b.stable = 0;
        b.on = false;
    }
    const uint32_t slot = b.next;
    if (b.fence[slot] > Completed()) return;
    if (!b.rb[slot].buf &&
        !CreateBuffer(b.rb[slot], VkDeviceSize(kBarCols) * h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true))
        return;
    Transition(frame, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy regions[kBarCols];
    for (uint32_t c = 0; c < kBarCols; c++) {
        regions[c] = {VkDeviceSize(c) * h * 4, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                      {int32_t(frame.w * (c + 1) / (kBarCols + 1)), 0, 0}, {1, h, 1}};
    }
    vkCmdCopyImageToBuffer(Cb(), frame.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, b.rb[slot].buf, kBarCols, regions);
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(Cb(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    b.fence[slot] = value_ + 1;  // the next Submit carries it
    b.next = (slot + 1) % kFrames;
}

void VulkanBackend::BarsCrop(float& top, float& bottom) {
    BarState& b = bars_;
    const float tt = b.on ? b.want_top : 0.0f, tb = b.on ? b.want_bottom : 0.0f;
    // eased in, quick out: the bars going away must not leave a zoomed picture on the screen
    const float k = b.on ? 0.3f : 0.6f;
    b.top += (tt - b.top) * k;
    b.bottom += (tb - b.bottom) * k;
    if (b.top < 0.002f && tt == 0.0f) b.top = 0.0f;
    if (b.bottom < 0.002f && tb == 0.0f) b.bottom = 0.0f;
    top = b.top;
    bottom = b.bottom;
}

void VulkanBackend::DrawFrame(Target* t, uint32_t index) {
    EndRender();
    VkCommandBuffer cb = Cb();
    // the game's frame is what gets presented (drawn at the RESOLUTION level's lines, no upscale pass)
    Image* frame = t ? &t->img : nullptr;
    // cut scene bars: read the frame's columns (a few frames late) and crop to the picture between the bars
    float bar_top = 0, bar_bottom = 0;
    if (frame && *frame && !frame->depth) {
        // 0.2.3 (permintaan pengguna 2026-12-16): bar hitam atas-bawah cut scene kembali bawaan game (tidak dipotong).
        // Untuk memotong lagi: panggil BarsProbe(*frame) dan BarsCrop(bar_top, bar_bottom) di sini.
    }
    // anti-aliasing (GRAPHICS QUALITY: ULTRA), done in the present
    const bool fxaa = game::QualityFxaa(swap_extent_.height);
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = swap_images_[index];
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &b);
    // the frame letterboxed to the game's aspect over black
    float aspect = game::Aspect();
    float w = float(swap_extent_.width), h = float(swap_extent_.height);
    float vw = std::min(w, h * aspect), vh = vw / aspect;
    float c[16] = {0, 0, 1, 1, gamma_ ? 1.0f : 0.0f, 0, 1, 1};
    if (bar_top > 0.0f || bar_bottom > 0.0f) {
        // the picture between the bars fills the height; the sides are cut so nothing is stretched: the rows kept are
        // (1 - top - bottom) of the frame, so that share of the width is kept, centred
        const float keep = std::max(1.0f - bar_top - bar_bottom, 0.5f);
        c[0] = (1.0f - keep) * 0.5f;
        c[1] = bar_top;
        c[2] = keep;
        c[3] = keep;
    }
    // FXAA and the colour style, off unless picked: the plain blit then
    uint32_t style = game::Opt().color_style;  // COLOR STYLE, 0 leaves the colours as the game draws them
    if (style != 4 && style != 5 && style != 6) style = 0;  // a style dropped in 0.1.16 saved earlier: as original
    bool post = t && (fxaa || style);
    if (post) {
        c[8] = 1.0f / float(std::max(frame->w, 1u));
        c[9] = 1.0f / float(std::max(frame->h, 1u));
        c[10] = float(t->gh ? t->gh : guest_h_);
        c[13] = fxaa ? 1.0f : 0.0f;
        c[14] = float(style);
    }
    Alloc cbuf = Constants(c, sizeof(c));
    if (!cbuf.cpu) return;
    VkPipeline pipe = t ? FullScreenPipeline(post ? kPresentHlsl : kBlitHlsl, "psmain", swap_fmt_, VK_FORMAT_UNDEFINED, false)
                        : VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    if (pipe) {
        Transition(*frame, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        Transition(lut_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        const VkImageView views[4] = {frame->view, lut_.view, VK_NULL_HANDLE, VK_NULL_HANDLE};
        const VkSampler samplers[4] = {linear_, point_, point_, point_};
        set = Set(views, samplers);
    }
    VkRenderingAttachmentInfoKHR ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR};
    ca.imageView = swap_views_[index];
    ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    ca.clearValue.color = {{0, 0, 0, 1}};
    VkRenderingInfoKHR ri{VK_STRUCTURE_TYPE_RENDERING_INFO_KHR};
    ri.renderArea = {{0, 0}, swap_extent_};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    if (dynamic_) {
        begin_rendering_(cb, &ri);
    } else {
        VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        bi.renderPass = Pass(swap_fmt_, VK_FORMAT_UNDEFINED, VK_IMAGE_ASPECT_COLOR_BIT);
        bi.framebuffer = Framebuffer(swap_fmt_, VK_FORMAT_UNDEFINED, swap_views_[index], VK_NULL_HANDLE,
                                     swap_extent_.width, swap_extent_.height);
        bi.renderArea = ri.renderArea;
        bi.clearValueCount = 1;
        bi.pClearValues = &ca.clearValue;
        vkCmdBeginRenderPass(cb, &bi, VK_SUBPASS_CONTENTS_INLINE);
    }
    if (pipe) {
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        BindSet(set, cbuf.off, cbuf.off);
        SetViewport((w - vw) / 2, (h - vh) / 2, vw, vh);
        SetScissor(0, 0, int32_t(w), int32_t(h));
        vkCmdDraw(cb, 3, 1, 0, 0);
    }
    RenderUi();
    if (dynamic_)
        end_rendering_(cb);
    else
        vkCmdEndRenderPass(cb);
    b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    b.dstAccessMask = 0;
    b.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0,
                         nullptr, 0, nullptr, 1, &b);
}

void VulkanBackend::RenderUi() {
    if (!ui_) return;
    std::lock_guard lock(app::UiLock());
    if (ui::ApplyGameFont()) ImGui_ImplVulkan_CreateFontsTexture();  // waits for the queue before it swaps the texture
    ImGui_ImplVulkan_NewFrame();
    ui::NewFrame(float(swap_extent_.width), float(swap_extent_.height));
    ImGui::NewFrame();
    if (app::kGame.ui) app::kGame.ui(fps_);
    touch::Draw();
    ImGui::Render();
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), Cb());
}

void VulkanBackend::UploadGammaRamp() {
    if (gpu_failed_) return;
    ramp_dirty_ = false;
    Alloc a = Upload(256 * 4, 16);
    if (!a.cpu) return;
    bool identity = true;
    for (int i = 0; i < 256; i++) {
        uint8_t* p = a.cpu + i * 4;
        p[0] = ramp_[512 + i];
        p[1] = ramp_[256 + i];
        p[2] = ramp_[i];
        p[3] = 255;
        identity &= ramp_[i] == i && ramp_[256 + i] == i && ramp_[512 + i] == i;
    }
    gamma_ = !identity;
    Transition(lut_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy c{a.off, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {256, 1, 1}};
    vkCmdCopyBufferToImage(Cb(), a.buf, lut_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    Transition(lut_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

// textures kept by count and by bytes: without BC (PowerVR, Mali) DXT is decoded to BGRA, 4 to 8 times its size, and a
// thousand of those ran a phone out of memory within minutes (#17)
// the RAM the system says is free (MemAvailable in /proc/meminfo), 0 when it cannot be read
static uint64_t AvailableRam() {
    std::FILE* f = std::fopen("/proc/meminfo", "r");
    if (!f) return 0;
    char line[128];
    uint64_t kb = 0;
    while (std::fgets(line, sizeof(line), f))
        if (std::sscanf(line, "MemAvailable: %llu kB", reinterpret_cast<unsigned long long*>(&kb)) == 1) break;
    std::fclose(f);
    return kb << 10;
}

void VulkanBackend::ReleaseOldTextures() {
    constexpr uint64_t kSweepEvery = 60;
    if (presents_ % kSweepEvery != 0) return;
    // A Mali GPU has no BC1-BC3, so the console's DXT textures are kept decoded (4 to 8 times bigger). What they may
    // take follows the RAM the phone has free right now: an eighth of it, 96 to 256 MB (half that at GRAPHICS QUALITY
    // LOW), and a tighter count and idle time when the phone is short. A texture dropped is made again at its next draw
    const uint64_t avail = AvailableRam();
    const bool low_quality = game::Opt().graphics_quality == game::kQualityLow;
    VkDeviceSize budget_mb = 224;  // the RAM cannot be read: a fixed middle
    if (avail) budget_mb = std::clamp<uint64_t>((avail >> 20) / 8, 96, 256);
    if (low_quality) budget_mb = std::max<VkDeviceSize>(64, budget_mb / 2);
    const VkDeviceSize kTextureBytes = budget_mb << 20;
    const size_t kTexturesKept = std::max<size_t>(256, size_t(budget_mb) * 3);
    const uint64_t kIdleFrames = avail && avail < (1ull << 30) ? 180 : 360;
    static VkDeviceSize logged_mb = 0;
    if (budget_mb + 32 <= logged_mb || budget_mb >= logged_mb + 32) {
        logged_mb = budget_mb;
        LOGR("textures: budget %llu MB (RAM free %llu MB)", (unsigned long long)budget_mb, (unsigned long long)(avail >> 20));
    }
    VkDeviceSize bytes = 0;
    for (const auto& [key, t] : textures_) bytes += t.img.mem.size;
    g_perf.tex_cache_bytes.store(bytes, std::memory_order_relaxed);  // PERFORMANCE LOG: what the cache holds now
    g_perf.tex_cache_count.store(textures_.size(), std::memory_order_relaxed);
    g_perf.tex_budget_mb.store(budget_mb, std::memory_order_relaxed);
    if (textures_.size() <= kTexturesKept && bytes <= kTextureBytes) return;
    std::vector<std::pair<uint64_t, uint64_t>> lru;  // last frame drawn, key
    for (auto it = textures_.begin(); it != textures_.end();) {
        if (it->second.frame + kIdleFrames < presents_) {
            bytes -= it->second.img.mem.size;
            Retire(it->second.img);
            g_perf.tex_evicted++;
            it = textures_.erase(it);
        } else {
            lru.push_back({it->second.frame, it->first});
            ++it;
        }
    }
    if (bytes <= kTextureBytes) return;
    // still over: the least recently drawn go, but none drawn in the last second; those are made again when drawn
    std::sort(lru.begin(), lru.end());
    for (const auto& [frame, key] : lru) {
        if (bytes <= kTextureBytes || frame + kSweepEvery >= presents_) break;
        auto it = textures_.find(key);
        bytes -= it->second.img.mem.size;
        Retire(it->second.img);
        g_perf.tex_evicted++;
        textures_.erase(it);
    }
}

// 0.2.6 (player's request): while the game's REPLAY hud is up the 3D is drawn two RESOLUTION levels lower. The targets
// cannot just be dropped here as for a settings change (the match goes on, a picture the game keeps would be lost):
// each one of the frame's scale is made again at the new size and its picture stretched into it
void VulkanBackend::RescaleTargets() {
    EndRender();
    draw_rt_ = draw_ds_ = nullptr;
    for (auto& [key, t] : targets_) {
        const float sc = TargetScale(key, t.gw, t.gh);
        const uint32_t w = std::max(1u, uint32_t(std::lround(t.gw * sc)));
        const uint32_t h = std::max(1u, uint32_t(std::lround(t.gh * sc)));
        if (w == t.w && h == t.h) continue;
        VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                  (t.depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
        Image im;
        if (!CreateImage(im, t.depth ? depth_fmt_ : kBgra, w, h, 1, 1, 1, usage, VK_IMAGE_VIEW_TYPE_2D)) {
            LOGE("vulkan: no %ux%u target, kept at %ux%u", w, h, t.w, t.h);
            continue;
        }
        Transition(im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        if (t.depth) {
            // depth starts again each frame: cleared, as a new target
            VkClearDepthStencilValue one{1, 0};
            VkImageSubresourceRange r{VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT | (im.stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0)), 0, 1, 0, 1};
            vkCmdClearDepthStencilImage(Cb(), im.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &one, 1, &r);
        } else {
            Transition(t.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            VkImageBlit b{};
            b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            b.srcOffsets[1] = {int32_t(t.w), int32_t(t.h), 1};
            b.dstOffsets[1] = {int32_t(w), int32_t(h), 1};
            vkCmdBlitImage(Cb(), t.img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, im.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           1, &b, VK_FILTER_LINEAR);
        }
        Retire(t.img);
        Retire(t.fb);
        t.img = im;
        t.w = w;
        t.h = h;
    }
    // copies of targets: made again from them when next drawn
    for (auto& [data, c] : cubes_) Retire(c.img);
    cubes_.clear();
    for (auto& [data, im] : regions_) Retire(im);
    regions_.clear();
}

void VulkanBackend::ApplySettings() {
    if (gpu_failed_) return;
    const float base = app::RenderScale(guest_h_);
    const bool replay = game::ReplayHudUp();
    float want = base;
    if (replay) {
        // two levels down (SecondaryLines' ladder), never below the console's own size
        const uint32_t lines = uint32_t(std::lround(base * guest_h_));
        want = std::min(base, std::max(1.0f, float(game::SecondaryLines(lines)) / float(guest_h_)));
    }
    const bool full = game::SecondaryFull();
    const bool switched = replay != replay_low_;
    const bool settings = std::fabs(base - base_scale_) > 1e-4f || full != secondary_full_;
    replay_low_ = replay;
    if (!settings && std::fabs(want - scale_) <= 1e-4f) return;
    if (!Submit(true, false)) return;
    base_scale_ = base;
    if (switched && !settings) {
        scale_ = want;
        RescaleTargets();
        LOGI("vulkan: replay %s, render scale %.3f", replay ? "ON" : "OFF", scale_);
        return;
    }
    for (auto& [key, t] : targets_) {
        Retire(t.img);
        Retire(t.fb);
    }
    targets_.clear();
    for (auto& [data, c] : cubes_) Retire(c.img);
    cubes_.clear();
    for (auto& [data, im] : regions_) Retire(im);
    regions_.clear();
    full_scale_.clear();
    draw_rt_ = draw_ds_ = nullptr;
    scale_ = want;
    secondary_full_ = full;
    LOGI("vulkan: render scale %.3f, secondary targets %s", scale_, full ? "full" : "reduced");
}

void VulkanBackend::SavePipelineCache() {
    size_t size = 0;
    if (vkGetPipelineCacheData(dev_, cache_, &size, nullptr) != VK_SUCCESS || size == cache_saved_) return;
    std::vector<char> blob(size);
    if (vkGetPipelineCacheData(dev_, cache_, &size, blob.data()) != VK_SUCCESS) return;
    std::filesystem::path p = app::ExeDir() / "shadercache" / "pipelines.bin", tmp = p;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary);
        f.write(blob.data(), std::streamsize(size));
    }
    std::error_code ec;
    std::filesystem::rename(tmp, p, ec);
    cache_saved_ = size;
}

void VulkanBackend::DeliverVideo(bool wait) {
    while (cap_pending_) {
        uint32_t slot = cap_deliver_;
        if (cap_fence_[slot] > Completed() && (!wait || !WaitValue(cap_fence_[slot]))) return;
        video::Frame(cap_rb_[slot].mem.map, cap_w_, cap_h_, cap_us_[slot]);
        cap_deliver_ = (slot + 1) % kCapSlots;
        cap_pending_--;
    }
}

void VulkanBackend::CaptureVideo(Target* t) {
    if (video::Stopping()) {  // the replay is done: what is still read back goes to the encoder, then it ends
        DeliverVideo(true);
        video::Finish();
    }
    if (!video::Capturing()) {
        if (cap_active_) {
            for (Buffer& b : cap_rb_) Retire(b);
            Retire(cap_down_);
            cap_active_ = false;
            cap_pending_ = 0;
        }
        return;
    }
    uint32_t w, h;
    video::Size(w, h);
    if (!cap_active_ || w != cap_w_ || h != cap_h_) {
        for (Buffer& b : cap_rb_) Retire(b);
        cap_w_ = w, cap_h_ = h;
        cap_slot_ = cap_deliver_ = cap_pending_ = 0;
        cap_active_ = true;
    }
    DeliverVideo(false);
    if (!t || t->depth) return;
    if (cap_pending_ == kCapSlots) {  // the oldest, from frames already submitted, waited for
        if (!WaitValue(cap_fence_[cap_deliver_])) return;
        DeliverVideo(false);
    }
    const int64_t us = video::Stamp();  // live, a frame ahead of the video's rate is not read back
    if (us < 0) return;
    uint32_t slot = cap_slot_;
    if (!cap_rb_[slot].buf && !CreateBuffer(cap_rb_[slot], VkDeviceSize(w) * h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true))
        return;
    uint32_t taps = std::max(1u, uint32_t(std::ceil(float(t->w) / float(w) - 1e-3f)));
    if (!Shrink(t->img, w, h, cap_down_, taps)) return;
    EndRender();
    VkBufferImageCopy c{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {w, h, 1}};
    vkCmdCopyImageToBuffer(Cb(), cap_down_.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, cap_rb_[slot].buf, 1, &c);
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(Cb(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    cap_fence_[slot] = value_ + 1;  // the next Submit carries it
    cap_us_[slot] = us;
    cap_slot_ = (slot + 1) % kCapSlots;
    cap_pending_++;
}

void VulkanBackend::CapturePhoto(Target* t) {
    if (photo_pending_) {
        if (photo_fence_ > Completed()) return;  // a later present's
        video::Photo(photo_rb_.mem.map, photo_w_, photo_h_);
        photo_pending_ = false;
        Retire(photo_rb_);
        Retire(photo_down_);
        return;
    }
    float aspect = 0;
    if (!video::PhotoWanted(aspect) || !t || t->depth) return;
    // the target's own height (the game's frame at its render scale), as wide as the picture shows
    const uint32_t h = t->h;
    const uint32_t w = std::max(2u, uint32_t(std::lround(float(h) * std::max(aspect, 0.5f) / 2.0f)) * 2);
    if (!CreateBuffer(photo_rb_, VkDeviceSize(w) * h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true)) return;
    uint32_t taps = std::max(1u, uint32_t(std::ceil(float(t->w) / float(w) - 1e-3f)));
    if (!Shrink(t->img, w, h, photo_down_, taps)) {
        Retire(photo_rb_);
        return;
    }
    EndRender();
    VkBufferImageCopy c{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {w, h, 1}};
    vkCmdCopyImageToBuffer(Cb(), photo_down_.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, photo_rb_.buf, 1, &c);
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(Cb(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    photo_fence_ = value_ + 1;  // the next Submit carries it
    photo_w_ = w, photo_h_ = h;
    photo_pending_ = true;
}

void VulkanBackend::Present(const Surface& front) {
    if (gpu_failed_) return;
    hudlog::Tick(presents_);
    game::FeProbeTick();
    Target* t = EnsureTarget(front, false);
    if (t && std::find(std::begin(presented_), std::end(presented_), t->data) == std::end(presented_)) {
        std::move_backward(std::begin(presented_), std::end(presented_) - 1, std::end(presented_));
        presented_[0] = t->data;
    }
    if (t && LatchCpuWrite(*t)) UploadTarget(*t, front);
    if (cap_active_ || video::Busy()) CaptureVideo(t);
    if (photo_pending_ || video::PhotoBusy()) CapturePhoto(t);
    if (ramp_dirty_) UploadGammaRamp();
    if (gpu_failed_) return;
    uint32_t index = 0;
    auto at = std::chrono::steady_clock::now();
    bool shown = AcquireImage(index);
    g_perf.acquire_ns += SinceNs(at);
    if (shown) {
        present_index_ = index;
        DrawFrame(t, index);
    }
    if (gpu_failed_) return;
    bool timed = pass_log_ && pass_times_ && pass_stamps_;
    if (timed) vkCmdWriteTimestamp(Cb(), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pass_times_, pass_stamps_++);
    if (!Submit(false, shown)) return;
    if (timeline_ok_) QueuePoolReset(CurrentFrame());
    present_value_[presents_ % (kFrames + 1)].store(value_);
    if (pass_log_) {
        // a stall every ten seconds, for the diagnostic only
        std::string out;
        std::vector<uint64_t> t(pass_stamps_);
        if (!WaitValue(value_)) return;
        if (timed && vkGetQueryPoolResults(dev_, pass_times_, 0, pass_stamps_, t.size() * 8, t.data(), 8,
                                           VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            uint64_t mask = time_bits_ >= 64 ? ~0ull : (1ull << time_bits_) - 1;
            for (size_t i = 0; i < pass_list_.size() && i + 1 < t.size(); i++) {
                char ms[32];
                std::snprintf(ms, sizeof(ms), " %.2f", double((t[i + 1] - t[i]) & mask) * props_.limits.timestampPeriod / 1e6);
                out += " [" + pass_list_[i] + ms + "]";
            }
        }
        gpulog::Line("pass: frame %llu renderings (GPU ms to the next):%s", (unsigned long long)presents_, out.c_str());
    }
    if (shown) {
        VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &swap_done_[index];
        pi.swapchainCount = 1;
        pi.pSwapchains = &swap_;
        pi.pImageIndices = &index;
        VkResult r = vkQueuePresentKHR(queue_, &pi);
        if (r == VK_ERROR_OUT_OF_DATE_KHR) swap_stale_ = true;
        if (r == VK_ERROR_SURFACE_LOST_KHR) surface_lost_ = true;
    }
    pass_list_.clear();
    pass_stamps_ = 0;
    pass_log_ = gpulog::On() && time_bits_ && presents_ % 600 == 599;  // daftar pass ke gpu_diag.log
    presents_++;
    presents_seen_.store(presents_);
    frame_++;
    Frame& next = CurrentFrame();
    auto wt = std::chrono::steady_clock::now();
    if (!ResetFrame(next)) return;
    if (timeline_ok_) {
        AwaitPoolReset(next);
        if (gpu_failed_) return;
    } else {
        VkResult reset = vkResetCommandPool(dev_, next.pool, 0);
        if (reset != VK_SUCCESS) {
            FailGpu("vkResetCommandPool", reset, next.value);
            return;
        }
    }
    g_perf.frame_wait_ns += SinceNs(wt);
    Begin();
    if (gpu_failed_) return;
    if (pass_log_) {
        if (!pass_times_) {
            VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
            qi.queryCount = kPassStamps;
            if (vkCreateQueryPool(dev_, &qi, nullptr, &pass_times_) != VK_SUCCESS) pass_times_ = VK_NULL_HANDLE;
        }
        if (pass_times_) vkCmdResetQueryPool(Cb(), pass_times_, 0, kPassStamps);
    }
    ReleaseOldTextures();
    fps_n_++;
    auto now = std::chrono::steady_clock::now();
    double el = std::chrono::duration<double>(now - fps_t_).count();
    if (el >= 0.5) {
        fps_ = fps_n_ / el;
        fps_n_ = 0;
        fps_t_ = now;
        if (time_bits_) g_gpu_load = float(std::min(100.0, gpu_ns_ / (el * 1e7)));
        // .devbug28: beban GPU ke gpu_diag.log (GPU LOG). ms/frame ikut naik bila clock GPU turun; draw, pass dan Mpx tidak,
        // jadi keduanya memisahkan "kerja bertambah" dari "clock lebih rendah"
        if (gpulog::On() && time_bits_) {
            static uint64_t draws0 = 0, passes0 = 0, px0 = 0, hdraws0 = 0, hpasses0 = 0, hpx0 = 0;
            const uint64_t hdraws = uint64_t(g_hud.draws), hpasses = uint64_t(g_hud.passes), hpx = uint64_t(g_hud.pass_px);
            const uint64_t draws = uint64_t(g_perf.draws), passes = uint64_t(g_perf.passes), px = uint64_t(g_perf.pass_px);
            const double n = std::max(1.0, double(fps_) * el);
            auto per = [n](uint64_t now_v, uint64_t before) { return now_v >= before ? double(now_v - before) / n : 0.0; };
            gpulog::Line("fps=%.0f ms=%.2f beban=%.0f%% draw=%.0f pass=%.1f Mpx=%.2f grafis=%u res_level=%u hud_log=%d aspek=%.2f replay=%d skala=%.2f", double(fps_),
                         gpu_ns_ / n / 1e6, std::min(100.0, gpu_ns_ / (el * 1e7)), per(draws, draws0), per(passes, passes0),
                         per(px, px0) / 1e6, unsigned(game::Opt().graphics_quality), unsigned(game::Opt().res_level),
                         hudlog::On() ? 1 : 0, double(game::Aspect()), replay_low_ ? 1 : 0, double(scale_));
            // 0.2.6: the same per frame for the draws of the HUD layer only; hud_skip=1 means the test switch drops them
            gpulog::Line("hud: draw=%.0f pass=%.1f Mpx=%.2f skip=%d", per(hdraws, hdraws0), per(hpasses, hpasses0),
                         per(hpx, hpx0) / 1e6, game::HudSkipOn() ? 1 : 0);
            draws0 = draws, passes0 = passes, px0 = px;
            hdraws0 = hdraws, hpasses0 = hpasses, hpx0 = hpx;
        }
        gpu_ns_ = 0;
    }
    if (presents_ % 600 == 0) SavePipelineCache();
    if (!preload_started_) StartPreload();
    ApplySettings();
}

// the slot is not reused before the caller's wait: the title runs at most one present ahead
void VulkanBackend::WaitGpuFrame(uint64_t n) {
    if (!gpu_failed_) WaitValue(present_value_[n % (kFrames + 1)].load());
}

VulkanBackend* g_vulkan = nullptr;

}  // namespace

std::unique_ptr<Backend> CreateBackend() {
    auto backend = std::make_unique<VulkanBackend>();
    g_vulkan = backend.get();
    return backend;
}

void WaitGpuFrame(uint64_t n) {
    if (g_vulkan) g_vulkan->WaitGpuFrame(n);
}

// DXT1, 3 or 5 blocks as BGRA texels, for src/game/prompts.cpp's icons
void DecodeBlocks(Host host, const std::vector<uint8_t>& in, uint32_t row_pitch, uint32_t w, uint32_t h,
                  std::vector<uint8_t>& out) {
    DecodeDxt(host, in, row_pitch, w, h, 1, out);
}

}  // namespace gpu

namespace host {
float VulkanGpuLoad() { return gpu::g_gpu_load.load(std::memory_order_relaxed); }
}  // namespace host
