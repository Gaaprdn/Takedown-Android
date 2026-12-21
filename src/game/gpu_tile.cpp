// Burnout 3, Tahap 2: SetTile internal library D3D (alamat TERUKUR di default.xbe SHA-1 2b25b18c...).
// 0x3568C5 = stdcall(miniport, indeks), ret 8, mengembalikan eax=1. Isinya menulis register tile NV2A lewat [miniport]
// (basis register GPU, 0xFD000000 di konsol): [esi+0x400750], [esi+0x100300+i*4], [esi+0x400980+i*4], lalu menunggu FIFO
// lewat 0x356982 yang membaca [esi+0x3214] dan [esi+0x3220].
// Di host tidak ada GPU NV2A dan Direct3D_CreateDevice (src/d3d/d3d8.cpp) mengosongkan CDevice, jadi [miniport] = 0 dan
// pembacaan itu jatuh ke alamat guest 0x3214 (SIGSEGV, fault_addr 0x100003214, crash_2026-12-22_02-18-46_32018.log).
// Pemanggil (TERUKUR): 0x356560 (loop 8 tile di init device, dalam library D3D) dan 0x3d59a (fungsi di 0x3d501 yang
// mengalokasi memori contiguous lalu mengatur tile; miniport = pDevice + 0x1C28).
// Kompresi tile adalah urusan pengendali memori konsol (lihat D3DDevice_SetTile di d3d8.cpp), jadi tidak ada yang perlu
// dilakukan: kembalikan 1 dan buang dua argumen.
//
// 0.1.2: crash_2026-12-22_05-07-54_21548.log (fault sama, 0x100003214) setelah 0x3568C5 lolos. TERUKUR: alamat kembali 0x3566F3 =
// `call 0x356982` di dalam 0x3566DA, implementasi SetTile yang sebenarnya: indeks tile di eax, 7 argumen di stack (`ret 0x1c`,
// [ebp+8] = miniport), mengembalikan eax=1. Satu-satunya pemanggil 0x34E159 ada di 0x34E0E0 (D3DDevice_SetTile versi LTCG:
// eax = indeks, ecx = penunjuk struktur tile), yang dipanggil game di 0x3D608. Pencatatan ke tabel bayangan
// [pDevice + indeks*24 + 0x1AC0] dikerjakan 0x34E0E0 sendiri di memori guest (sebelum call), jadi tetap berjalan.
#include <cstdint>

#include "cpu/x86_context.h"
#include "cpu/x86_ops.h"
#include "kernel/kernel.h"

X86_FUNC(sub_003568C5) {
    (void)base;
    kernel::Return(ctx, 1, 2);
}

X86_FUNC(sub_003566DA) {
    (void)base;
    kernel::Return(ctx, 1, 7);
}
