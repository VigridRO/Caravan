// Caravan's optional capabilities: the functions Source/ calls at its hook
// points (CaravanHooks.h). Each capability is compiled in by a CMake option
// (Port/cmake/CaravanFeatures.cmake); off, its function leaves the client's
// own behaviour. They follow the rodecomp-plugins of the same purpose
// (https://github.com/rodecomp/rodecomp-plugins): AllowMultipleInstances,
// GrfsEmbedded (DATA.INI source), ReadDataFolderFirst, ClientInfo (the core
// of it: no server list window or login packet tweaks) and TranslateText.
// The plugins hook the matching executable at run time; Caravan compiles the
// client, so the same decisions are made here at those hook points.
#include "features/CaravanHooks.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_set>
#include <string_view>
#include <vector>

#include "Archive/PakRegistry.h"
#include "Client/Mode/CLoginMode.h"
#include "Client/Session/Session.h"
#include "Contents/Configuration/ServiceConfiguration.h"
#include "Contents/Configuration/ServiceEnums.h"
#include "File/File.h"
#include "Network/Connection/Connection.h"
#include "Network/TextEncoding.h"
#include "Resource/Xml/XmlNode.h"
#include "Utility/Text/LanguageCharset.h"
#include "Utility/Text/TextTokens.h"
#include "features/CustomPaths.h"
#include "features/DataIni.h"
#include "features/PluginSettings.h"
#include "features/TextPatterns.h"
#include "net/ServerRedirect.h"
#include "platform/Log.h"
#if !defined(_WIN32)
#include "platform/TextInput.h"
#endif
#if defined(CARAVAN_DATA_INI_EMBEDDED)
#include "CaravanDataIni.h"
#endif
#if defined(CARAVAN_CUSTOM_PATHS_EMBEDDED)
#include "CaravanCustomPaths.h"
#endif
#if defined(CARAVAN_SERVICE_FIXES_EMBEDDED)
#include "CaravanServiceFixes.h"
#endif
#if defined(CARAVAN_CLIENTINFO_NAME_EMBEDDED)
#include "CaravanClientInfoName.h"
#endif

// Defined in ServiceConfiguration.cpp without a header declaration.
extern bool g_clientInfoLoaded;
extern bool g_hideAccountList;
extern bool g_extendedSlot;
extern bool g_readFolder;

namespace {

#if defined(CARAVAN_CLIENTINFO)
constexpr bool kClientInfo = true;
#else
constexpr bool kClientInfo = false;
#endif
// The file read as clientinfo.xml, relative to the data folder like the
// client's own resources (CARAVAN_CLIENTINFO_NAME: servers often ship it
// under another name, e.g. sclientinfo.xml, so it does not clash with an
// official client's).
#if defined(CARAVAN_CLIENTINFO_NAME_EMBEDDED)
constexpr const char* kClientInfoName = kCaravanClientInfoName;
#else
constexpr const char* kClientInfoName = "clientinfo.xml";
#endif
#if defined(CARAVAN_READ_DATA_FOLDER_FIRST)
constexpr bool kReadDataFolderFirst = true;
#else
constexpr bool kReadDataFolderFirst = false;
#endif
#if defined(CARAVAN_DATA_INI)
constexpr bool kDataIni = true;
#else
constexpr bool kDataIni = false;
#endif
#if defined(CARAVAN_TRANSLATE_TEXT)
constexpr bool kTranslateText = true;
#else
constexpr bool kTranslateText = false;
#endif
#if defined(CARAVAN_CUSTOM_PATHS)
constexpr bool kCustomPaths = true;
#else
constexpr bool kCustomPaths = false;
#endif
#if defined(CARAVAN_SERVICE_FIXES)
constexpr bool kServiceFixes = true;
#else
constexpr bool kServiceFixes = false;
#endif
#if defined(CARAVAN_SKIP_EULA)
constexpr bool kSkipEula = true;
#else
constexpr bool kSkipEula = false;
#endif
#if defined(CARAVAN_SKIP_SSO)
constexpr bool kSkipSso = true;
#else
constexpr bool kSkipSso = false;
#endif
#if defined(CARAVAN_MULTIPLE_INSTANCES)
constexpr bool kMultipleInstances = true;
#else
constexpr bool kMultipleInstances = false;
#endif
#if defined(CARAVAN_WINDOW_BUTTONS)
constexpr bool kWindowButtons = true;
#else
constexpr bool kWindowButtons = false;
#endif
// CARAVAN_TEXT_CODE_PAGE: the code page every langtype keeps its text in
// (CARAVAN_TEXT_CODE_PAGE_NUMBER, 1252 by default); 0 keeps the service's.
#if defined(CARAVAN_TEXT_CODE_PAGE)
constexpr unsigned kTextCodePage = CARAVAN_TEXT_CODE_PAGE_NUMBER;
static_assert(kTextCodePage != 0, "CARAVAN_TEXT_CODE_PAGE_NUMBER must be a code page number");
#else
constexpr unsigned kTextCodePage = 0;
#endif

#if defined(CARAVAN_FONT_HEIGHT_PX)
constexpr int kFontHeight = CARAVAN_FONT_HEIGHT_PX;
#else
constexpr int kFontHeight = 0;
#endif

void LogCapabilities() {
  std::string list;
  const auto add = [&list](bool on, const char* name) {
    if (on) {
      list += list.empty() ? "" : ", ";
      list += name;
    }
  };
  add(kClientInfo, kClientInfoName);
  add(kReadDataFolderFirst, "data folder first");
  add(kDataIni, "DATA.INI archives");
  add(kTranslateText, "English texts");
  add(kCustomPaths, "custom paths");
  add(kServiceFixes, "service fixes");
  add(kSkipEula, "skip EULA");
  add(kSkipSso, "skip SSO login");
  add(kMultipleInstances, "multiple instances");
  add(kWindowButtons, "window buttons");
  const std::string textCodePage = "text code page " + std::to_string(kTextCodePage);
  add(kTextCodePage != 0, textCodePage.c_str());
  const std::string fontHeight = "font height " + std::to_string(kFontHeight);
  add(kFontHeight != 0, fontHeight.c_str());
  PORT_LOG_INFO("Caravan capabilities: %s", list.empty() ? "none (the client's own behaviour)" : list.c_str());
}

// UTF-8 (this file) to CP949 (the client's texts and paths), through the
// Win32 conversion functions (the port's own on Linux and macOS).
std::string Utf8ToCp949(std::string_view utf8) {
  if (utf8.empty()) {
    return {};
  }
  const int wide = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
  std::wstring buffer(static_cast<std::size_t>(wide), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), buffer.data(), wide);
  const int narrow = WideCharToMultiByte(949, 0, buffer.data(), wide, nullptr, 0, nullptr, nullptr);
  std::string result(static_cast<std::size_t>(narrow), '\0');
  WideCharToMultiByte(949, 0, buffer.data(), wide, result.data(), narrow, nullptr, nullptr);
  return result;
}

// The folder of the client's own interface images ("유저인터페이스\"), CP949.
const std::string& InterfaceFolder() {
  static const std::string folder = Utf8ToCp949("\xEC\x9C\xA0\xEC\xA0\x80\xEC\x9D\xB8\xED\x84\xB0\xED\x8E\x98\xEC\x9D\xB4\xEC\x8A\xA4\\");
  return folder;
}

bool ReadWholeFile(const char* path, std::string& text) {
  std::FILE* file = std::fopen(path, "rb");
  if (file == nullptr) {
    return false;
  }
  char chunk[4096];
  std::size_t read = 0;
  while ((read = std::fread(chunk, 1, sizeof(chunk), file)) > 0) {
    text.append(chunk, read);
  }
  std::fclose(file);
  return true;
}

bool FileExists(const char* path) {
  std::FILE* file = std::fopen(path, "rb");
  if (file == nullptr) {
    return false;
  }
  std::fclose(file);
  return true;
}

// --- clientinfo.xml ---------------------------------------------------------------------

struct ClientInfoState {
  XmlDocument* document = nullptr;
  XmlNode* root = nullptr;
  XmlNode* connection = nullptr;  // the first <connection>
  std::string host;               // <domain>, else <address>
  int port = 0;                   // <port>, 0 when absent
};

ClientInfoState& ClientInfo() {
  static auto& state = *new ClientInfoState;
  return state;
}

const std::string* ChildText(XmlNode* node, const char* name) {
  XmlNode* child = node->FindChild(name);
  return child != nullptr ? &child->Text() : nullptr;
}

// The client's ReadClientInfo (ServiceConfiguration.cpp) on <clientinfo>, without
// its error boxes for a missing or unknown <servicetype> / <servertype>: a
// private server's clientinfo.xml sets <langtype> per connection instead.
void ReadClientInfoTags(XmlNode* clientInfo) {
  static const struct {
    const char* name;
    int type;
  } kServiceTypes[] = {
      {"korea", ServiceKorea},         {"america", ServiceAmerica},       {"japan", ServiceJapan},
      {"china", ServiceChina},         {"taiwan", ServiceTaiwan},         {"thai", ServiceThai},
      {"indonesia", ServiceIndonesia}, {"philippine", ServicePhilippine}, {"malaysia", ServiceMalaysia},
      {"singapore", ServiceSingapore}, {"germany", ServiceGermany},       {"india", ServiceIndia},
      {"brazil", ServiceBrazil},       {"australia", ServiceAustralia},   {"russia", ServiceRussia},
      {"vietnam", ServiceVietnam},     {"chile", ServiceChile},           {"france", ServiceFrance},
      {"uae", ServiceUae},             {"eu", ServiceEu},
  };
  if (const std::string* service = ChildText(clientInfo, "servicetype")) {
    for (const auto& entry : kServiceTypes) {
      if (*service == entry.name) {
        g_serviceType = entry.type;
        break;
      }
    }
  }
  if (const std::string* server = ChildText(clientInfo, "servertype")) {
    if (*server == "primary") {
      g_serviceMode = g_serviceMode == ServerStage ? ServerStage : ServerPrimary;
    } else if (*server == "sakray") {
      g_serviceMode = ServerSakray;
    } else if (*server == "local") {
      g_serviceMode = ServerLocal;
    } else if (*server == "pk") {
      g_serviceMode = ServerPk;
    }
  }
  g_hideAccountList = g_hideAccountList || clientInfo->FindChild("hideaccountlist") != nullptr;
  g_extendedSlot = g_extendedSlot || clientInfo->FindChild("extendedslot") != nullptr;
  g_readFolder = g_readFolder || clientInfo->FindChild("readfolder") != nullptr;
  if (XmlNode* loading = clientInfo->FindChild("loading")) {
    for (XmlNode* image = loading->FindChild("image"); image != nullptr; image = image->FindSibling("image")) {
      g_loadingScreens.push_back(InterfaceFolder() + image->Text());
    }
  }
  if (const std::string* homepage = ChildText(clientInfo, "viewhomepage")) {
    std::snprintf(g_homepageUrl, sizeof(g_homepageUrl), "%s", homepage->c_str());
  }
  g_clientInfoLoaded = true;
}

void ReadIds(XmlNode* list, std::vector<int>& output) {
  output.clear();
  for (XmlNode* admin = list->FindChild("admin"); admin != nullptr; admin = admin->FindSibling("admin")) {
    output.push_back(std::atoi(admin->Text().c_str()));
  }
}

// One <connection>, applied after InitializeServiceStrings has set up the
// client's built-in (kRO) configuration.
void ApplyConnection(XmlNode* connection) {
  ClientInfoState& state = ClientInfo();
  const std::string* domain = ChildText(connection, "domain");
  const std::string* address = ChildText(connection, "address");
  if (const std::string* host = domain != nullptr && !domain->empty() ? domain : address) {
    state.host = *host;
    // A "host:port" <domain> names its port.
    const std::size_t colon = state.host.rfind(':');
    if (colon != std::string::npos) {
      state.port = std::atoi(state.host.c_str() + colon + 1);
      state.host.erase(colon);
    }
  }
  if (const std::string* port = ChildText(connection, "port")) {
    state.port = std::atoi(port->c_str());
  }

  // InitializeServiceConfiguration filled both lists with kRO's own IDs; only
  // clientinfo.xml's count: <aid>, and <yellow> or else the <aid> list.
  g_adminAccountIds.clear();
  g_monsterJobs.clear();
  if (XmlNode* aid = connection->FindChild("aid")) {
    ReadIds(aid, g_adminAccountIds);
  }
  if (XmlNode* yellow = connection->FindChild("yellow")) {
    ReadIds(yellow, g_monsterJobs);
  }
  if (g_monsterJobs.empty()) {
    g_monsterJobs.assign(g_adminAccountIds.begin(), g_adminAccountIds.end());
  }
  if (XmlNode* loading = connection->FindChild("loading")) {
    g_loadingScreens.clear();
    for (XmlNode* image = loading->FindChild("image"); image != nullptr; image = image->FindSibling("image")) {
      if (image->Text().empty()) {
        break;
      }
      g_loadingScreens.push_back(InterfaceFolder() + image->Text());
    }
  }
  if (g_loadingScreens.empty()) {
    g_loadingScreens.push_back(InterfaceFolder() + "loading00.jpg");
  }
  if (const std::string* langtype = ChildText(connection, "langtype")) {
    g_serviceFlag07 = std::atoi(langtype->c_str());
  }
}

bool IsIpv4(std::string_view host) {
  int dots = 0;
  for (const char c : host) {
    if (c == '.') {
      ++dots;
    } else if (c < '0' || c > '9') {
      return false;
    }
  }
  return dots == 3;
}

// --- English texts -----------------------------------------------------------------------

// The Korean texts built into the client (not its data files), UTF-8 here and
// converted to CP949 once. Found in: the date of character deletion
// (UIChooseSellBuyWnd and others), window titles and buttons, the cash shop
// total, the hourly play-time notice (GameModePackets), the illegal-program
// report window (UIMacroReport).
struct Translation {
  const char* korean;   // UTF-8
  const char* english;  // ASCII
};

constexpr Translation kTranslations[] = {
    {"%d\xEB\x85\x84 %d\xEC\x9B\x94 %d\xEC\x9D\xBC %d\xEC\x8B\x9C %d\xEB\xB6\x84 %d\xEC\xB4\x88", "%d/%d/%d %d:%d:%d"},
    {"\xEB\xA9\x94\xEC\x8B\x9C\xEC\xA7\x80", "Message"},
    {"\xEB\xA9\x94\xEC\x84\xB8\xEC\xA7\x80", "Message"},
    {"\xEA\xB2\x8C\xEC\x9E\x84 \xEC\x84\xA4\xEC\xA0\x95", "Game Settings"},
    {"Total : %d \xEC\xBA\x90\xEC\x8B\x9C", "Total : %d Cash"},
    {"%d\xEA\xB0\x9C", "%d ea"},
    {"\xEB\x8B\xAB\xEA\xB8\xB0", "Close"},
    {"\xEC\xB9\xB4\xED\x8A\xB8 \xED\x95\xB4\xEC\xA0\x9C", "Remove Cart"},
    {"\xEC\x97\xBC\xEC\x83\x89\xEC\xA0\x9C\xEA\xB1\xB0", "Remove Dye"},
    {"%d \xEC\x8B\x9C\xEA\xB0\x84\xEC\x9D\xB4 \xEA\xB2\xBD\xEA\xB3\xBC\xED\x96\x88\xEC\x8A\xB5\xEB\x8B\x88\xEB\x8B\xA4.",
     "%d hour(s) have passed."},
    {"\xEA\xB3\xBC\xEB\x8F\x84\xED\x95\x9C \xEA\xB2\x8C\xEC\x9E\x84\xEC\x9D\xB4\xEC\x9A\xA9\xEC\x9D\x80 "
     "\xEC\xA0\x95\xEC\x83\x81\xEC\xA0\x81\xEC\x9D\xB8 \xEC\x9D\xBC\xEC\x83\x81\xEC\x83\x9D\xED\x99\x9C\xEC\x97\x90 "
     "\xEC\xA7\x80\xEC\x9E\xA5\xEC\x9D\x84 \xEC\xA4\x84 \xEC\x88\x98 \xEC\x9E\x88\xEC\x8A\xB5\xEB\x8B\x88\xEB\x8B\xA4.",
     "Excessive gaming may interfere with your normal daily life."},
    {"\xEC\x8B\xA0\xEA\xB3\xA0 \xEB\x82\xB4\xEC\x9A\xA9\xEC\x9D\x84 \xEC\x9E\x85\xEB\xA0\xA5\xED\x95\x98\xEC\x84\xB8\xEC\x9A\x94.",
     "Please enter the details of your report."},
    {"\xEB\xB6\x88\xEB\xB2\x95 \xED\x94\x84\xEB\xA1\x9C\xEA\xB7\xB8\xEB\x9E\xA8 \xEC\x9D\x98\xEC\x8B\xAC \xEC\x8B\xA0\xEA\xB3\xA0",
     "Report Suspected Illegal Program"},
    {"\xEB\xB2\x84\xEA\xB7\xB8 \xEB\xB0\x8F \xEC\x8B\x9C\xEC\x8A\xA4\xED\x85\x9C \xEC\x95\x85\xEC\x9A\xA9", "Bug and System Abuse"},
    {"\xEA\xB8\xB0\xEB\x8A\xA5 \xEC\x95\x85\xEC\x9A\xA9 \xEC\x8B\x9C \xEC\xA0\x9C\xEC\x9E\xAC\xEB\xA5\xBC "
     "\xEB\xB0\x9B\xEC\x9D\x84 \xEC\x88\x98 \xEC\x9E\x88\xEC\x8A\xB5\xEB\x8B\x88\xEB\x8B\xA4.",
     "Abusing this feature may result in sanctions."},
    {"\xEC\x9C\xA0\xEC\xA0\x80 \xEC\x8B\xA0\xEA\xB3\xA0", "Report Player"},
};

const std::vector<caravan::TextPattern>& TranslationPatterns() {
  static const std::vector<caravan::TextPattern> patterns = [] {
    std::vector<caravan::TextPattern> result;
    // "닫기" (close) in CP949: without a working conversion no pattern could
    // ever match, so say so instead of failing silently.
    if (Utf8ToCp949("\xEB\x8B\xAB\xEA\xB8\xB0") != "\xB4\xDD\xB1\xE2") {
      PORT_LOG_WARN("English texts: no UTF-8 to CP949 conversion on this system, texts stay Korean");
      return result;
    }
    for (const Translation& entry : kTranslations) {
      result.push_back({Utf8ToCp949(entry.korean), entry.english});
    }
    PORT_LOG_INFO("English texts: %u built-in texts translated", static_cast<unsigned>(result.size()));
    return result;
  }();
  return patterns;
}

// --- Service fixes -------------------------------------------------------------

struct ServiceFixesState {
  bool koreanExternalSettings = false;
  bool noMessageRot = false;
  bool serviceFlags = false;
};

const ServiceFixesState& ServiceFixes() {
  static const ServiceFixesState state = [] {
    ServiceFixesState result;
    if (!kServiceFixes) {
      return result;
    }
    std::string text;
    const char* file = nullptr;
#if defined(CARAVAN_SERVICE_FIXES_EMBEDDED)
    // Built in at compile time (CARAVAN_SERVICE_FIXES_FILE, or the default in
    // Port/features/defaults): the RO folder's plugins/ is never read.
    text.assign(kCaravanEmbeddedServiceFixes, sizeof(kCaravanEmbeddedServiceFixes) - 1);
    file = kCaravanEmbeddedServiceFixesSource;
#endif
    const std::vector<caravan::PluginSetting> settings =
        file != nullptr ? caravan::ParsePluginSettings(text) : std::vector<caravan::PluginSetting>();
    // Without the file: the plugin's defaults, all on.
    result.koreanExternalSettings = caravan::PluginSettingBool(settings, "KoreanExternalSettings", true);
    result.noMessageRot = caravan::PluginSettingBool(settings, "NoMessageRot", true);
    result.serviceFlags = caravan::PluginSettingBool(settings, "ServiceFlags", true);
    PORT_LOG_INFO("Service fixes (%s): Korean ExternalSettings %s, no message decoding %s, service flags always %s",
                  file != nullptr ? file : "defaults", result.koreanExternalSettings ? "on" : "off",
                  result.noMessageRot ? "on" : "off", result.serviceFlags ? "on" : "off");
    return result;
  }();
  return state;
}

// --- Custom paths --------------------------------------------------------------

struct CustomPathsState {
  caravan::PathRedirects redirects;
  std::string licence;
  // Every path handed out, so the pointers stay valid (node-based set).
  std::mutex mutex;
  std::unordered_set<std::string> paths;
};

CustomPathsState& CustomPaths() {
  static CustomPathsState* state = [] {
    auto* result = new CustomPathsState;
    if (!kCustomPaths) {
      return result;
    }
    std::string text;
#if defined(CARAVAN_CUSTOM_PATHS_EMBEDDED)
    // Built in at compile time (CARAVAN_CUSTOM_PATHS_FILE, or the default in
    // Port/features/defaults): the RO folder's plugins/ is never read, so a
    // missing plugins/ folder cannot bring the Korean tables back.
    text.assign(kCaravanEmbeddedCustomPaths, sizeof(kCaravanEmbeddedCustomPaths) - 1);
    const char* file = kCaravanEmbeddedCustomPathsSource;
    PORT_LOG_INFO("Custom paths: the settings built into the client (from %s)", file);
#else
    const char* file = "none";
#endif
    for (const caravan::CustomPathSetting& setting : caravan::ParseCustomPathsToml(text)) {
      if (setting.name == "Licence") {
        result->licence = setting.value;
        PORT_LOG_INFO("Custom paths: licence -> %s", setting.value.c_str());
        continue;
      }
      const std::vector<std::string_view> originals = caravan::CustomPathOriginals(setting.name);
      if (originals.empty()) {
        PORT_LOG_WARN("Custom paths: unknown setting %s in %s, ignored", setting.name.c_str(), file);
        continue;
      }
      for (const std::string_view original : originals) {
        result->redirects.Add(std::string(original), setting.value);
      }
      PORT_LOG_INFO("Custom paths: %.*s -> %s", static_cast<int>(originals[0].size()), originals[0].data(),
                    setting.value.c_str());
    }
    return result;
  }();
  return *state;
}

}  // namespace

bool CaravanAllowMultipleInstances() {
  // WinMain's first hook point: a good place to say what this build does.
  static const bool logged = (LogCapabilities(), true);
  (void)logged;
  return kMultipleInstances;
}

void CaravanAddArchives(PakRegistry& registry, const char* dataGrf) {
  if (!kDataIni) {
    registry.Add(dataGrf);
    return;
  }
  std::string text;
#if defined(CARAVAN_DATA_INI_EMBEDDED)
  // Built in (CARAVAN_DATA_INI_FILE): the client folder's DATA.INI is not read.
  text.assign(kCaravanEmbeddedDataIni, sizeof(kCaravanEmbeddedDataIni) - 1);
  PORT_LOG_INFO("DATA.INI archives: the list built into the client (from %s)", kCaravanEmbeddedDataIniSource);
#else
  if (!ReadWholeFile("DATA.INI", text) && !ReadWholeFile("data.ini", text)) {
    PORT_LOG_WARN("DATA.INI archives: no DATA.INI in the data folder, loading %s only", dataGrf);
    registry.Add(dataGrf);
    return;
  }
#endif
  int added = 0;
  for (const caravan::DataIniEntry& entry : caravan::ParseDataIni(text)) {
    // PakRegistry::Add keeps an archive that failed to open, and the first
    // lookup through it crashes: skip missing files.
    if (!FileExists(entry.file.c_str())) {
      PORT_LOG_WARN("DATA.INI archives: %d=%s not found, skipped", entry.key, entry.file.c_str());
      continue;
    }
    PORT_LOG_INFO("DATA.INI archives: %d=%s", entry.key, entry.file.c_str());
    registry.Add(entry.file.c_str());
    ++added;
  }
  if (added == 0) {
    PORT_LOG_WARN("DATA.INI archives: no usable [Data] entry, loading %s only", dataGrf);
    registry.Add(dataGrf);
  }
}

bool CaravanReadDataFolderFirst() {
  return kReadDataFolderFirst || (kClientInfo && g_readFolder);
}

void CaravanBeforeServiceStrings() {
  if (!kClientInfo) {
    return;
  }
  ClientInfoState& state = ClientInfo();
  CFile file;
  if (!file.Open(kClientInfoName, 0, true, false)) {
    PORT_LOG_WARN("%s: not found in the data folder or the archives, the client's own configuration is used", kClientInfoName);
    return;
  }
  state.document = new XmlDocument();
  const char* data = static_cast<const char*>(file.GetData());
  state.document->Parse(data, data + file.GetSize());
  file.Close();
  state.root = state.document->FindChild("clientinfo");
  if (state.root == nullptr) {
    PORT_LOG_WARN("%s: no <clientinfo> element, ignored", kClientInfoName);
    return;
  }
  ReadClientInfoTags(state.root);
  state.connection = state.root->FindChild("connection");
  if (state.connection != nullptr) {
    // The service type drives InitializeServiceStrings, so it is set before.
    if (const std::string* langtype = ChildText(state.connection, "langtype")) {
      g_serviceType = std::atoi(langtype->c_str());
    }
  }
}

void CaravanAfterServiceStrings() {
  if (kTextCodePage != 0) {
    // InitializeLanguage just chose the service's code page (0, the ANSI code
    // page, for the English services: 949 in the port, so "é" was a lead byte
    // to the edit boxes). Replacing it makes the edit boxes, the client's input
    // object (on its next WM_INPUTLANGCHANGE) and the UTF-8 tables converted
    // with g_textCodePage all use the chosen one, as a client on a Windows with
    // that ANSI code page would for those services.
    PORT_LOG_INFO("Text code page: %u (langtype %d had %u)", kTextCodePage, g_serviceType, g_textCodePage);
    g_textCodePage = kTextCodePage;
  }
#if !defined(_WIN32)
  // Not a capability: typed text has to reach the client in the code page it
  // keeps its text in (platform/TextInput.h), chosen by InitializeLanguage
  // just now. Same rule as CLanguageBase's code page; with
  // CARAVAN_TEXT_CODE_PAGE that one wins over the keyboard's too.
  const auto language = static_cast<std::uint16_t>(reinterpret_cast<std::uintptr_t>(GetKeyboardLayout(0)));
  port::SetClientTextCodePage(kTextCodePage != 0 ? kTextCodePage : g_inlineCharset ? LanguageCodePage(language) : g_textCodePage);
#endif
  if (kCustomPaths && !CustomPaths().licence.empty()) {
    g_licenceFileName = CustomPaths().licence.c_str();
  }
  ClientInfoState& state = ClientInfo();
  if (!kClientInfo || state.root == nullptr) {
    return;
  }
  if (state.connection != nullptr) {
    ApplyConnection(state.connection);
  }
  if (!state.host.empty()) {
    port::net::SetDefaultServer(state.host);
  }
  PORT_LOG_INFO("%s: langtype %d, server %s:%s, %u admin account(s), %u yellow-list account(s)%s", kClientInfoName, g_serviceType,
                state.host.empty() ? "(none, 127.0.0.1)" : state.host.c_str(),
                state.port != 0 ? std::to_string(state.port).c_str() : "(client's)",
                static_cast<unsigned>(g_adminAccountIds.size()), static_cast<unsigned>(g_monsterJobs.size()),
                g_readFolder ? ", <readfolder>" : "");
}

void CaravanRedirectConnection(const char* overrideAddress, sockaddr_in* address) {
  if (!kClientInfo || overrideAddress == nullptr || overrideAddress[0] == '\0' || address == nullptr) {
    return;
  }
  const ClientInfoState& state = ClientInfo();
  if (state.port == 0) {
    return;
  }
  const std::string_view target(overrideAddress);
  const std::string_view host = target.substr(0, target.rfind(':'));
  if (host.empty() || IsIpv4(host)) {
    return;
  }
  // The host name already resolved to the server (net/ServerRedirect); only
  // the client's built-in port is replaced.
  address->sin_port = htons(static_cast<u_short>(state.port));
}

void CaravanTranslateText(const char*& text, int& bytes) {
  if (!kTranslateText || text == nullptr || bytes <= 0) {
    return;
  }
  thread_local std::string buffer;
  std::string rewritten;
  if (caravan::RewriteText(std::string_view(text, static_cast<std::size_t>(bytes)), TranslationPatterns(), rewritten)) {
    buffer = std::move(rewritten);
    text = buffer.c_str();
    bytes = static_cast<int>(buffer.size());
  }
}

const char* CaravanCustomPath(const char* path) {
  if (!kCustomPaths || path == nullptr) {
    return path;
  }
  CustomPathsState& state = CustomPaths();
  std::string replaced;
  if (state.redirects.Empty() || !state.redirects.Resolve(path, replaced)) {
    return path;
  }
  std::lock_guard lock(state.mutex);
  return state.paths.insert(std::move(replaced)).first->c_str();
}

int CaravanExternalSettingsService(int serviceType) {
  return kServiceFixes && ServiceFixes().koreanExternalSettings ? static_cast<int>(ServiceKorea) : serviceType;
}

bool CaravanAllowNonAsciiText() {
  // The server still has the last word (rAthena: char_name_option, and its
  // own checks on chat); the client only stops refusing the text itself.
  return kTextCodePage != 0;
}

// Win32 values, spelled out so this file needs no windows.h for them.
constexpr std::uint32_t kWsPopup = 0x80000000u;    // WS_POPUP
constexpr std::uint32_t kWsSysMenu = 0x00080000u;  // WS_SYSMENU
constexpr unsigned kScMinimize = 0xF020;           // SC_MINIMIZE
constexpr unsigned kScRestore = 0xF120;            // SC_RESTORE

std::uint32_t CaravanWindowStyle(std::uint32_t style) {
  // The windowed client asks for WS_CAPTION | WS_MINIMIZEBOX without
  // WS_SYSMENU, and Windows draws no caption buttons without it, not even
  // the minimize box. The system menu adds the close button; it does not
  // change the frame AdjustWindowRect computes. Fullscreen (WS_POPUP) has
  // no caption, so it is left alone.
  if (kWindowButtons && (style & kWsPopup) == 0) {
    style |= kWsSysMenu;
  }
  return style;
}

bool CaravanAllowSystemCommand(unsigned command) {
  // The client's WndProc drops SC_MINIMIZE and SC_RESTORE in windowed mode
  // (ApplicationWindow.cpp, WM_SYSCOMMAND). Letting both through gives the
  // minimize button a use and lets the taskbar bring the window back; the
  // renderer skips frames while the window is 0 x 0 (Swapchain::Recreate).
  return kWindowButtons && (command == kScMinimize || command == kScRestore);
}

bool CaravanSkipMessageRot() {
  return kServiceFixes && ServiceFixes().noMessageRot;
}

bool CaravanAlwaysStoreServiceFlags() {
  return kServiceFixes && ServiceFixes().serviceFlags;
}

bool CaravanServerFromClientInfo() {
  return kClientInfo;
}

int CaravanLoginStartMode(int mode) {
  if (kSkipEula && (mode == LOGIN_STATE_LICENSE || mode == LOGIN_STATE_WARNING)) {
    PORT_LOG_INFO("Skip EULA: %s skipped", mode == LOGIN_STATE_LICENSE ? "licence agreement" : "warning screen");
    return LOGIN_STATE_SELECT_ACCOUNT;
  }
  return mode;
}

bool CaravanPlainAccountLogin() {
  if (kSkipSso) {
    PORT_LOG_INFO("Skip SSO login: sending the plain login packet with the typed account");
  }
  return kSkipSso;
}

int CaravanLoginWindowState(int state) {
  if (kClientInfo && state == LOGIN_STATE_CONNECT_AGENCY && !ClientInfo().host.empty()) {
    return LOGIN_STATE_CONNECT_ACCOUNT_SERVER;
  }
  return state;
}

#if defined(CARAVAN_FONT_HEIGHT_PX)
// CARAVAN_FONT_HEIGHT: what WARP's "Customize Font Height (Cell)" patch does
// to Ragexe (WARP, Neo-Mind, GPL-3.0; behaviour only, no code taken): every
// CreateFontA call the client makes gets the one positive height, a cell
// height, whatever it asked for (12 for most text). The client's only call,
// FontEntry::CreateSystemFont, is renamed to this function in its unit
// (Port/client/CMakeLists.txt), so no hook point in Source/ is needed. The
// fonts loaded through CreateFontIndirectA (the embedded Rix fonts and
// S-Core Dream) keep their heights, as under the WARP patch.
extern "C" HFONT WINAPI CaravanCreateFontA(int height, int width, int escapement, int orientation, int weight, DWORD italic,
                                           DWORD underline, DWORD strikeOut, DWORD charSet, DWORD outPrecision,
                                           DWORD clipPrecision, DWORD quality, DWORD pitchAndFamily, LPCSTR faceName) {
  static std::once_flag logged;
  std::call_once(logged, [height] { PORT_LOG_INFO("Font height: client fonts at %d px (the client asked for %d)", kFontHeight, height); });
  return CreateFontA(kFontHeight, width, escapement, orientation, weight, italic, underline, strikeOut, charSet, outPrecision,
                     clipPrecision, quality, pitchAndFamily, faceName);
}
#endif
