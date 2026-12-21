// FIFA Street 2, tahap 1: ganti teks judul.
// Kode game lain dibuang; fungsi kosong supaya pemanggilnya tetap bisa dikompilasi.
#include <cstdint>
#include <string>

namespace kernel {
void PatchRead(const std::string&, uint8_t*, uint32_t, uint64_t) {}
}  // namespace kernel

namespace game {
bool TitleTextPatched() { return false; }
}  // namespace game
