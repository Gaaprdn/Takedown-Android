> **WAJIB: baca `ATURAN_AI.md` dulu (aturan kerja, nama zip, package name), lalu `CATATAN_BUG.md` (daftar bug, status, hasil log, langkah berikutnya). Perbarui `CATATAN_BUG.md` setiap selesai bekerja.**
> **Package name: `Recomp.PrdnID.FifaStreet2`. Nama zip hasil kerja selalu `street2.zip`, isinya hanya file yang diubah (path relatif root repo), lihat `ATURAN_AI.md`.** Serah-terima terakhir: `HANDOFF_AI.md`. Jangan ubah resolusi.

# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

An unofficial Android (arm64) port of the original Xbox game *FIFA Street 2* (USA), made with the [XboxXBE-Recomp](https://github.com/TGP482/XboxXBE-Recomp) SDK. The game's x86 code in `default.xbe` is statically recompiled to C++ on a Windows PC. That C++ is then built for Android together with the SDK's portable runtime and this repo's host code. Drawing goes through Vulkan 1.1, and windowing, input and audio through SDL3. The repo ships no game assets. `assets/`, `iso/` and `generated/` hold the user's own files or files derived from them, and all three are gitignored.

## Build

Everything runs on Windows. Requirements: Visual Studio 2022 C++ tools, plus Android SDK Platform 34, NDK `28.2.13676358` and CMake `3.31.6`. Java 17–21 is needed for Gradle 8.7 (`.vscode/settings.json` points to JDK 17). Python is used only to pull the xbe out of an ISO.

- `build.bat` runs the full pipeline:
  1. Checks the tools.
  2. Gets `assets/default.xbe`. If it is missing, `python -I tools/xdvdfs.py <iso> default.xbe assets/default.xbe` extracts it from `assets/*.iso` or `iso/*.iso`.
  3. Builds the recompiler (`tools/CMakeLists.txt` → `out/build/android-tools/xbe_recomp.exe` and `xbe_symbols.exe`) with clang-cl.
  4. Writes the `[symbols]` table into `config/game.toml` with `xbe_symbols`, only if the file doesn't have one yet.
  5. Runs `xbe_recomp config/game.toml --xdk <sdk>/xdk` → `generated/game/`.
  6. Runs `gradlew.bat assembleRelease`.
- To rebuild only the APK after editing host code (no re-recompile): `gradlew.bat assembleRelease`. Output: `app/build/outputs/apk/release/app-release.apk`, signed with the debug key.
- After editing `config/game.toml` (hooks, symbols, ABI, partitions), the recompile step has to run again. Run `build.bat`, or run the two `out/build/android-tools` commands by hand.
- `gradlew.bat assembleDebug` still builds the native code as Release: unoptimized recompiled code is too slow to run.
- Install: `adb install -r app/build/outputs/apk/release/app-release.apk`. On the device, settings (`street2.toml`, `android.toml`, `layout.toml`) and the shader cache are in `Android/data/Recomp.PrdnID.FifaStreet2/files`; saves in `/storage/emulated/0/PrdnID/Street2/hdd` and logs in `/storage/emulated/0/PrdnID/Street2/logs` (`HddDir`, `LogDir` in `native/main.cpp`). All files access is required: the activity's dialog can't be turned down, and `main` waits for the PrdnID/Street2 folder to be writable before anything else (`WaitForSharedAccess`). The first launch after an update from a version with the saves in `files/hdd` copies them to `PrdnID/Street2/hdd` (through `hdd.copying`, renamed when complete) and leaves the old copy; a failed copy plays on the old one. Crashes go in the same folder as `crash_<date>.txt` at the next launch (`CrashLogs.java`): Android 11+ hands the app its own exits (`ApplicationExitInfo`), a native crash's tombstone (protobuf from Android 12, written out as tombstone text), an ANR's traces.
- The first native build compiles 128 partitions of recompiled code and takes 30–90 minutes.
- `-PxbeGenerated=<dir> -PxbeImage=<file>` makes Gradle build recompiled code from somewhere other than `generated/game`.

There are no tests or linters in this repo.

Linux (x86-64): `./build.sh` runs the same pipeline natively with clang: the recompiler into `out/build/linux-tools`, `default.xbe` from an ISO with `tools/xdvdfs.py`, the symbols, the recompile, then the root `CMakeLists.txt` as an executable, `out/build/linux/street2` (`-march=x86-64-v2`; `./build.sh debug` sets `XBE_VERBOSE_LOG`). To rebuild after host edits: `cmake --build out/build/linux --target main`. SDL3 is the system's (`find_package(SDL3)`), else fetched and linked statically. The game is looked for in `assets/` or `iso/` beside the executable or in any folder above it, then the working folder (`native/game_files.cpp`); a loose `default.xbe` counts as the extracted game only with its `DATA` folder beside it (TERUKUR from the disc listing: root = default.xbe + data/), else the `.iso` beside it is mounted (the build leaves the extracted xbe in `assets/`, and taking it alone booted with no data and crashed in 0x1C0BD0); settings, `hdd`, `logs` and `shadercache` go beside the executable.

Performance: the PERFORMANCE LOG setting (settings panel, GENERAL; `Options::perf_log`, `diag::SetPerf`) or an empty file named `perf` in `Android/data/Recomp.PrdnID.FifaStreet2/files` (sets `XBE_PERF`, `native/main.cpp`) turns on `diag::Perf()`. The log then gets a line a second from `D3DDevice_Swap` (`src/d3d/d3d8.cpp`, counters in `src/d3d/gpu_frame.h`): fps, the title thread's own time, the render thread's, GPU time from timestamps, draws and renderings, plus CPU/GPU load and temperatures (`native/stats.cpp`), with a `perf: settings` line whenever a heavy setting changes; a `perf2:` key=value line a second (frame time spread, the title and render threads' CPU time and cores, core clocks, memory, texture cache, the system's thermal status, the busiest threads), a `perf: spike` line per frame far over the cap with its likely cause, and a `perf: window` summary every 30 s (`PerfFrameDetail`, `LogPerfDetail` in `src/d3d/d3d8.cpp`); and every 600 frames the frame's renderings with the GPU time of each. `-Pdebuggable` makes `simpleperf record --app Recomp.PrdnID.FifaStreet2` work; symbolize with the unstripped `libmain.so` under `app/build/intermediates/cxx`.

## CI/CD

`.github/workflows/build.yml` runs on Windows, by hand or when `street2.zip` or the `.enc` is pushed, and extracts `street2.zip` first; it uploads the APK and the logs as artifacts and publishes no release. It decrypts `ci/default.xbe.enc` with the `XBE_KEY` secret (the command to make it is in the workflow's header), checks its SHA-1 and runs `build.bat`. `app/build.gradle` requires a release key: the workflow sets the `BLACK_KEYSTORE*` variables from the `KEYSTORE_BASE64`, `KEYSTORE_PASSWORD`, `KEY_ALIAS` and `KEY_PASSWORD` secrets.

## Where the SDK comes from

The SDK is vendored in `sdk/` (upstream commit in `sdk/UPSTREAM_COMMIT`), changed in three places: `kPhysicalSize` is 128 MB (see Memory below), `ExQueryNonVolatileSetting` takes XC_LANGUAGE from a weak `app::ConsoleLanguage()`, which `src/game/game.cpp` defines, and `kernel/files.cpp` reads D:'s files from `SetDiscOverlay`'s folder (`PrdnID/Street2/mods`) when they are there. Keep `kernel/objects.cpp` notifying every waiter on every signal: notifying only the waiters of the object that changed hung the game in loading screens (the title spun at 0x087AB5 walking a stream list another thread never filled). Both `CMakeLists.txt` files look for the SDK in this order: `sdk/` in the repo, then `../XboxXBE-Recomp` beside the repo. If neither exists, they FetchContent the SDK's `main` branch. A sibling checkout lets you read or change the runtime (`<sdk>/runtime/{app,core,kernel,xdk,gpu,audio}`), whose headers (`app/app.h`, `kernel/kernel.h`, `xdk/hle.h`, `core/input.h`, ...) the host code includes. Gradle's `fetchSDL` task shallow-clones SDL `release-3.4.16` into `third_party/SDL`. Its Java sources go into the APK and its C side becomes `libSDL3.so`. glslang, toml++ and imgui are fetched by CMake.

## Architecture

The root `CMakeLists.txt` builds one shared library, `libmain.so`, which SDL's activity loads. It is made from:

- **`generated/game/`**: recompiler output (`x86_recomp.N.cpp` for N < `partitions`, `x86_func_mapping.cpp`, `image_symbols.h`). Compiled with `-O2 -w`. Never edit it by hand. Change `config/game.toml` or the host code and recompile instead.
- **The SDK runtime** (`<sdk>/runtime/*/*.cpp`), without the Windows-only parts and the parts this repo replaces. The regex filter in `CMakeLists.txt` drops `app/`, `core/input.cpp`, `gpu/d3d12`, `gpu/render_thread`, `audio/xaudio2`, `xdk/dsound` and `xdk/d3d8`.
- **`src/`**, the game-specific host, organized as `src/<area>/*.cpp` and globbed by CMake:
  - `src/game/`: game hooks and patches. `game.cpp` has the language glue (`app::ConsoleLanguage`) and `WidenAspect` (the cameras' frame width at 0x427C00 set to the frame's aspect). `fe_mouse.cpp` makes the touch screen FEng's mouse (below; its interface is `src/common/fe_mouse.h`). `options_menu.cpp` puts the settings in the game's own OPTIONS menu (below). No `[[hook]]` yet.
  - `src/d3d/`: the title's Direct3D 8 (XDK 5849) entry points. `Direct3D_CreateDevice` also sets the device fields the library's init would (FVF shader, vertical blank event, display flags) and starts the vertical blank thread, which Black did from a hook. `render_thread.cpp` records D3D calls on the game's render thread and replays them on a dedicated Vulkan thread. Vertex, texture and surface memory is read at draw time, the way the console GPU reads it, so XDK fences, busy checks and locks wait on that replay.
  - `src/sound/`: DirectSound reimplemented (buffers, streams, ADPCM decode, mixer, reverb).
  - `src/common/`: `game_info.cpp` defines `app::kGame`, the struct that describes the game to the runtime (title, settings file, option bindings, load/save/init, pad and rumble filters, UI callback). Also here: the settings' rows (`menu.cpp`: `app::rows`, which the game's options menu shows, and the CHEATS page, which the game's menu does not show; the ImGui panel, on F10 and the touch gear, shows every page (GRAPHICS to CREDITS, plus MY MUSIC; the CHEATS page is not listed, nothing in this game uses it), since this game has no OPTIONS menu of its own to hold them), `options.h` (`game::Options`, saved to `street2.toml`) and translations.
- **`native/`**, the Android host, shared with Linux. On Linux `main_linux.cpp` replaces `main.cpp` (the window and its display modes, F11/Alt+Enter, the settings beside the executable, a crash handler that logs the guest stack); the other files build for both, Android-only code (JNI, the activity, Android's window pointer, the battery) under `#ifdef __ANDROID__`, and `src/d3d/render_thread.cpp` has SSE2 beside its NEON. On Linux the touch screen's prompts ("Tap anywhere") are off (`src/game/prompts.cpp`), the touch controls show only after a touch, ANDROID OPTIONS is LINUX OPTIONS, and the update check opens the releases page. `main.cpp` runs SDL's window and event loop, the app lifecycle and foreground/surface handling. `vulkan.cpp` is the Vulkan backend, and `vk_shader.cpp` compiles the SDK's HLSL shader translations to SPIR-V with glslang. The rest: `touch.cpp` (touch controls and layout editor, plus keyboard and mouse), `input.cpp` (controllers, and the settings panel's CONTROLLER page bindings, saved as `[pad]` in `street2.toml`, laid over SDL's mapping), `audio.cpp`, `ui.cpp` (ImGui), and `game_files.cpp`, which finds the game files or ISO and checks the xbe's SHA1 against `kImageSha1`. `host.h` declares the interfaces these parts share. `native/compat/crt.h` is force-included into all host sources (not the generated ones).
- **`app/`**: Gradle module. `Street2Activity.java` (package `Recomp.PrdnID.FifaStreet2`) extends `SDLActivity`. It asks for all-files access (the storage permission on Android 10) and creates `/storage/emulated/0/PrdnID/Street2` and `files/assets`, which are where the game files are looked for, along with a `PrdnID/Street2` folder at the top of each SD card. `StreetScreen.java` is the one look of every screen before and around the game (start screen with CONTINUE, import, messages, update/notice banners); `NoticeChecker.java` reads `notice.json` from the repo root of the release repo. `UpdateChecker.java` asks `REPO` (PrdnID/Street2-Android) for its latest release; it is off while `REPO` is empty.

### How recompiled code reaches the host

`config/game.toml` is the recompiler's input:
- `[xbe]`: path, entry point, XDK version, output dir, `partitions` (CMake reads this number to list the generated sources), and code sections.
- `[symbols]` / `[data]`: addresses of library functions and globals in the image, 0 where the image has none. Host code refers to them through `SYM(Name)` from `image_symbols.h`.
- `[abi]`: register-argument conventions for link-time-code-generated XDK functions.
- `[[hook]]`: entries `at = <x86 address>`, `call = "<Name>"`. The recompiler emits a call at that address to a host function `void Name(X86Context& ctx, uint8_t* base)`, defined in `src/game/`. To add a hook, add the `[[hook]]` entry, define the function, and recompile.

Host code reads and writes guest memory through the kernel helpers (`HostPtr(va)`, `R32`, ...) and guest registers through `X86Context`.

### Supported game versions

Only the USA disc: `default.xbe` SHA-1 `9c59ced6a2e361ba7130bb0dbfdb9106026574d5` (FIFA Street 2, EA-133, title 0x45410085, XDK 5849), the `XBE_SHA1` in `.github/workflows/build.yml`. The disc root holds `default.xbe` and the game's data folders.

## Conventions

- Native code is C++20 and is compiled with `-fsigned-char -fno-strict-aliasing`, matching x86 semantics.
- Only arm64-v8a is built, minSdk 29 (`native/compat/crt.h` supplies `memfd_create`, which bionic has from API 30). Libraries are linked with 16 KB page alignment.
- Comment style is terse, lowercase, and explains *why*, as in the existing files.
