// Hook points for Caravan's optional capabilities (Port/features).
//
// Caravan compiles the decompiled client itself, so it cannot hook the
// executable at run time like the rodecomp-plugins do. Instead Source/ calls
// these functions at a few places, each call inside #if defined(RODECOMP_PORT)
// so the matching x86 build never sees them:
//
//   Client/Application/Launcher.cpp  instance mutex, the data.grf load, around
//                                    InitializeServiceStrings, the first login screen,
//                                    the game window's style
//   Client/Application/ApplicationWindow.cpp
//                                    WndProc's WM_SYSCOMMAND (minimize, restore)
//   Archive/PakRegistry.cpp          PakRegistry::Read, PakRegistry::Exists
//   ThirdParty/lua/src/lauxlib.c     luaL_loadfile (C; see CaravanCustomPath)
//   UI/Window/UIWindow.cpp           DrawTextAt, DrawRightAlignedText
//   Network/Connection/Connection.cpp CConnection::Connect
//   Client/Session/Session.cpp       CSession::LoadExternalSettings
//   Client/Mode/ModeLifetime.cpp     CSession::SetServiceFlags
//   Contents/Tables/MessageTable.cpp DecodeMessageRot
//   Contents/Jobs/JobInheritance.cpp CSession::ValidateCharacterName
//   Client/Mode/LoginMode.cpp        the account login packet (CLoginMode::OnChangeState),
//                                    the login window's next state (CLoginMode::SendMsg)
//
// Each capability is chosen at build time (CMake options CARAVAN_*, see
// Port/cmake/CaravanFeatures.cmake, or the wizard Port/tools/caravan_wizard.py).
// A capability that is off leaves the client's own behaviour: the functions
// then return at once.
#pragma once

#if defined(__cplusplus)
extern "C" {
#endif

// CARAVAN_CUSTOM_PATHS: the path to open in place of `path`, following the
// CustomPaths.toml built into the client (the CustomPaths plugin's format;
// CARAVAN_CUSTOM_PATHS_FILE or Port/features/defaults/CustomPaths.toml);
// `path` itself when nothing replaces it. The result stays valid for the
// life of the process. Called where the client opens files by name:
// PakRegistry::Read / Exists, luaL_loadfile, and the audio streams.
const char* CaravanCustomPath(const char* path);

#if defined(__cplusplus)
}

#include <cstdint>

class PakRegistry;
struct sockaddr_in;

// CARAVAN_MULTIPLE_INSTANCES: true lets WinMain start although another client
// holds the "MutexInit" single-instance mutex.
bool CaravanAllowMultipleInstances();

// CARAVAN_WINDOW_BUTTONS: the window style WinMain creates the game window
// with; adds WS_SYSMENU to a windowed (non-WS_POPUP) style, so the caption
// shows a close and a minimize button. Otherwise `style` unchanged.
std::uint32_t CaravanWindowStyle(std::uint32_t style);

// CARAVAN_WINDOW_BUTTONS: true lets the WndProc pass this WM_SYSCOMMAND
// command (wParam & 0xFFF0) on to DefWindowProc in windowed mode, where the
// client drops it: SC_MINIMIZE and SC_RESTORE.
bool CaravanAllowSystemCommand(unsigned command);

// CARAVAN_DATA_INI: loads the archives listed in DATA.INI's [Data] section in
// place of WinMain's single data.grf; otherwise adds `dataGrf` as the client does.
void CaravanAddArchives(PakRegistry& registry, const char* dataGrf);

// CARAVAN_READ_DATA_FOLDER_FIRST (or clientinfo.xml's <readfolder>): true makes
// PakRegistry::Read try the loose file in the data folder before the archives.
bool CaravanReadDataFolderFirst();

// CARAVAN_CLIENTINFO: read clientinfo.xml before WinMain's
// InitializeServiceStrings and apply its first <connection> after it.
// CARAVAN_TEXT_CODE_PAGE: CaravanAfterServiceStrings sets g_textCodePage to
// CARAVAN_TEXT_CODE_PAGE_NUMBER for every langtype. It also tells the Linux /
// macOS shims the client's text code page (always; platform/TextInput.h).
void CaravanBeforeServiceStrings();
void CaravanAfterServiceStrings();

// CARAVAN_TEXT_CODE_PAGE: true makes CSession::ValidateCharacterName accept
// bytes above 0x7F. The America service (langtype 1) runs every chat line,
// chat room title and character name through it and answers "English only"
// (MSI_ENGLISHONLY) to an accented letter; with a Western text code page
// those letters are what the player meant to type.
bool CaravanAllowNonAsciiText();

// CARAVAN_SKIP_EULA: the login screen WinMain starts in, given its choice
// `mode` (g_loginStartMode): the licence agreement and the warning screen become
// the account step they lead to; other modes are kept.
int CaravanLoginStartMode(int mode);

// CARAVAN_SKIP_SSO: true makes the account login send the plain login packet
// (0x64: the account and password typed in the login window) for Korea,
// Brazil and France too, instead of the SSO packet (0x825) or the launcher's
// login, like the ClientInfo plugin's AlwaysSendLogin.
bool CaravanPlainAccountLogin();

// CARAVAN_CLIENTINFO: the state the login window's OK moves to, given the
// client's `state`. With a server from clientinfo.xml, the Korean agency step
// (kro-agency) becomes the account login on that server, as the ClientInfo
// plugin does; other states are kept.
int CaravanLoginWindowState(int state);

// CARAVAN_CLIENTINFO: true when the server comes from clientinfo.xml only;
// caravan's main() then ignores --server and RODECOMP_SERVER.
bool CaravanServerFromClientInfo();

// CARAVAN_CLIENTINFO: sends a connection the client addresses by host name
// (the login and agency servers) to clientinfo.xml's server and port.
// Character and map servers come as IP addresses from the server and are left alone.
void CaravanRedirectConnection(const char* overrideAddress, sockaddr_in* address);

// CARAVAN_TRANSLATE_TEXT: replaces the Korean texts built into the client with
// English before the UI draws them; `text` and `bytes` are updated in place.
void CaravanTranslateText(const char*& text, int& bytes);

// CARAVAN_SERVICE_FIXES, after the ServiceFixes plugin's settings
// (a ServiceFixes.toml built into the client: CARAVAN_SERVICE_FIXES_FILE or
// Port/features/defaults/ServiceFixes.toml; a setting left out is on):
// KoreanExternalSettings: the service type whose Lua Files\service_*\ExternalSettings
// CSession::LoadExternalSettings loads; ServiceKorea for any `serviceType`,
// as the client's data may hold only service_korea.
int CaravanExternalSettingsService(int serviceType);
// NoMessageRot: true makes DecodeMessageRot leave the text as it is.
bool CaravanSkipMessageRot();
// ServiceFlags: true makes CSession::SetServiceFlags store the server's
// service flags for every service type.
bool CaravanAlwaysStoreServiceFlags();

#endif  // __cplusplus
