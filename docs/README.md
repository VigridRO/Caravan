# Caravan: building and running

Caravan is the portable build of the decompiled client for **Windows x64**, **Linux x86_64**
and **arm64**, and **macOS** on Apple Silicon (arm64, phase 8) and Intel (x86_64), with **Vulkan** as its only
renderer (MoltenVK on macOS); it is the project's main focus. It sits next
to the matching x86 build of the rodecomp decompilation and never replaces it: `scripts/exe/build_exe.py` is
unaffected by anything in this folder.

Caravan plays on servers such as rAthena (see `scripts/rathena`). It ships no
proprietary binaries or game data: bring your own RO data folder.

Current state: **phases 1-6 done** (2026-12-02). `caravan` is the decompiled
client linked with the port layer, on Windows x64 (MSVC) and Linux (GCC,
Clang). It logs in to rAthena, enters maps and plays: walking, combat with
damage numbers, skills, UI, the 2D sprites and the 3D world (ground, RSM
models, effects, water) on Vulkan, and Granny `.gr2` models (WoE flags,
emperium, guardians) through the port's own loader. Windows is the main
test platform; Linux runs in a WSLg window against a Windows-hosted rAthena.
Sound (phase 7): effects and background music through
miniaudio, in place of Miles Sound System. macOS on Apple Silicon (phase 8,
in progress): the client builds with Apple Clang, runs on MoltenVK, logs in
to rAthena and enters maps; `caravan.app` packs it with its libraries.
See [`STATUS.md`](STATUS.md) for milestones and what is next,
[`NOTES.md`](NOTES.md) for the survey, design decisions and what each phase
found, and [`AGENTS.md`](../AGENTS.md) for contributors (people and agents).

## Building

Requirements: CMake ≥ 3.25, Ninja, a C++20 compiler (MSVC 19.3x x64 or
clang-cl on Windows; GCC ≥ 13 or Clang ≥ 17 on Linux; Apple Clang from Xcode
on macOS), and network access on the
first configure (dependencies are downloaded and pinned by hash). No Vulkan SDK
is needed to build; running needs a Vulkan 1.2 driver.

```sh
# Windows, from an "x64 Native Tools" prompt (or after vcvars64.bat)
cmake --preset windows-msvc
cmake --build --preset windows-msvc
ctest --preset windows-msvc

# Linux
cmake --preset linux-gcc        # or linux-clang
cmake --build --preset linux-gcc
ctest --preset linux-gcc

# macOS (Apple Silicon), Xcode or the Command Line Tools
brew install cmake ninja freetype fontconfig molten-vk vulkan-loader
cmake --preset macos-clang
cmake --build --preset macos-clang
ctest --preset macos-clang
cmake --build --preset macos-clang --target caravan_app   # bin/caravan.app
# Intel Mac: the same with the preset macos-clang-x64 (Homebrew in /usr/local)
```

Linux on arm64 uses the same presets as x86_64 (`linux-gcc`, `linux-clang`),
built natively. Each build targets one architecture: the macOS presets pin
it (`macos-clang` arm64, `macos-clang-x64` x86_64), as Homebrew's libraries
are single-architecture; an x86_64 build needs an Intel Homebrew (an Intel
Mac, or one installed in `/usr/local` under Rosetta). The x86_64 app also
runs on Apple Silicon through Rosetta; the arm64 one does not run on Intel.

macOS needs MoltenVK at run time (Homebrew `molten-vk`, or the LunarG Vulkan
SDK); the Khronos loader (`vulkan-loader`) is optional and adds the validation
layers (`brew install vulkan-validationlayers`). `caravan.app` carries MoltenVK
and the libraries it needs, is signed ad hoc for this Mac, and uses the folder
it sits in as the data folder when started without `--data`.

Linux needs the usual SDL3 build dependencies (X11/Wayland/xkbcommon headers),
FreeType and fontconfig (`libfreetype-dev libfontconfig-dev`), and a Korean
font at run time for Korean text (e.g. `fonts-nanum`);
see the package list in `.github/workflows/port.yml`. Clang builds (including
clang-cl) also need Python 3: units with Korean text are compiled from copies
whose string literals are rewritten as CP949 escapes (`cmake/cp949_literals.py`).

Option `-DRODECOMP_PORT_BUILD_CLIENT=OFF` skips the decompiled client sources.

### Make shortcuts (macOS, Linux, WSL)

The top-level `Makefile` (GNU make; macOS's 3.81 is enough) wraps the
commands of this file. `make` lists the targets, `make -n <target>` prints a
target's commands without running them. Windows has no make by default; use
the commands above there.

| Target | Runs |
|---|---|
| `make configure` / `build` / `test` / `all` | the plain build in `build/port/<preset>` (`all`: build, test and, on macOS, `caravan.app`); `clean` deletes that tree |
| `make app` | macOS: `bin/caravan.app` of the plain build |
| `make wizard` | the build wizard (starts from `SELECTION` when set) |
| `make wizard-recommended` | the recommended capabilities, no questions |
| `make wizard-save SELECTION=f.json` | choose interactively, save, build nothing (loads the file first when it exists) |
| `make wizard-load SELECTION=f.json` | build a saved selection, no questions |
| `make wizard-list` | the capabilities |
| `make run DATA=<RO copy> ACCOUNT=... PASSWORD=...` | the plain build against `SERVER` (default 127.0.0.1); every run target needs `DATA`, `ACCOUNT` and `PASSWORD` |
| `make run-caravan DATA=...` | the wizard's build (no `--server`: clientinfo.xml's server, or 127.0.0.1) |
| `make smoke DATA=...` | `FRAMES` frames (default 600), no sound, message boxes logged |
| `make validate DATA=...` | with the Vulkan validation layers |
| `make install DATA=...` | macOS: copy the wizard's `caravan.app` into the RO folder |
| `make tsan` / `make audit` | ThreadSanitizer / 64-bit narrowing builds in `build/port/<preset>-tsan` / `-audit` |
| `make exe` / `exe-baseline` / `exe-compare` | the matching `Ragexe.exe` and its check (AGENTS.md, "Proving the matching build") |

Settings go on the command line or in the environment: `PRESET` (default
`macos-clang` on Apple Silicon, `macos-clang-x64` on an Intel Mac,
`linux-gcc` on Linux), `DATA`, `SELECTION`,
`SERVER`, `ACCOUNT`, `PASSWORD`, `SEX`, `SERVER_NAME`, `FRAMES`,
`WIZARD_ARGS` (more wizard flags, e.g. `--tests`), `ARGS` (more `caravan`
arguments), `BASELINE` (default `build/exe-baseline`). A leading `~` in
`DATA` and `SELECTION` is expanded by make, since zsh passes `DATA=~/RO`
through unexpanded.

Outputs land in `build/port/<preset>/` (`bin/caravan`, `tests/`).

CI (`.github/workflows/port.yml`) builds natively on a runner of each
architecture (windows-msvc x64; linux-clang x86_64 and arm64; macos-clang
arm64 and macos-clang-x64 x86_64) and uploads each build as a
workflow artifact on the run's page, the client only (the tools
`port_grf_probe`, `port_gr2_probe` and `port_vkclear` are not uploaded):

- `caravan-windows-x64`: `caravan.exe` and its DLLs;
- `caravan-linux-x86_64`, `caravan-linux-arm64`: a tarball of the `caravan`
  executable;
- `caravan-linux-x86_64-appimage`, `caravan-linux-arm64-appimage`:
  `caravan-<arch>.AppImage`, one file for most distributions with glibc 2.39
  or newer (Ubuntu 24.04, Debian 13, Fedora 40, ...). The download drops its
  executable bit: `chmod +x` it;
- `caravan-macos-arm64` (Apple Silicon), `caravan-macos-x86_64` (Intel):
  `caravan.app`, signed ad hoc: after unzipping, clear the download
  quarantine with `xattr -dr com.apple.quarantine caravan.app`.

Bring your own RO folder to run them. Put `caravan.app` or the AppImage in
it: started without `--data`, both use the folder they sit in, like the
Windows client. `make appimage` (Linux) packs one locally
(`Port/tools/linux/make_appimage.sh`, x86_64 or aarch64).

Every CI job builds with the recommended capabilities plus "read data folder
first" and DATA.INI, with Caravan's default CustomPaths.toml and
ServiceFixes.toml and no DATA.INI built in, so the artifacts read
clientinfo.xml and DATA.INI from the RO folder. The plain client (no
capabilities) is not built in CI; `cmake --preset <preset>` builds it. To
change the set, give the
repository an Actions variable `CARAVAN_CAPABILITIES` (Settings > Secrets
and variables > Actions > Variables) holding wizard flags, e.g.
`--recommended --clientinfo-name sclientinfo.xml`; unset, the workflow uses
`--recommended --enable data-folder-first,data-ini`. A value the wizard
rejects fails the configure step instead of building without capabilities.

### Releases

`.github/workflows/release.yml` publishes a GitHub release. It builds every
platform with `port.yml` (the same jobs, capabilities and tests), then
attaches one file per build: `caravan-windows-x64.zip`,
`caravan-linux-<arch>.tar.gz`, `caravan-linux-<arch>.AppImage`,
`caravan-macos-<arch>.zip`, and a `SHA256SUMS`.

Run it from the Actions tab (release > Run workflow): pick the branch
(normally `main`), enter the version (`v0.9.0`), optionally notes for the
release, and whether it is a draft. The workflow creates the tag itself: it
first checks that neither the tag nor the release exists, builds, and only
when every platform passed tags the commit it built (annotated, the notes as
its message) and publishes the release. A failed build leaves no tag. A
version with a hyphen (`v0.9.0-rc1`) makes a pre-release. With the `gh` CLI:

```sh
gh workflow run release.yml -f version=v0.9.0 -f notes="What this release brings"
```

The release notes are a downloads table, how to run, the capabilities built
in, the notes entered, then GitHub's list of pull requests merged since the
previous release.

Names from before the rename keep their `rodecomp` spelling for now: the
`RODECOMP_*` environment variables and CMake options, `rodecomp-registry.txt`
and the CMake project name. They work as documented below.

## Capabilities and the build wizard

Caravan can be built with optional capabilities, all off in a plain build
(which keeps the client's own behaviour). They follow the
[rodecomp-plugins](https://github.com/rodecomp/rodecomp-plugins) of the same
purpose, built in at compile time instead of hooked at run time:

| Capability | CMake option | What it does |
|---|---|---|
| Read clientinfo.xml | `CARAVAN_CLIENTINFO` | reads `data\clientinfo.xml`: the server address and port of its first `<connection>` (`--server` and `RODECOMP_SERVER` are then ignored), `<langtype>` as the service type, the `<aid>` / `<yellow>` GM lists, loading screens, and the `<clientinfo>` tags (`<readfolder>`, `<servicetype>`, ...). `CARAVAN_CLIENTINFO_NAME=<name>` reads another file in its place, relative to `data\` (e.g. `sclientinfo.xml`; wizard: `--clientinfo-name`). No server list window or login packet tweaks yet. |
| Read data folder first | `CARAVAN_READ_DATA_FOLDER_FIRST` | loose files in the data folder win over the GRF archives (also turned on by clientinfo.xml's `<readfolder>`) |
| Multiple GRFs | `CARAVAN_DATA_INI` | loads the archives of `DATA.INI`'s `[Data]` section (`0=` has the highest priority) instead of `data.grf` only; missing ones are skipped; `CARAVAN_DATA_INI_FILE=<file>` builds a DATA.INI into the client instead, so its folder needs none |
| Translate text to English | `CARAVAN_TRANSLATE_TEXT` | the Korean texts built into the client (some titles and buttons, the report window, the play-time notice, dates); data-file texts come from your data folder |
| Custom paths | `CARAVAN_CUSTOM_PATHS` | loads your own files in place of the client's, as a CustomPaths.toml (the CustomPaths plugin's format) built into the client names them: `SystemEN\itemInfo.lua` (English item names), `SystemEN\mapInfo.lub` (map names), quest lists, rune tables, tipbox, clientinfo.xml, licence, login BGM. `CARAVAN_CUSTOM_PATHS_FILE=<file>` picks the file; empty builds in `Port/features/defaults/CustomPaths.toml` (every table from `SystemEN`). The RO folder's `plugins/` is not read |
| Service fixes | `CARAVAN_SERVICE_FIXES` | makes a non-Korean langtype behave like the Korean client, as a ServiceFixes.toml (the ServiceFixes plugin's format) built into the client says: the Korean `ExternalSettings` (no "GetTableIntValueForC: attempt to call a nil value" boxes when the data has only `service_korea`), no message-string decoding, service flags always stored. `CARAVAN_SERVICE_FIXES_FILE=<file>` picks the file; empty builds in `Port/features/defaults/ServiceFixes.toml` (Korean ExternalSettings only) |
| Skip EULA | `CARAVAN_SKIP_EULA` | starts at the login step without the licence agreement (langtype 12 and a few others) or the Korean warning screen, like the LoginFlow plugin's StartScreen = Skip |
| Skip SSO login | `CARAVAN_SKIP_SSO` | logs in with the account and password typed in the login window (the plain login packet rAthena checks) for every langtype; Korean, Brazilian (12) and French clients otherwise send the launcher's SSO token, so the login window cannot log in (the ClientInfo plugin's AlwaysSendLogin) |
| Allow multiple instances | `CARAVAN_MULTIPLE_INSTANCES` | lets several clients run at once on Windows (Linux and macOS always allow it) |
| Window buttons | `CARAVAN_WINDOW_BUTTONS` | a close button and a working minimize button on the windowed client (it has neither) |
| Text code page for every langtype | `CARAVAN_TEXT_CODE_PAGE` | keeps the client's text in one code page, `CARAVAN_TEXT_CODE_PAGE_NUMBER` (default 1252), whatever the langtype: accents typed in the chat (é ç ã) work with the English langtypes too, which otherwise use the port's Korean ANSI code page. Unlike `RODECOMP_CODEPAGE`, file names stay Korean. Not for Korean, Japanese or Chinese servers (their names in UTF-8 tables become `?`). Wizard: `--text-code-page N` |
| Font height | `CARAVAN_FONT_HEIGHT` | draws every system font the client creates (`CreateFontA`) at one cell height, `CARAVAN_FONT_HEIGHT_PX` (default 13; the client asks for 12), like WARP's "Customize Font Height (Cell)" in a patched Ragexe. The embedded Rix fonts and S-Core Dream keep their sizes. The UI keeps its pixel layout, so much larger text clips in fixed boxes. Wizard: `--enable font-height` |
| Vigrid windows | `CARAVAN_VIGRID_UI` | Vigrid's own windows (Auto, Database, Gacha), built from the private submodule `Port/vigrid`; configure stops when the submodule is missing. Off: the hooks in `features/VigridHooks.h` do nothing (`features/VigridHooksStub.cpp`). Not offered by the wizard |

The wizard asks for the preset, then shows the capabilities as a checklist
(arrow keys move, Space toggles, the highlighted one's description shows
below; `r` / `a` / `n` pick the recommended set, all, none) that starts from the recommended
set: every capability but "read data folder first" and DATA.INI, which
depend on how your RO folder is laid out. It builds into
`build/port/caravan-<preset>` (the plain build is left alone) and, on macOS,
packages `caravan.app` and can copy it into your RO folder. Without a terminal
(answers piped on stdin) it falls back to numbered text prompts:

```sh
python3 Port/tools/caravan_wizard.py                     # questions
python3 Port/tools/caravan_wizard.py --list              # the capabilities
python3 Port/tools/caravan_wizard.py --recommended --cmake-args   # only print the -D options (CI, your own configure)
python3 Port/tools/caravan_wizard.py --yes --recommended # the recommended set, no questions
python3 Port/tools/caravan_wizard.py --yes --enable clientinfo,data-ini,translate --tests
python3 Port/tools/caravan_wizard.py --yes --enable clientinfo,data-folder-first,custom-paths,service-fixes   # English data (SystemEN), langtype 12
python3 Port/tools/caravan_wizard.py --yes --all --data ~/RO   # macOS: + copy caravan.app
python3 Port/tools/caravan_wizard.py --yes --enable data-ini --data-ini-file my/DATA.INI   # DATA.INI built in
python3 Port/tools/caravan_wizard.py --yes --enable clientinfo --text-code-page 1252   # accents in the chat, any langtype
python3 Port/tools/caravan_wizard.py --yes --recommended --clientinfo-name sclientinfo.xml   # the server's own clientinfo name
python3 Port/tools/caravan_wizard.py --yes --recommended --dry-run --save my-server.json   # save a selection, build nothing
python3 Port/tools/caravan_wizard.py --yes --load my-server.json   # build it again (or without --yes: start the wizard from it)
make wizard-save SELECTION=my-server.json; make wizard-load SELECTION=my-server.json   # the same through make
python3 Port/tools/caravan_wizard.py --yes --all --custom-paths-file ~/RO/plugins/CustomPaths.toml   # your own CustomPaths.toml built in
```

A selection file (`--save`, or the wizard's last question) keeps the
capabilities and their settings (clientinfo.xml name, code page, built-in
files), not the preset or folders, so it can be shared. Built-in files beside
or below the JSON are stored relative to it:

```json
{
  "format": 1,
  "capabilities": ["clientinfo", "translate", "custom-paths", "service-fixes", "skip-eula", "skip-sso"],
  "settings": {
    "clientinfo_name": "sclientinfo.xml",
    "files": { "custom-paths": "CustomPaths.toml" }
  }
}
```

`--load` starts from it; `--enable`, `--recommended` and the setting flags add
to it, `--all` / `--none` replace it.

Or set the options yourself: `cmake --preset linux-gcc -DCARAVAN_DATA_INI=ON`.
The client logs what it was built with: `Caravan capabilities: ...`.

## Running

```sh
build/port/windows-msvc/bin/caravan.exe --data <RO folder> [--frames N]
build/port/linux-gcc/bin/caravan --data <RO folder> [--frames N]
build/port/macos-clang/bin/caravan --data <RO folder> [--frames N]
```

Log in to a server with the launcher arguments the client expects,
`-t:<password> <account> <sex> <server name>`, and point the official server
names at it with `--server` (default 127.0.0.1):

```sh
caravan --data <RO folder> --server 127.0.0.1 -t:pass account M "Server name"
# Linux under WSL, rAthena on the Windows host (the host's address on the
# WSL network: `ip route show default`):
caravan --data <RO folder> --server 172.26.160.1 -t:pass account M "Server name"
```

rAthena must announce an address the client can reach: `char_ip` / `map_ip`
in `conf/import/char_conf.txt` / `map_conf.txt`. For the WSL case use the
host's WSL address; Windows clients can reach it too.

Guild emblems and the other web services need rAthena's `web-server` running
(port 8888) and `use_web_auth_token: yes` in the login server's
configuration; `--web-server` points the client at it when it is not on the
`--server` host.

**Use a copy of your RO folder.** Like the original, the client writes to its
data folder: it can compact `data.grf` at start (`CGPakUpdate`), and it creates
`savedata/`, `Replay/`, `memo/` and the port's settings file
`rodecomp-registry.txt` (the client's registry settings; the real registry is
not touched).

| Option | Meaning |
|---|---|
| `--data DIR` | the RO data folder (default: the current directory) |
| `--server HOST` | the server (default 127.0.0.1); the client's built-in official server names resolve to it, the port never contacts official servers |
| `--web-server HOST[:PORT]` | where the client's web requests go (guild emblems, saved settings): rAthena's `web-server`; default the `--server` host on port 8888. Every web request goes there, whatever address the client's data names |
| `--frames N` | close the client after N frames, and answer message boxes with their default button (smoke tests) |
| `--help` | usage |

| Environment variable | Meaning |
|---|---|
| `RODECOMP_DATA_DIR` | same as `--data` |
| `RODECOMP_SERVER` | same as `--server` |
| `RODECOMP_WEB_SERVER` | same as `--web-server` |
| `RODECOMP_HIDPI` | `1`: on Retina/HiDPI screens, one client pixel is one physical pixel (sharper, but the UI is drawn at half size on a 2x screen); default: one client pixel per window point, scaled at present |
| `RODECOMP_FONT_SCALE` | `0.5` to `2`: every font that much larger (default `1`). The UI keeps its pixel layout, so above about `1.2` text can clip in fixed boxes |
| `RODECOMP_FONT_SMOOTH` | `1`: anti-aliased text where the client asks for aliased glyphs (Windows draws that text aliased); default off |
| `RODECOMP_NO_DIALOGS=1` | log message boxes instead of showing them |
| `RODECOMP_REGISTRY_FILE` | another location for `rodecomp-registry.txt` |
| `RODECOMP_CODEPAGE` | the client's ANSI code page on Linux (default 949, Korean) |
| `RODECOMP_HEADLESS=1` | render without a window (Linux also does so when SDL has no video driver) |
| `RODECOMP_LOG=debug` | verbose logging |
| `RODECOMP_AUDIO` | `0` / `off`: no audio device, sounds are silent; `null`: miniaudio's null backend (no output, real timing; tests) |
| `RODECOMP_HEAP_CHECK=1` | Windows: validate the heap at Lua loads and message boxes (debugging) |
| `RODECOMP_VK_VALIDATION=1` | enable the Khronos validation layer (errors are logged and counted) |
| `RODECOMP_SCREENSHOT=file.png` | write the back buffer of frame `RODECOMP_SCREENSHOT_FRAME` (default 60) |
| `SDL_VULKAN_LIBRARY` | macOS: the Vulkan library to load (default: `caravan.app`'s MoltenVK, else the Khronos loader in `/usr/local/lib` or Homebrew, else MoltenVK) |
| `RODECOMP_INPUT_SCRIPT` | scripted input, e.g. `200:click 585 584;260:key 13;300:text abc` (debugging; `click` moves the real cursor on Windows) |

Logging in (Korean client): the account and password go on the command line
like the official launcher passes them, `-t:<password> <account> <sex> <server>`;
for the local rAthena (`scripts/rathena`): `caravan --data <RO folder> -t:tester tester M Local`.
That folder's `Makefile` wraps its Docker Compose commands (`make up`, `make logs
SERVICE=web`, `make down`, ...; `make` lists them). It runs rAthena's web server on
port 8888 too (guild emblems); a database created before the web server was added
needs `make web-sql` once for its tables.

Exit codes of `caravan`: the client's own exit code (0 normally), 3 when the
data folder cannot be used.

`port_vkclear` is the phase 1 Vulkan demo (an SDL3 window cleared to a colour),
kept as the GPU smoke test: `--frames N`, `--vsync fifo|mailbox|immediate`,
`--fullscreen`, `--validation` (or `RODECOMP_VK_VALIDATION=1`; exit code 1 on
validation errors), `--device N` (or `RODECOMP_VK_DEVICE=N`).
`RODECOMP_TEST_REQUIRE_GPU=1` makes GPU tests fail instead of skipping when no
Vulkan driver is found (CI). `port_grf_probe <archive> <names...>` opens GRF
entries through the client's archive code.

## Layout

```
Port/
  CMakeLists.txt     top-level port build (also added from the root CMakeLists.txt)
  sources.cmake      which Source/ units are compiled (from data/compile.json) and which are replaced
  cmake/             compiler options, pinned dependencies, CP949 literal converter
  client/            the decompiled client as CMake targets; caravan; per-unit linkage files
  compat/            PortPrelude.h, MSVC keyword / CRT shims, Linux stand-ins for Windows SDK headers,
                     the Linux / macOS Win32 layer (linux/impl), registry store, crypto, Windows import overrides;
                     arm64/ (SSE intrinsics on NEON, sse2neon), darwin/ (headers macOS lacks)
  platform/          SDL3 window, logging (PORT_TODO)
  render/d3d9/       Direct3D 9 (the interfaces the client uses) on Vulkan, fixed-function shaders, D3DX
  render/vulkan/     instance, device selection, swapchain, frame loop
  render/shadow/     port version of Render/DX7/RenderSystemDX7.h (DX7 requests use Direct3D 9)
  app/               caravan's main() and data folder switch; port_vkclear
  stubs/             inert stand-ins (security, Bink, services, libcurl)
  media/             ijl15 on stb_image
  audio/             Miles Sound System API (MilesApi.cpp, with the client glue) on a mixer over miniaudio
  media/granny/      Granny2 runtime: .gr2 container, Oodle0, wavelet textures, animation,
                     skinning, and the granny2.dll API the client imports
  net/               ServerRedirect (official server names -> --server or clientinfo.xml's server),
                     HttpClient (the client's web requests -> --web-server)
  features/          optional capabilities (CARAVAN_* options) and the hook points Source/ calls
  tests/             unit tests and headless GPU tests
  tools/             caravan_wizard.py (build with capabilities), generators, census scripts, port_grf_probe,
                     port_gr2_probe, macos/ (caravan.app packing)
```

Folders from the full plan (`video/`, `text/`, `config/`, `setup/`)
are added by the phase that first needs them.

Port code is ordinary, commented C++20. The no-comments and annotation rules of
`CODING_RULES.md` apply only to `Source/`.
