# The decompiled client (Source/ + ThirdParty/) compiled for the port, and the
# `caravan` executable that links it with the port's replacements.
#
#   rodecomp_client_objects  the units of data/compile.json (minus exclusions)
#   rodecomp_client_glue     port files that implement client classes or C APIs
#                            (Direct3D 9 on Vulkan, Granny, Miles, stubs, ijl, linkage); compiled with
#                            the same flags as the client units
#   caravan                   both, plus Port/app/ClientMain.cpp, the platform
#                            layer and (Linux) the Win32 shims in Port/compat
include("${rodecomp_port_SOURCE_DIR}/sources.cmake")
if(NOT WIN32)
  find_package(Threads REQUIRED)
endif()

set(RODECOMP_PORT_GLUE_SOURCES
  "${rodecomp_port_SOURCE_DIR}/audio/MilesApi.cpp"
  "${rodecomp_port_SOURCE_DIR}/features/CustomPaths.cpp"
  "${rodecomp_port_SOURCE_DIR}/features/DataIni.cpp"
  "${rodecomp_port_SOURCE_DIR}/features/PluginSettings.cpp"
  "${rodecomp_port_SOURCE_DIR}/features/Features.cpp"
  "${rodecomp_port_SOURCE_DIR}/features/TextPatterns.cpp"
  "${rodecomp_port_SOURCE_DIR}/client/linkage/PortLinkage.cpp"
  "${rodecomp_port_SOURCE_DIR}/media/Ijl15.cpp"
  "${rodecomp_port_SOURCE_DIR}/media/granny/GrannyApi.cpp"
  "${rodecomp_port_SOURCE_DIR}/media/granny/GrannyClientStructs.cpp"
  "${rodecomp_port_SOURCE_DIR}/render/RenderSupport.cpp"
  "${rodecomp_port_SOURCE_DIR}/render/d3d9/D3D9Device.cpp"
  "${rodecomp_port_SOURCE_DIR}/render/d3d9/DebugInput.cpp"
  "${rodecomp_port_SOURCE_DIR}/render/d3d9/D3D9Direct3D.cpp"
  "${rodecomp_port_SOURCE_DIR}/render/d3d9/D3D9Resources.cpp"
  "${rodecomp_port_SOURCE_DIR}/render/d3d9/D3DX.cpp"
  "${rodecomp_port_SOURCE_DIR}/stubs/CurlStub.cpp"
  "${rodecomp_port_SOURCE_DIR}/stubs/MediaStubs.cpp"
  "${rodecomp_port_SOURCE_DIR}/stubs/SecurityStubs.cpp"
  "${rodecomp_port_SOURCE_DIR}/stubs/ServiceStubs.cpp"
)
# Vigrid's windows (CARAVAN_VIGRID_UI, private submodule Port/vigrid), or the
# empty hooks (features/VigridHooks.h) without them.
if(CARAVAN_VIGRID_UI)
  include("${CARAVAN_VIGRID_DIR}/vigrid.cmake")
  list(APPEND RODECOMP_PORT_GLUE_SOURCES ${CARAVAN_VIGRID_GLUE_SOURCES})
else()
  list(APPEND RODECOMP_PORT_GLUE_SOURCES "${rodecomp_port_SOURCE_DIR}/features/VigridHooksStub.cpp")
endif()
rodecomp_port_client_glue(${RODECOMP_PORT_GLUE_SOURCES})

add_library(rodecomp_client_objects OBJECT ${RODECOMP_PORT_UNITS})
add_library(rodecomp_client_glue OBJECT ${RODECOMP_PORT_GLUE_SOURCES})

# Flags shared by the client units and the glue.
function(rodecomp_client_compile_settings target)
  target_compile_features(${target} PRIVATE cxx_std_20)
  # Port/compat holds shims for headers that MSVC 14.29 had and newer STLs or
  # Linux lack (<hash_map>, ...). Searched before the system headers.
  target_include_directories(${target} PRIVATE "${RODECOMP_PORT_COMPAT_DIR}" "${rodecomp_port_SOURCE_DIR}")
  # arm64: SSE intrinsic headers on NEON (compat/arm64); empty elsewhere.
  target_link_libraries(${target} PRIVATE port_arm64_intrinsics)
  if(RODECOMP_PORT_ARM64)
    # libpng enables its NEON filters on arm64 by default; their sources
    # (libpng's arm/ folder) are not part of the original build. Use the C code
    # like the x86 client does.
    target_compile_definitions(${target} PRIVATE PNG_ARM_NEON_OPT=0)
  endif()
  if(NOT WIN32)
    # Linux stand-ins for <windows.h> and the other Windows SDK headers.
    # Windows builds use the real SDK.
    target_include_directories(${target} PRIVATE "${RODECOMP_PORT_COMPAT_DIR}/linux")
    # <Windows.h> (capital W) cannot sit next to windows.h in a repository that
    # is also checked out on case-insensitive Windows file systems; generated.
    set(_generated_compat "${CMAKE_CURRENT_BINARY_DIR}/compat")
    file(WRITE "${_generated_compat}/Windows.h" "#pragma once\n#include \"${RODECOMP_PORT_COMPAT_DIR}/linux/windows.h\"\n")
    target_include_directories(${target} PRIVATE "${_generated_compat}")
    if(APPLE)
      # Headers Darwin lacks or that old ThirdParty code picks for classic
      # Mac OS (<malloc.h>, <fp.h>; compat/darwin).
      target_include_directories(${target} PRIVATE "${RODECOMP_PORT_COMPAT_DIR}/darwin")
      # zlib 1.2's zutil.h defines fdopen(fd, mode) as NULL when TARGET_OS_MAC
      # is set (classic Mac OS), which breaks <stdio.h> included after it.
      # Reading <stdio.h> first keeps its declaration intact.
      target_compile_options(${target} PRIVATE "$<$<COMPILE_LANGUAGE:C>:SHELL:-include stdio.h>")
    endif()
  endif()
  target_compile_definitions(${target} PRIVATE
    RODECOMP_PORT=1
    # fmt 9.1 checks format strings at compile time (consteval) on every modern
    # compiler, but not on MSVC 14.29, which the original was built with;
    # several units pass runtime format strings. An empty FMT_CONSTEVAL restores
    # the original runtime checking.
    FMT_CONSTEVAL=
  )
  if(WIN32)
    target_compile_definitions(${target} PRIVATE NOMINMAX)
  endif()

  if(MSVC)
    # MSVC and clang-cl: same exception model as the matching build. Narrow
    # literals are CP949 like in the original executable: MSVC through its
    # execution charset, clang-cl through the CP949-literal copies (sources.cmake).
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
      target_compile_options(${target} PRIVATE /source-charset:utf-8 /execution-charset:.949)
    else()
      target_compile_options(${target} PRIVATE /source-charset:utf-8 -Wno-register)
    endif()
    target_compile_options(${target} PRIVATE
      $<$<COMPILE_LANGUAGE:CXX>:/EHa>
      /bigobj
      # Warnings: default level, plus the 64-bit truncation warnings the port
      # must clear (pointer -> int truncation, int -> pointer of larger size).
      /W1 /w14311 /w14302 /w14312 /wd4996
    )
    if(RODECOMP_PORT_X64_AUDIT)
      target_compile_options(${target} PRIVATE /w14244 /w14267)
    endif()
  else()
    # GCC / Clang: keep the optimiser to the assumptions MSVC makes, which the
    # decompiled code relies on:
    #   -fno-delete-null-pointer-checks  `if (this != nullptr)` guards stay
    #                                    (CMapPropertyMgr::Clear is called
    #                                    before the manager exists);
    #   -fno-strict-aliasing             type punning through casts;
    #   -fwrapv                          signed overflow wraps;
    #   -fno-aggressive-loop-optimizations (GCC)  loop bounds are not inferred
    #                                    from out-of-bounds accesses: the
    #                                    original writes one element past
    #                                    arrays (RuneSystem.cpp
    #                                    AddRuneSetReward), and GCC otherwise
    #                                    drops the loop's exit test;
    #   -fsized-deallocation (Clang)     `operator delete(p, size)` exists, as
    #                                    with MSVC and GCC: scalar deleting
    #                                    destructors call it (PakFile.cpp
    #                                    PakFileDeleter::Destroy). Clang only
    #                                    turns it on by default from 19, and
    #                                    Ubuntu 24.04's is 18;
    #   -fsigned-char                    `char` is signed, as with MSVC: the
    #                                    code tests CP949 lead bytes with
    #                                    `c < 0` and widens chars expecting
    #                                    sign extension. x86 and Apple arm64
    #                                    already default to it; Linux on
    #                                    arm64 makes `char` unsigned.
    target_compile_options(${target} PRIVATE -fno-delete-null-pointer-checks -fno-strict-aliasing -fwrapv -fsigned-char
      $<$<CXX_COMPILER_ID:GNU>:-fno-aggressive-loop-optimizations>
      $<$<COMPILE_LANG_AND_ID:CXX,Clang,AppleClang>:-fsized-deallocation>)
  endif()
  if(MSVC)
  elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(${target} PRIVATE
      -finput-charset=UTF-8
      $<$<COMPILE_LANGUAGE:CXX>:-fexec-charset=CP949>
    )
  else()
    # Clang has no CP949 execution charset: units with Korean literals compile
    # from CP949-literal copies (sources.cmake). Utility/Cipher/Tiger.cpp uses
    # the `register` keyword, which C++17 removed.
    target_compile_options(${target} PRIVATE -Wno-register)
  endif()
endfunction()

# Audit aid: also report 64 -> 32 bit integer narrowing (C4244 int64 -> int,
# C4267 size_t -> int). Noisy, so off by default; used to find pointer values
# that are cast to intptr_t but then stored into an int.
option(RODECOMP_PORT_X64_AUDIT "Report 64->32 bit narrowing in the client sources" OFF)

rodecomp_client_compile_settings(rodecomp_client_objects)
rodecomp_client_compile_settings(rodecomp_client_glue)
# Caravan's optional capabilities (CARAVAN_* options, cmake/CaravanFeatures.cmake).
caravan_apply_features(rodecomp_client_glue)
# CARAVAN_FONT_HEIGHT without a hook point in Source/: the client's only
# CreateFontA call (FontEntry::CreateSystemFont) is renamed in that one unit
# to Port's CaravanCreateFontA (features/Features.cpp), which forwards it
# with the height replaced. Port's and Vigrid's own CreateFontA calls are
# untouched. On Windows, _GDI32_ declares wingdi.h's functions without
# dllimport in that unit, so the renamed call links to the local definition
# and its other GDI calls go through gdi32.lib's stubs as usual.
if(CARAVAN_FONT_HEIGHT)
  set_property(SOURCE "${RODECOMP_ROOT}/Source/Render/Text/FontCache.cpp" TARGET_DIRECTORY rodecomp_client_objects
    APPEND PROPERTY COMPILE_DEFINITIONS CreateFontA=CaravanCreateFontA $<$<PLATFORM_ID:Windows>:_GDI32_>)
endif()
target_link_libraries(rodecomp_client_glue PRIVATE port::stb)
# The glue includes port headers that use volk / SDL types.
target_include_directories(rodecomp_client_glue PRIVATE $<TARGET_PROPERTY:port::volk,INTERFACE_INCLUDE_DIRECTORIES>)
target_compile_definitions(rodecomp_client_glue PRIVATE VK_NO_PROTOTYPES)

# --- caravan -----------------------------------------------------------------------
add_executable(caravan
  "${rodecomp_port_SOURCE_DIR}/app/ClientMain.cpp"
  "${rodecomp_port_SOURCE_DIR}/app/DataFolder.h")
# macOS: DataFolder.cpp is part of libcaravan_launch.dylib (Port/compat), whose
# initializers run before the client's.
if(NOT APPLE)
  target_sources(caravan PRIVATE "${rodecomp_port_SOURCE_DIR}/app/DataFolder.cpp")
endif()
target_sources(caravan PRIVATE $<TARGET_OBJECTS:rodecomp_client_objects> $<TARGET_OBJECTS:rodecomp_client_glue>)
target_link_libraries(caravan PRIVATE port::platform port::compat port::d3d9_backend port::granny port::audio rodecomp_port_options)
if(NOT WIN32)
  target_include_directories(caravan PRIVATE "${RODECOMP_PORT_COMPAT_DIR}/linux")
endif()
set_target_properties(caravan PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

if(WIN32)
  # Bind the client's registry / message box / LoadLibraryA / gethostbyname imports to port code; they must
  # be objects of the executable itself (see the files).
  target_sources(caravan PRIVATE
    "${RODECOMP_PORT_COMPAT_DIR}/windows/RegistryImports.cpp"
    "${RODECOMP_PORT_COMPAT_DIR}/windows/DialogImports.cpp"
    "${RODECOMP_PORT_COMPAT_DIR}/windows/ModuleImports.cpp"
    "${RODECOMP_PORT_COMPAT_DIR}/windows/NetworkImports.cpp")
  # The Windows SDK libraries the original imports from (docs/NOTES.md, survey).
  target_link_libraries(caravan PRIVATE
    user32 gdi32 imm32 advapi32 bcrypt crypt32 ws2_32 winmm shell32 shlwapi
    ole32 oleaut32 gdiplus iphlpapi version t2embed)
  if(MSVC)
    # The client declares the Bink / Miles / Granny APIs __declspec(dllimport);
    # the port defines them locally (Port/stubs, Port/audio, Port/media), so the linker binds the
    # imports to the local definitions and says so (LNK4217 / LNK4286).
    target_link_options(caravan PRIVATE /IGNORE:4217,4286 /STACK:8388608)
  endif()
else()
  # The Win32 shims (Port/compat/linux/impl; linking the OBJECT library adds
  # all of its objects). GetProcAddress finds the curl
  # stand-in through dlsym, so its functions are exported from the executable.
  target_link_libraries(caravan PRIVATE port_win32_linux Threads::Threads ${CMAKE_DL_LIBS})
  # Mach-O executables export their global symbols already.
  if(NOT APPLE)
    target_link_options(caravan PRIVATE "LINKER:--export-dynamic-symbol=curl_*")
  endif()
  if(APPLE)
    # Finds libcaravan_launch.dylib next to the executable.
    set_target_properties(caravan PROPERTIES BUILD_RPATH "@executable_path")
  endif()
endif()

# --- caravan.app (macOS) ----------------------------------------------------------
# `cmake --build --preset macos-clang --target caravan_app` packs caravan, its
# launch dylib, MoltenVK and the Homebrew libraries into bin/caravan.app, signed
# ad hoc (Port/tools/macos/make_app.py).
if(APPLE)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_custom_target(caravan_app
    COMMAND "${Python3_EXECUTABLE}" "${rodecomp_port_SOURCE_DIR}/tools/macos/make_app.py" "$<TARGET_FILE_DIR:caravan>"
    DEPENDS caravan port_launch
    COMMENT "Packing caravan.app"
    VERBATIM)
endif()

# --- port_grf_probe (debugging tool, see the file) -----------------------------------
# The probe's own source needs the client's flags (it includes client headers),
# so it is an object library like the glue; the executable only links.
rodecomp_port_client_glue("${rodecomp_port_SOURCE_DIR}/tools/grfprobe/GrfProbe.cpp")
add_library(port_grf_probe_objects OBJECT "${rodecomp_port_SOURCE_DIR}/tools/grfprobe/GrfProbe.cpp")
rodecomp_client_compile_settings(port_grf_probe_objects)
add_executable(port_grf_probe $<TARGET_OBJECTS:port_grf_probe_objects>)
target_sources(port_grf_probe PRIVATE $<TARGET_OBJECTS:rodecomp_client_objects> $<TARGET_OBJECTS:rodecomp_client_glue>)
# Vigrid's hooks are in the glue objects, so every target that takes them
# needs the core they call.
if(CARAVAN_VIGRID_UI)
  target_link_libraries(caravan PRIVATE caravan_vigrid_core)
  target_link_libraries(port_grf_probe PRIVATE caravan_vigrid_core)
endif()
target_link_libraries(port_grf_probe PRIVATE port::platform port::compat port::d3d9_backend port::granny port::audio)
set_target_properties(port_grf_probe PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
if(WIN32)
  target_sources(port_grf_probe PRIVATE
    "${RODECOMP_PORT_COMPAT_DIR}/windows/RegistryImports.cpp"
    "${RODECOMP_PORT_COMPAT_DIR}/windows/DialogImports.cpp"
    "${RODECOMP_PORT_COMPAT_DIR}/windows/ModuleImports.cpp"
    "${RODECOMP_PORT_COMPAT_DIR}/windows/NetworkImports.cpp")
  target_link_libraries(port_grf_probe PRIVATE
    user32 gdi32 imm32 advapi32 bcrypt crypt32 ws2_32 winmm shell32 shlwapi
    ole32 oleaut32 gdiplus iphlpapi version t2embed)
  if(MSVC)
    target_link_options(port_grf_probe PRIVATE /IGNORE:4217,4286)
  endif()
else()
  target_link_libraries(port_grf_probe PRIVATE port_win32_linux Threads::Threads ${CMAKE_DL_LIBS})
  if(NOT APPLE)
    target_link_options(port_grf_probe PRIVATE "LINKER:--export-dynamic-symbol=curl_*")
  endif()
  if(APPLE)
    set_target_properties(port_grf_probe PROPERTIES BUILD_RPATH "@executable_path")
  endif()
endif()
