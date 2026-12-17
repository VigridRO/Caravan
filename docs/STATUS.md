# Caravan status

## Milestones

| Phase | Goal | State |
|---|---|---|
| 1 | Skeleton: CMake, SDL3 window, Vulkan clear, CI | done |
| 2 | Every client unit compiles (MSVC, GCC, Clang) | done |
| 3 | Link and boot headless with real data | done |
| 4 | Vulkan 2D: Direct3D 9 on Vulkan, UI, text, login screen | done |
| 5 | Network: log in to rAthena, character select, enter a map | done (Windows, Linux, macOS) |
| 6 | Vulkan 3D: world, models, effects; Granny `.gr2` models | done (Windows, Linux, macOS) |
| 7 | Audio, video, IME / text input | audio done; Bink video (skipped) and IME composition left |
| 8 | macOS on Apple Silicon (arm64, Vulkan on MoltenVK) | done: playable, in the same state as Windows and Linux |
| 9 | Settings and setup tool, polish, packaging, releases (Windows, Linux, macOS) | **next** |

Recent milestones (2026-12-02):

- **Playable on Windows, Linux and macOS**: every major part of the game
  works on all three (log in, maps, 3D world, combat, skills, chat, UI,
  sound), macOS in the same state as the others. Left, for the whole
  codebase: polish and minor pieces (Bink cut-scenes, IME composition, the
  open items below).
- Capabilities and the build wizard (`Port/tools/caravan_wizard.py`): the
  rodecomp-plugins behaviour (clientinfo.xml, DATA.INI, custom paths,
  service fixes, skip EULA / SSO, ...) built into the client.
- macOS (Apple Silicon): the client builds with Apple Clang, runs on
  MoltenVK, logs in to rAthena and enters Prontera; `caravan.app` bundle.

- Playable on Windows against rAthena: walk, fight, skills, chat, UI.
- x64 pointer-truncation sweep (audit build; fixes in `Source/`, matching
  build unchanged); normal-attack damage restored (`ActorHitInfo` layout).
- Vulkan: render-pass synchronisation fix (black blocks over world and UI).
- The port's own Granny2 loader: guild flags, emperium, guardians and
  treasure box textured and animated.
- Linux: the client in a WSLg window, logged in through the Windows host;
  MSVC printf prefixes (`%I64d`) translated for glibc.
- Code published on `SilverPhoenix28/rodecomp` (branch `main`).
- Project renamed to **Caravan**; the portable client is its main focus.

## Upcoming

The game is playable on all three platforms; what follows is polish and
minor implementations.

Minor implementations (phase 7):

1. ~~**Audio** on miniaudio~~: done (see "Phase 7" below).
2. **Video**: Bink cut-scenes are skipped today. No open Bink decoder exists,
   so skipping is the likely answer; decide and document.
3. **IME / text input**: Korean composition on Windows (IMM32) and Linux /
   macOS (SDL text editing events), clipboard.

Polish, across the whole codebase (all platforms alike; the backlog
below lists more):

1. Longer ThreadSanitizer sessions (`-DRODECOMP_PORT_TSAN=ON`): the first
   run (login, enter Prontera) found one arm64 ordering race in the world
   model loader, fixed (NOTES.md); a second run found two races of the
   original client (texture cache, sound fade at exit) to decide on; play
   with it to cover more threads.
2. ~~Matching build proof for the `Source/` edits made on the Mac (phase 8
   and the capability hook points)~~: done 2026-12-02. A clean build of
   `main` matches upstream `origin/main` (41343cfaa); see "Phase 2" below.
3. ~~CI: the `macos` job (`macos-14`)~~: runs on `macos-15` (NOTES.md, "CI:
   clang jobs, macOS runner, artifacts").

More architectures (NOTES.md, "Linux arm64 and macOS x86_64"): Linux arm64
and macOS x86_64 (`macos-clang-x64`) build and pass the tests in CI, with
AppImage / `caravan.app` artifacts; not yet played on either. Windows ARM64:
next (a `windows-11-arm` job, sse2neon under MSVC).

Capabilities (Port/features, `Port/tools/caravan_wizard.py`): clientinfo.xml
(core), data folder first, DATA.INI archives, English texts, custom paths
and service fixes (their plugin TOMLs built in at compile time),
skip EULA, skip SSO login, multiple instances, window buttons (close, minimize), text code page for every langtype, a custom clientinfo.xml name; the wizard's arrow-key checklist with a recommended set and saved selections (`--save` / `--load`): done (see NOTES.md, "Capabilities and the build wizard" and phase 8). Left:
the rest of the ClientInfo plugin (server list window, login packet
options), seeing the English texts in game, and the Windows check of
multiple instances. Maximize for the windowed client (NOTES.md, "Window buttons"): the
renderer already stretches the back buffer; the mouse coordinates must
follow.

Phase 9:

1. **Settings and setup tool**: the registry settings already go to
   `rodecomp-registry.txt`; a port version of `Setup.exe` (resolution, sound,
   graphics) or an in-client equivalent, on all three platforms.
2. The backlog below (alt-tab mode restore, mipmaps, screenshots,
   validation).
3. Packaging for Windows, Linux and macOS, release builds in CI: release
   workflow done (`.github/workflows/release.yml`, docs/README.md
   "Releases"); left: signed / notarised macOS builds, a Windows installer.

## Phase 1: skeleton (done)

The phase 1 window + clear demo is now the `port_vkclear` tool; `caravan` is the
client.

| Item | State |
|---|---|
| `Port/` CMake build, presets for MSVC / clang-cl / GCC / Clang | done |
| Pinned deps: SDL 3.4.22, Vulkan-Headers + volk `vulkan-sdk-1.4.363.0` (SHA-256) | done |
| SDL3 window, event pump, Alt+Enter borderless fullscreen | done |
| Vulkan 1.2 baseline, 1.3 features when present, portability enumeration | done |
| Device selection, swapchain (FIFO/MAILBOX/IMMEDIATE + fallback), recreate on resize/out-of-date, minimise | done |
| 2 frames in flight, per-image present semaphores | done |
| Validation layer + debug messenger, errors -> exit code 1 | done |
| Tests: swapchain selection (unit), headless clear + readback (GPU) | done |

Verified:
- Windows 11, RX 9070 XT (AMD driver), MSVC 14.52 x64: build, tests, interactive runs.
- Linux (WSL Ubuntu 26.04, GCC 15.2, Clang 21.1): build, tests and a 120-frame
  Xvfb + lavapipe smoke run, **0 validation errors / 0 warnings** with the
  Khronos validation layer, for both compilers.

## Phase 2: compile everything (done)

Every unit of `data/compile.json` that the port does not replace compiles:
**908 of 976 units** (68 excluded, see `sources.cmake`).

| Compiler | Failing units | Warnings in Port/ code |
|---|---|---|
| MSVC 14.52 x64 (Windows) | 0 | 0 |
| GCC 15.2 (Linux) | 0 | 0 |
| Clang 21.1 (Linux) | 0 | 0 |
| clang-cl (Windows) | not tried locally (no LLVM in this VS install); CI | |

Progress of the censuses (failing units): MSVC x64 419 -> 0, GCC 826 -> 0,
Clang 10 -> 0 (after GCC).

**Matching build unchanged**: proven by a *full clean* rebuild of all 977 units
after the last `Source/` edit, compared section by section with the baseline:
`.text`, `.data`, `.reloc` identical; `.rdata` differs only in the 22 debug
metadata bytes (PDB GUID, timestamps). See NOTES.md for why only *full* rebuilds count as proof
here.

Checked again on 2026-12-02 against upstream rodecomp `origin/main`
(41343cfaa, where the port branched off), with every `Source/` and
`ThirdParty/` edit up to the capability hook points included: clean builds
of both, `MATCHING BUILD UNCHANGED` (36 debug bytes in `.rdata`). Both
builds must use the same checkout folder and output paths of the same
length, or equivalent builds compare as changed (NOTES.md, "How the matching
build is proven unchanged").

`Source/` / `ThirdParty/` edits: 150 files, +752 / -609, plus one new header
(`Source/Utility/Cipher/CipherException.h`). All listed with their reasons in
NOTES.md ("Phase 2").

### Link census (input for phase 3)

Linking all GCC objects: **380 unresolved symbols, 0 duplicate definitions**.
Full list, grouped: [`LINK_CENSUS.md`](LINK_CENSUS.md) (regenerate with
`Port/tools/census/link_census.py`).

| Group | Symbols | Phase |
|---|---|---|
| Win32 / CRT shims (Port/compat) | 213 | 3 |
| Miles `AIL_*` (miniaudio) | 47 | 7 (stubs in 3) |
| Granny2 | 46 | stub in 3 |
| Anti-cheat / protector stubs | 18 | 3 |
| Bink | 12 | stub in 3 |
| Defined in excluded DX7/DX9 units (`ClearFrame`, `SquareRoot`, `g_configured*`, ...) | 9 | 3 |
| Stove SDK | 7 | stub in 3 |
| Embedded browser | 7 | stub in 3 |
| Excluded `RenderAdapter.cpp` (RenderSystemHolder, adapters) | 6 | 3 |
| Instantiations provided by MSVC linkage preludes / ODR (`CUIListBoxEx<...>::OnCreate`, `CTokenizer::operator[]`) | 5 | 3 (port linkage TU) |
| ijl15 / D3DX | 3 | 3 |
| Vulkan backend (`CRenderSystemVK`, `CRendererVK`) | 2 | 4 |
| Crash handler, entry point, misc | 5 | 3 |

## Phase 3: link and boot headless (done)

| Item | Windows (MSVC x64) | Linux (GCC / Clang) |
|---|---|---|
| `caravan` links (client + port layer) | done | done (GCC and Clang) |
| Boots with KR data: all managers, Lua / GRF data, login mode, 300 frames, clean exit | **done** (0 error dialogs) | **done** (GCC and Clang, headless, 0 error dialogs) |
| Win32 API on POSIX / SDL3 (`compat/linux/impl`, 204 functions) | real Win32 | done |
| Security: GameGuard, Themida, GGHash, process scan | inert stubs / compiled out | same code |
| Granny, Bink, Miles, Stove, browser, crash handler | stubs (Miles: silent driver) | same code |
| ijl15 (JPEG) on stb_image | done | same code |
| libcurl | inert stand-in | same code (exported for `GetProcAddress`) |
| Registry -> port settings file | done | done |
| CryptoAPI MD5/RC4, BCrypt AES (GRF) | real APIs | `compat/crypto`, tested against the real APIs |
| Lua 5.1 bytecode with 4-byte `size_t` | done | same code |
| MSVC 14.29 `uniform_int_distribution` / `shuffle` | done (test vs real 14.29) | same code |
| Packet layout audit for x64 | done: no wire/file struct changes size (NOTES.md) | same |
| `UIItemWindows.cpp` `%d` with `intptr_t` | done (`static_cast<int>`) | same |

Still headless on Linux: text drawing (GDI on FreeType) and the IME bridge come
with later phases; `SDL_VIDEO_DRIVER=dummy` runs without a window.

Renderer: `CRenderSystemVK` / `CRendererVK` are headless in phase 3 (CPU
surfaces and textures, frames counted, nothing drawn); phase 4 draws.

Tests: Windows 6/6 (`swapchain_selection`, `vulkan_headless_clear`,
`registry`, `msvc1429_random`, `crypto`, `cp949_literals`); Linux 5/5 (the GPU
test needs a Vulkan driver).

Matching build after the phase 3 `Source/` edits (guards in `ThemidaMgr.h`,
`Launcher.cpp`, `RuneSystem.h`; `int` casts in `UIItemWindows.cpp`): full clean rebuild, `.text` / `.data` /
`.reloc` identical, `.rdata` only debug metadata.

Run it: `caravan --data <RO folder> [--frames N]`. The client writes to its
data folder like the original (`savedata/`, `rodecomp-registry.txt`, and it
compacts `data.grf` on start through `CGPakUpdate`); use a copy of the folder.

## Phase 4: Vulkan 2D (done; open items in the backlog below)

The client's own Direct3D 9 backend (`Source/Render/DX9`) runs on the port's
Direct3D 9 implementation over Vulkan (`render/d3d9`); see NOTES.md.

| Item | Windows (MSVC x64) | Linux (GCC / Clang) |
|---|---|---|
| `IDirect3D9Ex` / `IDirect3DDevice9Ex` / textures / surfaces on Vulkan | done | done (same code, `compat/linux/d3d9.h`) |
| Fixed-function shaders (2 stages, alpha test, fog), pipeline cache | done | done |
| D3DX (load / save surfaces, projection matrix) without D3DX | done | done |
| Age-rating dialog and login screen render | **done** (AMD RX 9070 XT) | **done** (lavapipe, headless) |
| GDI text into surfaces | real GDI | FreeType + fontconfig |
| Vulkan validation on the start-up screens | not run (no layers installed) | 0 errors / 0 warnings |
| Login screen in a real window (manual run) | **done** (user check, 2026-12-01) | to check (needs a desktop session) |
| Window resize | not applicable: the client's window is fixed-size, as in the original | same |
| Other resolutions (OptionInfo.lua WIDTH / HEIGHT), windowed | done (1600x900) | to check |
| Fullscreen: display switched to the game's resolution, restored on exit | **done** (1920x1080 on a 2560x1440 monitor) | SDL exclusive fullscreen; to check |
| Graphics options open without a stall (display mode list) | **fixed** 2026-12-02 (was ~3 s; NOTES.md); in-game check pending | same code; SDL was not slow |
| Restore the desktop mode while alt-tabbed out (like D3D9Ex) | to do | to do |
| Mipmaps (`AUTOGENMIPMAP`) | not reported (level 0 only) | same |
| Screenshot save (`SaveBitmap` / `SaveJpeg`) | to check | to check |
| IME composition | phase 7 | phase 7 |

Debug aids: `RODECOMP_SCREENSHOT` / `RODECOMP_SCREENSHOT_FRAME`,
`RODECOMP_INPUT_SCRIPT` (README).

## Phase 5: network, log in to rAthena (done)

| Item | Windows (MSVC x64) | Linux (GCC / Clang) |
|---|---|---|
| Never contact official servers (official names -> `--server`) | done (import override, verified) | done (winsock2.h redirect) |
| Packet ids unobfuscated (as the decompiled client already sends them) | yes, no change needed | same |
| Login server: SSO login with `-t:<password> <account> <sex> <server>` | **done** | **done** (WSLg, rAthena on the Windows host via `--server`) |
| Char server: server list, character list, character select | **done** | **done** |
| Map server: enter the map (Prontera, UI, chat, minimap) | **done** (the black blocks were a Vulkan sync bug, fixed in phase 6) | **done**; HP / SP / AP bar text fixed (`%I64d`, NOTES.md) |
| x64 packet layouts on the wire (audit in phase 3) | no issues seen so far | same |
| Login window credentials (non-SSO login) | not used by the Korean service | same |

## Phase 6: Vulkan 3D (done)

| Item | Windows (MSVC x64) | Linux (GCC / Clang) |
|---|---|---|
| Black blocks over the world and the UI (render passes without barriers) | **fixed** (barrier between passes, NOTES.md) | same code, builds |
| Ground culling (`D3DCULL_CW` -> Vulkan front face) | checked in game, correct | same |
| Prontera with WoE guild flags (`.gr2`): error dialog, then crash | **fixed** | same code, builds |
| Granny `.gr2` models (guild flags, emperium, guardians, treasure box) | **done**: own loader (Port/media/granny), textured and animated, checked in game | builds, not run |
| Lightmaps, RSM models, effects, water: visual check against the original | **done** (compared in game by the user, 2026-12-02) | headless only |

## Phase 7: audio, video, text input (audio done; minor pieces left)

| Item | Windows (MSVC x64) | Linux (GCC / Clang) |
|---|---|---|
| Miles API (47 `AIL_*`) on miniaudio, `Port/audio` | done | done (same code) |
| Sound effects: WAV from the GRF (PCM; IMA / MS ADPCM and MP3 decoded) | done; 13 KR effects decode | same code |
| BGM streams (`BGM/*.mp3`), loop counts, pause, fades, NPC music | done; login BGM opens | done; `bgm.mp3` found in `BGM/` |
| 3D mode ("Miles Fast 2D Positional Audio"): distance, panning | done; left / right to check by ear | same |
| Sound on by default (`SOUNDMODE` 1, Setup's default) | done | done |
| No audio device: silent, the client keeps running | done | done |
| Tests: `port_audio_test` (null backend) | passes | passes |
| Listening check in game (effects, BGM, volumes, `/bgm` `/sound`) | to do (user) | to do |
| Video (Bink) | skipped (no open decoder); to decide | same |
| IME / text input | typed text works (accents in the service's code page, dead-key and input-method text without a key press, NOTES.md phase 8); Korean composition to do | same |


## Phase 8: macOS on Apple Silicon (done)

Apple M4 Max, macOS 27.2, Apple Clang 21, MoltenVK + Khronos loader 1.4.341.
Details and causes in NOTES.md, "Phase 8".

| Item | State |
|---|---|
| `macos-clang` preset (arm64, deployment target 13.3), CI job on `macos-14` | done (CI not run yet) |
| Client compiles and links (Apple Clang, libc++, Mach-O) | done |
| SSE intrinsics on NEON (`compat/arm64`, sse2neon) | done |
| Win32 shims on Darwin: path interposition (dyld interpose dylib), data folder before global constructors, `/proc`, `sysinfo`, `AF_LINK`, iconv | done |
| Vulkan on MoltenVK: one loader for SDL and volk, portability subset features, triangle fans fallback | done |
| `ctest` 7/7 (GPU test on MoltenVK), `port_vkclear` validation 0 / 0 | done |
| Boot, Korean text, login to rAthena, character select, enter Prontera | **done** (scripted keys, screenshots) |
| Vulkan validation under MoltenVK | 0 errors / 0 warnings (MoltenVK's primitive-restart notice is logged once, harmless) |
| Clean exit (shim mutexes outlive the client's static destructors) | done |
| Audio on Core Audio | opens the device; listening check to do |
| `caravan.app`: bundled MoltenVK and libraries, fontconfig setup, ad-hoc signing; data folder = the app's folder | done (`--target caravan_app`) |
| ThreadSanitizer (login, enter map): world model loader race on arm64 | fixed (acquire load, `RODECOMP_PORT` only) |
| HiDPI: UI at its size on Retina (client pixels = window points); no doubled system cursor; double clicks and taps at character select | done (Linux and macOS, checked by hand on macOS) |
| Playable: walk, fight, skills, chat, UI, sound | done |
| Longer TSan sessions | to do |
| Matching build proof for the `Source/` edits | to do (needs Windows / MSVC) |


Open items moved out of their phase (2026-12-01):

1. Fullscreen: restore the desktop mode while alt-tabbed out, like D3D9Ex
   (today the game's mode stays until it exits).
2. In-game screenshot save (`SaveBitmap` / `SaveJpeg` through
   `D3DXSaveSurfaceToFileA`): untested.
3. Mipmaps: `AUTOGENMIPMAP` is not reported, only level 0 reaches the GPU
   (minified textures alias).
4. Re-check the Clang build after phase 4.
5. Linux: runs in a WSLg window; SDL exclusive fullscreen and a native
   (non-WSL) desktop still to check.
6. Vulkan validation on Windows (no layers installed there).
7. ~~libcurl stand-in: web requests fail~~ done (2026-12-03): the stand-in
   posts to rAthena's web-server (`--web-server`, default `<server>:8888`);
   guild emblems work on Windows (NOTES.md, "Web services: guild emblems over
   HTTP"). Still to check on Linux / macOS; other web services (settings,
   party agency, store backup) use the same path but are not tested.

## Open items

1. Repository: Caravan, published on `SilverPhoenix28/Caravan` (remote `fork`;
   formerly `SilverPhoenix28/rodecomp`, which GitHub redirects),
   branch `main`; `port/phase1-skeleton` holds the same history. `origin` is
   upstream `rodecomp/rodecomp`.
2. Granny2 (`.gr2`): the port's own loader since phase 6 (NOTES.md,
   "Granny2"); the Ragnarok files are its only test corpus.
3. `scripts/exe/build_exe.py` does not record header dependencies on this
   machine (localized MSVC output), see NOTES.md.
