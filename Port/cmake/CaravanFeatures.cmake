# Caravan's optional capabilities (Port/features), chosen at build time.
#
# Each one changes the client's behaviour at a hook point in Source/ (see
# Port/features/CaravanHooks.h); all are off by default, which keeps the
# client's own behaviour. Port/tools/caravan_wizard.py asks for them and
# builds the client:
#
#   cmake --preset linux-gcc -DCARAVAN_CLIENTINFO=ON -DCARAVAN_DATA_INI=ON
#
# They follow the rodecomp-plugins of the same purpose
# (https://github.com/rodecomp/rodecomp-plugins).

option(CARAVAN_CLIENTINFO
  "Read clientinfo.xml: server address and port, langtype, GM lists, loading screens, <readfolder>" OFF)
set(CARAVAN_CLIENTINFO_NAME "clientinfo.xml" CACHE STRING
  "With CARAVAN_CLIENTINFO: the file read in its place, relative to the data folder (e.g. sclientinfo.xml, or System/myinfo.xml)")
option(CARAVAN_READ_DATA_FOLDER_FIRST
  "Read loose files in the data folder before the GRF archives" OFF)
option(CARAVAN_DATA_INI
  "Load the GRF archives listed in DATA.INI's [Data] section instead of data.grf only" OFF)
set(CARAVAN_DATA_INI_FILE "" CACHE FILEPATH
  "With CARAVAN_DATA_INI: a DATA.INI to build into the client, used in place of the client folder's (which then is not needed)")
option(CARAVAN_TRANSLATE_TEXT
  "Show the Korean texts built into the client in English" OFF)
option(CARAVAN_CUSTOM_PATHS
  "Load the files named in a built-in CustomPaths.toml in place of the client's (e.g. SystemEN item names)" OFF)
set(CARAVAN_CUSTOM_PATHS_FILE "" CACHE FILEPATH
  "With CARAVAN_CUSTOM_PATHS: the CustomPaths.toml built into the client (empty: Port/features/defaults/CustomPaths.toml)")
option(CARAVAN_SERVICE_FIXES
  "Make any langtype behave like the Korean client, as a built-in ServiceFixes.toml says (Korean ExternalSettings, ...)" OFF)
set(CARAVAN_SERVICE_FIXES_FILE "" CACHE FILEPATH
  "With CARAVAN_SERVICE_FIXES: the ServiceFixes.toml built into the client (empty: Port/features/defaults/ServiceFixes.toml)")
option(CARAVAN_SKIP_EULA
  "Start at the login step, without the licence agreement (EULA) or the warning screen" OFF)
option(CARAVAN_SKIP_SSO
  "Log in with the account and password typed in the login window (plain login packet), not SSO" OFF)
option(CARAVAN_MULTIPLE_INSTANCES
  "Let several clients run at the same time (Windows; Linux and macOS always allow it)" OFF)
option(CARAVAN_WINDOW_BUTTONS
  "Give the windowed client a close button and a working minimize button (the client's window has neither)" OFF)
option(CARAVAN_TEXT_CODE_PAGE
  "Keep the client's text in one code page for every langtype (accents typed in the chat with the English langtypes, no 'English only' refusal)" OFF)
set(CARAVAN_TEXT_CODE_PAGE_NUMBER "1252" CACHE STRING
  "With CARAVAN_TEXT_CODE_PAGE: the code page (1252 Western European, 1250, 1251, 1254, ...)")
option(CARAVAN_FONT_HEIGHT
  "Draw every system font the client creates at one cell height (CARAVAN_FONT_HEIGHT_PX), like WARP's Customize Font Height (Cell)" OFF)
set(CARAVAN_FONT_HEIGHT_PX "13" CACHE STRING
  "With CARAVAN_FONT_HEIGHT: the cell height in px (the client asks for 12)")

option(CARAVAN_VIGRID_UI
  "Vigrid's native Auto / Database / Gacha windows (needs the private submodule Port/vigrid)" OFF)

set(CARAVAN_FEATURE_OPTIONS
  CARAVAN_CLIENTINFO
  CARAVAN_READ_DATA_FOLDER_FIRST
  CARAVAN_DATA_INI
  CARAVAN_TRANSLATE_TEXT
  CARAVAN_CUSTOM_PATHS
  CARAVAN_SERVICE_FIXES
  CARAVAN_SKIP_EULA
  CARAVAN_SKIP_SSO
  CARAVAN_MULTIPLE_INSTANCES
  CARAVAN_WINDOW_BUTTONS
  CARAVAN_TEXT_CODE_PAGE
  CARAVAN_FONT_HEIGHT
  CARAVAN_VIGRID_UI
)

# Vigrid's windows are in a private submodule (Port/vigrid); the public fork
# builds without them. Port/client/CMakeLists.txt includes its vigrid.cmake.
set(CARAVAN_VIGRID_DIR "${CMAKE_CURRENT_LIST_DIR}/../vigrid")
if(CARAVAN_VIGRID_UI AND NOT EXISTS "${CARAVAN_VIGRID_DIR}/vigrid.cmake")
  message(FATAL_ERROR "CARAVAN_VIGRID_UI=ON needs the private submodule Port/vigrid (git submodule update --init Port/vigrid)")
endif()

if(CARAVAN_TEXT_CODE_PAGE AND NOT CARAVAN_TEXT_CODE_PAGE_NUMBER MATCHES "^[1-9][0-9]*$")
  message(FATAL_ERROR "CARAVAN_TEXT_CODE_PAGE_NUMBER: '${CARAVAN_TEXT_CODE_PAGE_NUMBER}' is not a code page number")
endif()

if(CARAVAN_FONT_HEIGHT AND NOT CARAVAN_FONT_HEIGHT_PX MATCHES "^[1-9][0-9]?$")
  message(FATAL_ERROR "CARAVAN_FONT_HEIGHT_PX: '${CARAVAN_FONT_HEIGHT_PX}' is not a height from 1 to 99 px")
endif()

# Settings files built into the client (CARAVAN_*_FILE): the file's bytes
# become a string literal of a generated header (escaped byte by byte, so
# CP949 names survive any compiler's execution charset). Editing the file
# reconfigures. Only the file's name goes into the client (its log line), not
# the builder's folders.
set(_caravan_generated "${CMAKE_BINARY_DIR}/caravan-generated")
set(_caravan_embedded "")

# caravan_embed_file(<capability option> <file variable> <header> <symbol> [<default file>])
# writes <header> with `k<symbol>` (the text) and `k<symbol>Source` (the file
# name), and defines <file variable without _FILE>_EMBEDDED for the features
# unit. With a default file, an empty variable builds that one in.
function(caravan_embed_file option file_var header symbol)
  set(_file "${${file_var}}")
  if(NOT ${option})
    if(_file)
      message(WARNING "${file_var} is set but ${option} is OFF: the file is not built in")
    endif()
    return()
  endif()
  if(NOT _file AND ARGC GREATER 4)
    set(_file "${ARGV4}")
  endif()
  if(NOT _file)
    return()
  endif()
  file(REAL_PATH "${_file}" _path BASE_DIRECTORY "${CMAKE_SOURCE_DIR}" EXPAND_TILDE)
  if(NOT EXISTS "${_path}" OR IS_DIRECTORY "${_path}")
    message(FATAL_ERROR "${file_var}: ${_path} is not a file")
  endif()
  set_property(DIRECTORY "${CMAKE_SOURCE_DIR}" APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_path}")
  file(READ "${_path}" _hex HEX)
  string(LENGTH "${_hex}" _hex_length)
  if(_hex_length EQUAL 0)
    message(FATAL_ERROR "${file_var}: ${_path} is empty")
  endif()
  # "\xNN" per byte, one literal piece per 32 bytes (MSVC limits a piece's length).
  set(_escaped "")
  math(EXPR _last "${_hex_length} / 2 - 1")
  foreach(_index RANGE 0 ${_last})
    math(EXPR _offset "${_index} * 2")
    string(SUBSTRING "${_hex}" ${_offset} 2 _byte)
    string(APPEND _escaped "\\x${_byte}")
    math(EXPR _column "(${_index} + 1) % 32")
    if(_column EQUAL 0 AND NOT _index EQUAL _last)
      string(APPEND _escaped "\"\n    \"")
    endif()
  endforeach()
  get_filename_component(_name "${_path}" NAME)
  file(CONFIGURE OUTPUT "${_caravan_generated}/${header}" CONTENT
"// Generated by Port/cmake/CaravanFeatures.cmake from ${file_var} (@_name@).
#pragma once
inline constexpr char k${symbol}[] =
    \"@_escaped@\";
inline constexpr const char* k${symbol}Source = \"@_name@\";
" @ONLY)
  string(REGEX REPLACE "_FILE$" "_EMBEDDED" _definition "${file_var}")
  set(_caravan_embedded ${_caravan_embedded} ${_definition} PARENT_SCOPE)
  message(STATUS "Caravan: ${_name} built in from ${_path}")
endfunction()

caravan_embed_file(CARAVAN_DATA_INI CARAVAN_DATA_INI_FILE CaravanDataIni.h CaravanEmbeddedDataIni)
# The plugin settings are always built in, so the client never depends on the
# RO folder having a plugins/ folder (without it the Korean item names came back).
set(_caravan_defaults "${CMAKE_CURRENT_LIST_DIR}/../features/defaults")
caravan_embed_file(CARAVAN_CUSTOM_PATHS CARAVAN_CUSTOM_PATHS_FILE CaravanCustomPaths.h CaravanEmbeddedCustomPaths
  "${_caravan_defaults}/CustomPaths.toml")
caravan_embed_file(CARAVAN_SERVICE_FIXES CARAVAN_SERVICE_FIXES_FILE CaravanServiceFixes.h CaravanEmbeddedServiceFixes
  "${_caravan_defaults}/ServiceFixes.toml")

# The clientinfo.xml name, as a generated header (a string with backslashes
# survives that better than a -D on every compiler's command line). "/" is
# accepted for "\\", the client's separator; ".." and absolute paths are not,
# since the name is looked up in the data folder and the GRF archives.
if(NOT CARAVAN_CLIENTINFO_NAME)
  set(CARAVAN_CLIENTINFO_NAME "clientinfo.xml" CACHE STRING "" FORCE)
endif()
if(CARAVAN_CLIENTINFO)
  string(REPLACE "/" "\\" _caravan_clientinfo_name "${CARAVAN_CLIENTINFO_NAME}")
  if(NOT _caravan_clientinfo_name MATCHES "^[A-Za-z0-9_][A-Za-z0-9_. ()\\-]*$"
     OR _caravan_clientinfo_name MATCHES "\\.\\.|\\\\$")
    message(FATAL_ERROR "CARAVAN_CLIENTINFO_NAME: '${CARAVAN_CLIENTINFO_NAME}' is not a file name inside the data "
                        "folder (letters, digits, _ . - ( ) spaces and / or \\ between folders; no '..')")
  endif()
  string(REPLACE "\\" "\\\\" _caravan_clientinfo_literal "${_caravan_clientinfo_name}")
  file(CONFIGURE OUTPUT "${_caravan_generated}/CaravanClientInfoName.h" CONTENT
"// Generated by Port/cmake/CaravanFeatures.cmake from CARAVAN_CLIENTINFO_NAME.
#pragma once
inline constexpr char kCaravanClientInfoName[] = \"@_caravan_clientinfo_literal@\";
" @ONLY)
  list(APPEND _caravan_embedded CARAVAN_CLIENTINFO_NAME_EMBEDDED)
  if(NOT CARAVAN_CLIENTINFO_NAME STREQUAL "clientinfo.xml")
    message(STATUS "Caravan: clientinfo.xml read as ${_caravan_clientinfo_name}")
  endif()
elseif(NOT CARAVAN_CLIENTINFO_NAME STREQUAL "clientinfo.xml")
  message(WARNING "CARAVAN_CLIENTINFO_NAME is set but CARAVAN_CLIENTINFO is OFF: the name is not used")
endif()

set(_caravan_enabled "")
foreach(_feature IN LISTS CARAVAN_FEATURE_OPTIONS)
  if(${_feature})
    list(APPEND _caravan_enabled "${_feature}")
  endif()
endforeach()
if(_caravan_enabled)
  string(REPLACE ";" ", " _caravan_list "${_caravan_enabled}")
  message(STATUS "Caravan capabilities: ${_caravan_list}")
else()
  message(STATUS "Caravan capabilities: none (the client's own behaviour)")
endif()

# Compile definitions for the unit that implements the capabilities.
function(caravan_apply_features target)
  foreach(_feature IN LISTS CARAVAN_FEATURE_OPTIONS)
    if(${_feature})
      target_compile_definitions(${target} PRIVATE ${_feature}=1)
    endif()
  endforeach()
  if(CARAVAN_TEXT_CODE_PAGE)
    target_compile_definitions(${target} PRIVATE CARAVAN_TEXT_CODE_PAGE_NUMBER=${CARAVAN_TEXT_CODE_PAGE_NUMBER}u)
  endif()
  if(CARAVAN_FONT_HEIGHT)
    target_compile_definitions(${target} PRIVATE CARAVAN_FONT_HEIGHT_PX=${CARAVAN_FONT_HEIGHT_PX})
  endif()
  foreach(_definition IN LISTS _caravan_embedded)
    target_compile_definitions(${target} PRIVATE ${_definition}=1)
  endforeach()
  if(_caravan_embedded)
    target_include_directories(${target} PRIVATE "${_caravan_generated}")
  endif()
endfunction()
