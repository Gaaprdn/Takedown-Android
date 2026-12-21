// FIFA Street 2, 0.2.9: kamera pertandingan dilebarkan sesuai bentuk layar, bukan hanya 16:9 (dari project lama pengguna, devbug35).
// TERUKUR di default.xbe FIFA Street 2 (SHA-1 9c59ced6...): saat boot game memanggil XGetVideoFlags (0x24C944); dengan bit widescreen ia
// mengisi display[+0x28B] = display[+0x28C] = 1 (objek di [0x340458], diisi di 0x14E6F0: 640x480 digambar anamorphic). Pembuat kamera
// 0xF5B00 lalu mengalikan dua nilai bingkainya ([esp+0x58] dan [esp+0x10]) dengan float 1.33 di 0x2CC7B8 (16:9 dibagi 4:3; satu-satunya
// pembaca: 0xF5BA1 dan 0xF5BAF) dan, untuk kasus 4:3 saja, dengan float 0.7519 di 0x2CC7B4 (= 1 / 1.33; pembaca: 0xF5BD3). Hasilnya
// diteruskan ke pembuat frustum 0x199D40 (dipanggil di 0xF5C0E). Nilai kedua float dan pembacanya diperiksa langsung di XBE ini.
// Host menampilkan bingkai memenuhi layar (game::Aspect(), 20:9 di Pixel 7a), jadi kamera 16:9 tampak 1,25x terlalu lebar. Di sini kedua
// float mengikuti bentuk bingkai sebenarnya: 1.33 di 16:9 (nilai game sendiri, tidak ada perubahan), sekitar 1.66 di 20:9.
// Tanpa hook dan tanpa rekompilasi: hanya menulis dua float di .rdata tiap kali bentuk bingkai berubah.
// DUGAAN, belum diuji di HP: nilai itu sudut yang diskalakan game secara linear (faktor 0x2C07A4 = 180 dan 0x2CC7B0 = 1/pi mengubahnya
// ke derajat), jadi bentuk yang sangat lebar mungkin butuh faktor lebih kecil dari 0.75 x aspek.
#include <algorithm>
#include <cstdint>
#include <cstring>

#include "common/aspect.h"
#include "common/options.h"
#include "kernel/kernel.h"

namespace game {
namespace {

constexpr uint32_t kCamWiden = 0x2CC7B8;   // float 1.33: pelebaran kamera untuk gambar widescreen
constexpr uint32_t kCamNarrow = 0x2CC7B4;  // float 0.7519: kebalikannya, kasus 4:3 saja
constexpr float kGameWiden = 1.33f;        // nilai game sendiri (16:9)

uint32_t Bits(float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}

}  // namespace

void WidenAspect() {
    static uint32_t last = 0;
    const float aspect = Aspect();
    // pengaturan 4:3: game tidak dalam mode widescreen (Widescreen() di native/main.cpp), kedua float tidak dibaca
    if (aspect < 1.5f || !kernel::g_base) return;
    // 16:9 memberi 1.33 milik game (1.3333 x 0.9975), 20:9 sekitar 1.66
    const float widen = std::clamp(aspect * 0.75f * (kGameWiden / (4.0f / 3.0f)), 1.0f, 3.0f);
    const uint32_t key = Bits(widen);
    if (key == last) return;  // ditulis sekali per perubahan, bukan tiap present
    kernel::W32(kCamWiden, key);
    kernel::W32(kCamNarrow, Bits(1.0f / widen));
    last = key;
}

}  // namespace game
