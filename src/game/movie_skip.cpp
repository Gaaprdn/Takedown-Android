// Burnout 3: SKIP MOVIES. TERUKUR di default.xbe (SHA-1 2b25b18c...):
// - 0x14C80 memanggil update video 0x1C93D0 (esi = objek video) tiap frame saat status 0x17; alamat kembali 0x14CAE.
// - objek video: +0x50 decoder XMV, +0x61 selesai, +0x70 nomor movie; tabel nama movie di 0x383600.
// - 0x2CC951 = penghenti decoder XMV (stdcall 1 argumen), dipakai game sendiri di 0x154A0. Sesudahnya decoder melapor
//   akhir berkas, +0x61 menyala, dan game lanjut lewat jalur selesai yang biasa.
#include <cstdint>
#include <cstring>

#include "common/hudlog.h"
#include "common/options.h"
#include "cpu/x86_context.h"
#include "cpu/x86_ops.h"
#include "kernel/kernel.h"

X86_EXTERN_FUNC(__imp__sub_001C93D0);
X86_EXTERN_FUNC(__imp__sub_002CC951);

X86_FUNC(sub_001C93D0) {
    const uint32_t video = ctx.esi;
    const uint32_t ret = kernel::R32(ctx.esp);
    __imp__sub_001C93D0(ctx, base);
    if (!game::Opt().skip_movies || ret != 0x14CAE || kernel::G<uint8_t>(video + 0x61)) return;
    const uint32_t id = kernel::R32(video + 0x70), decoder = kernel::R32(video + 0x50);
    if (id >= 0x100 || !decoder) return;
    const uint32_t name = kernel::R32(0x383600 + id * 4);
    // hanya movie di ovid\ ; video latar di tracks\ tetap diputar
    if (!name || !std::strstr(static_cast<const char*>(kernel::HostPtr(name)), "ovid")) return;
    hudlog::Once("skip movie %s", static_cast<const char*>(kernel::HostPtr(name)));
    const auto eax = ctx.eax, ecx = ctx.ecx, edx = ctx.edx;
    ctx.esp -= 4;
    kernel::G<uint32_t>(ctx.esp) = decoder;
    ctx.esp -= 4;
    kernel::G<uint32_t>(ctx.esp) = ret;
    __imp__sub_002CC951(ctx, base);
    ctx.eax = eax, ctx.ecx = ecx, ctx.edx = edx;
}
