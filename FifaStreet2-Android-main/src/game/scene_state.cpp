// FIFA Street 2, tahap 1: adegan menu. Off = kontrol sentuh tampil lengkap.
// Kode game lain dibuang; fungsi kosong supaya pemanggilnya tetap bisa dikompilasi.
#include "common/options.h"

namespace game {
void SceneNoteFile(const std::string&) {}
void SceneNoteFilmFrame() {}
void SceneMatchEdge(bool) {}
Scene FrontScene() { return Scene::Off; }
bool TitleTouchReady() { return true; }
int MenuRow() { return 0; }
bool TitleMaybeStuck() { return false; }
int SubEntryRow() { return -1; }
int SceneDepth() { return 0; }
void SceneObservePad(int, const input::Pad&) {}
}  // namespace game
