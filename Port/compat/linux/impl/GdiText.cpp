// Linux: GDI text on FreeType and fontconfig.
//
// Fonts are resolved through fontconfig from the LOGFONT (face name in the
// ANSI code page, weight, italic, and the character set as a language: the
// Korean client asks for 굴림 with HANGUL_CHARSET, which fontconfig maps to an
// installed Korean font such as Nanum Gothic). Sizes follow GDI: a negative
// lfHeight is the em size in pixels, a positive one the cell height. Like
// GDI, the font's VDMX table (hinted ascent and descent per pixel size) picks
// the size and the metrics when it has one; otherwise the OS/2 table's Windows
// metrics do.
//
// Text is drawn into the DIB section selected into the DC like GDI does:
// monochrome glyphs for NONANTIALIASED_QUALITY (what the client asks for),
// anti-aliased otherwise; TA_LEFT / RIGHT / CENTER and TA_TOP / BASELINE /
// BOTTOM alignment; TRANSPARENT or OPAQUE background. Characters missing from
// the chosen face come from a fallback face for the client's language.
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SYNTHESIS_H
#include FT_TRUETYPE_TABLES_H
#include FT_TRUETYPE_TAGS_H
#include <fontconfig/fontconfig.h>
#include <limits.h>
#include <strings.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <tuple>
#include <vector>

#include "Gdi32Internal.h"
#include "gdiplus.h"
#include "platform/Log.h"
#include "platform/NoDestroy.h"

namespace port::win32 {

// A sized face: the FreeType face (owned per face file and size) and the GDI
// metrics derived from it.
struct FontFace {
  FT_Face face = nullptr;
  int ascent = 0;
  int descent = 0;
  bool syntheticBold = false;
  bool syntheticItalic = false;
  bool monochrome = false;
  std::shared_ptr<FontFace> fallback;  // for characters the face lacks
  ~FontFace() {
    if (face != nullptr) {
      FT_Done_Face(face);
    }
  }
};

FontObject::~FontObject() = default;

namespace {

PORT_NO_DESTROY std::recursive_mutex g_textMutex;

FT_Library Library() {
  static FT_Library library = [] {
    FT_Library created = nullptr;
    if (FT_Init_FreeType(&created) != 0) {
      PORT_LOG_ERROR("FreeType initialisation failed: no text");
    }
    return created;
  }();
  return library;
}

FcConfig* Config() {
  static FcConfig* config = [] {
#if defined(__APPLE__)
    // caravan.app ships its own configuration for the macOS font folders
    // (Port/tools/macos/fonts.conf); the bundled libfontconfig would look for
    // Homebrew's otherwise. The user's FONTCONFIG_FILE wins.
    char executable[PATH_MAX];
    std::uint32_t size = sizeof(executable);
    if (std::getenv("FONTCONFIG_FILE") == nullptr && _NSGetExecutablePath(executable, &size) == 0) {
      std::string conf = executable;
      conf = conf.substr(0, conf.rfind('/')) + "/../Resources/fonts/fonts.conf";
      if (access(conf.c_str(), R_OK) == 0) {
        setenv("FONTCONFIG_FILE", conf.c_str(), 0);
      }
    }
#endif
    FcInit();
    return FcConfigGetCurrent();
  }();
  return config;
}

const char* Language(BYTE charset) {
  switch (charset) {
    case 129: return "ko";      // HANGUL_CHARSET
    case 128: return "ja";      // SHIFTJIS_CHARSET
    case 134: return "zh-cn";   // GB2312_CHARSET
    case 136: return "zh-tw";   // CHINESEBIG5_CHARSET
    case 222: return "th";      // THAI_CHARSET
    case 204: return "ru";      // RUSSIAN_CHARSET
    case 0: return "en";        // ANSI_CHARSET
    default: break;             // DEFAULT_CHARSET: the ANSI code page's language
  }
  switch (AnsiCodePage()) {
    case 949: return "ko";
    case 932: return "ja";
    case 936: return "zh-cn";
    case 950: return "zh-tw";
    case 874: return "th";
    case 1251: return "ru";
    default: return "en";
  }
}

// One row of a VDMX table: the hinted extent of the font at a pixel size.
struct VdmxRow {
  unsigned ppem = 0;
  int yMax = 0;  // ascent in pixels
  int yMin = 0;  // descent in pixels, negative
};

// The VDMX rows for a 1:1 device aspect ratio, by ascending size; empty when
// the font has no usable table. GDI maps a positive lfHeight (cell height)
// with this table: Arial at height 14 is 11 pixels per em (11 + 3 = 14), not
// the 12.5 that the Windows ascent and descent give (OpenType spec, "VDMX";
// Wine's load_VDMX does the same).
std::vector<VdmxRow> ReadVdmx(FT_Face face) {
  std::vector<VdmxRow> rows;
  FT_ULong length = 0;
  if (!FT_IS_SFNT(face) || FT_Load_Sfnt_Table(face, TTAG_VDMX, 0, nullptr, &length) != 0 || length < 6) {
    return rows;
  }
  std::vector<unsigned char> table(length);
  if (FT_Load_Sfnt_Table(face, TTAG_VDMX, 0, table.data(), &length) != 0) {
    return rows;
  }
  const auto u16 = [&table](std::size_t at) -> unsigned { return at + 2 <= table.size() ? table[at] << 8 | table[at + 1] : 0; };
  const auto s16 = [&u16](std::size_t at) { return static_cast<int>(static_cast<std::int16_t>(u16(at))); };
  // Header: version, numRecs, numRatios; then numRatios ratio ranges
  // (charset, xRatio, yStartRatio, yEndRatio) and as many group offsets.
  const unsigned ratios = u16(4);
  std::size_t group = 0;
  for (unsigned index = 0; index < ratios; ++index) {
    const std::size_t ratio = 6 + 4 * static_cast<std::size_t>(index);
    if (ratio + 4 > table.size()) {
      break;
    }
    const unsigned x = table[ratio + 1], yStart = table[ratio + 2], yEnd = table[ratio + 3];
    // A screen is 1:1; an all-zero range matches any ratio.
    if ((x == 0 && yStart == 0 && yEnd == 0) || (yStart <= x && x <= yEnd)) {
      group = u16(6 + 4 * static_cast<std::size_t>(ratios) + 2 * static_cast<std::size_t>(index));
      break;
    }
  }
  if (group == 0) {
    return rows;
  }
  // Group: recs, startsz, endsz, then recs rows of (yPelHeight, yMax, yMin).
  const unsigned count = u16(group);
  for (unsigned index = 0; index < count; ++index) {
    const std::size_t row = group + 4 + 6 * static_cast<std::size_t>(index);
    if (row + 6 > table.size()) {
      break;
    }
    rows.push_back(VdmxRow{u16(row), s16(row + 2), s16(row + 4)});
  }
  return rows;
}

// Opens `file` at the size GDI would use for `height`.
std::shared_ptr<FontFace> OpenFace(const std::string& file, int index, LONG height, bool bold, bool italic, bool monochrome) {
  auto font = std::make_shared<FontFace>();
  if (Library() == nullptr || FT_New_Face(Library(), file.c_str(), index, &font->face) != 0) {
    return nullptr;
  }
  FT_Face face = font->face;
  // Windows cell metrics: usWinAscent / usWinDescent, else the hhea values.
  double ascentUnits = face->ascender;
  double descentUnits = -face->descender;
  if (const auto* os2 = static_cast<const TT_OS2*>(FT_Get_Sfnt_Table(face, FT_SFNT_OS2)); os2 != nullptr && os2->usWinAscent != 0) {
    ascentUnits = os2->usWinAscent;
    descentUnits = os2->usWinDescent;
  }
  const double unitsPerEm = face->units_per_EM != 0 ? face->units_per_EM : 1000.0;
  double em;
  if (height < 0) {
    em = -height;
  } else if (height > 0) {
    em = height * unitsPerEm / std::max(ascentUnits + descentUnits, 1.0);
  } else {
    em = 12.0;
  }
  FT_UInt pixels = static_cast<FT_UInt>(std::max(1.0, std::round(em)));
  // The VDMX table, when the font has one, decides like in GDI: the largest
  // size whose hinted extent fits a cell height, and that size's extent as
  // the ascent and descent. Heights outside the table keep the formula.
  const std::vector<VdmxRow> vdmx = ReadVdmx(face);
  const VdmxRow* row = nullptr;
  if (height > 0) {
    // The first size of exactly that height, else the last one below it (the
    // smaller of two sizes with one extent, as Wine's load_VDMX picks).
    bool covered = false;
    for (const VdmxRow& candidate : vdmx) {
      const int extent = candidate.yMax - candidate.yMin;
      if (extent >= height) {
        covered = true;
        if (extent == height) {
          row = &candidate;
        }
        break;
      }
      row = &candidate;
    }
    if (!covered) {
      row = nullptr;  // taller than the table covers
    }
    if (row != nullptr) {
      pixels = row->ppem;
    }
  } else {
    for (const VdmxRow& candidate : vdmx) {
      if (candidate.ppem == pixels) {
        row = &candidate;
      }
    }
  }
  if (FT_IS_SCALABLE(face)) {
    FT_Set_Pixel_Sizes(face, 0, pixels);
  } else if (face->num_fixed_sizes > 0) {
    FT_Select_Size(face, 0);
  }
  if (row != nullptr) {
    font->ascent = row->yMax;
    font->descent = -row->yMin;
  } else {
    font->ascent = static_cast<int>(std::ceil(ascentUnits * pixels / unitsPerEm));
    font->descent = static_cast<int>(std::ceil(descentUnits * pixels / unitsPerEm));
  }
  font->syntheticBold = bold && (face->style_flags & FT_STYLE_FLAG_BOLD) == 0;
  font->syntheticItalic = italic && (face->style_flags & FT_STYLE_FLAG_ITALIC) == 0;
  font->monochrome = monochrome;
  return font;
}

// fontconfig match for a face name (may be empty) and language.
bool Match(const std::string& family, const char* language, bool bold, bool italic, std::string& file, int& index) {
  FcPattern* pattern = FcPatternCreate();
  if (!family.empty()) {
    FcPatternAddString(pattern, FC_FAMILY, reinterpret_cast<const FcChar8*>(family.c_str()));
  }
  FcPatternAddString(pattern, FC_LANG, reinterpret_cast<const FcChar8*>(language));
  FcPatternAddInteger(pattern, FC_WEIGHT, bold ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR);
  FcPatternAddInteger(pattern, FC_SLANT, italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
  FcConfigSubstitute(Config(), pattern, FcMatchPattern);
  FcDefaultSubstitute(pattern);
  FcResult result = FcResultNoMatch;
  FcPattern* matched = FcFontMatch(Config(), pattern, &result);
  FcPatternDestroy(pattern);
  if (matched == nullptr) {
    return false;
  }
  FcChar8* path = nullptr;
  bool found = FcPatternGetString(matched, FC_FILE, 0, &path) == FcResultMatch && path != nullptr;
  if (found) {
    file = reinterpret_cast<const char*>(path);
    index = 0;
    FcPatternGetInteger(matched, FC_INDEX, 0, &index);
  }
  FcPatternDestroy(matched);
  return found;
}

// RODECOMP_FONT_SCALE (0.5 to 2, default 1): every font is that much larger.
// The UI keeps its pixel layout, so text above about 1.2 can clip in fixed
// boxes. Meant for Retina screens, where 1x text is doubled at present.
double FontScale() {
  static const double value = [] {
    const char* setting = std::getenv("RODECOMP_FONT_SCALE");
    const double scale = setting != nullptr ? std::atof(setting) : 1.0;
    return scale >= 0.5 && scale <= 2.0 ? scale : 1.0;
  }();
  return value;
}

// RODECOMP_FONT_SMOOTH=1 draws anti-aliased glyphs where the client asks for
// NONANTIALIASED_QUALITY. Windows draws that text aliased, as does the default.
bool FontSmooth() {
  static const bool value = [] {
    const char* setting = std::getenv("RODECOMP_FONT_SMOOTH");
    return setting != nullptr && setting[0] == '1';
  }();
  return value;
}

LONG ScaledHeight(LONG height) {
  if (height == 0 || FontScale() == 1.0) {
    return height;
  }
  const LONG scaled = static_cast<LONG>(std::lround(static_cast<double>(height) * FontScale()));
  return scaled != 0 ? scaled : height;
}

std::shared_ptr<FontFace> Resolve(const LOGFONTA& font) {
  // One sized face per distinct request.
  using Key = std::tuple<std::string, LONG, bool, bool, BYTE, BYTE>;
  static std::map<Key, std::shared_ptr<FontFace>> cache;
  const bool bold = font.lfWeight >= 600;
  const bool italic = font.lfItalic != 0;
  const bool monochrome = font.lfQuality == NONANTIALIASED_QUALITY && !FontSmooth();
  const LONG height = ScaledHeight(font.lfHeight);
  const std::string family = AnsiToUtf8(std::string_view(font.lfFaceName, strnlen(font.lfFaceName, LF_FACESIZE)));
  const Key key{family, font.lfHeight, bold, italic, font.lfCharSet, font.lfQuality};
  const auto found = cache.find(key);
  if (found != cache.end()) {
    return found->second;
  }
  const char* language = Language(font.lfCharSet);
  std::string file;
  int index = 0;
  std::shared_ptr<FontFace> face;
  if (Match(family, language, bold, italic, file, index)) {
    face = OpenFace(file, index, height, bold, italic, monochrome);
  }
  if (face != nullptr) {
    PORT_LOG_DEBUG("Font '%s' height %ld charset %u quality %u -> %s (%s), %u px", family.c_str(),
                   static_cast<long>(font.lfHeight), font.lfCharSet, font.lfQuality, file.c_str(),
                   face->face->family_name != nullptr ? face->face->family_name : "?",
                   static_cast<unsigned>(face->face->size != nullptr ? face->face->size->metrics.y_ppem : 0));
    std::string fallbackFile;
    int fallbackIndex = 0;
    if (Match("", language, bold, italic, fallbackFile, fallbackIndex) && (fallbackFile != file || fallbackIndex != index)) {
      face->fallback = OpenFace(fallbackFile, fallbackIndex, height, bold, italic, monochrome);
    }
  } else {
    PORT_LOG_WARN("No font found for '%s' (%s): text is not drawn", family.c_str(), language);
  }
  cache.emplace(key, face);
  return face;
}

FontFace* FaceOf(DcObject* context) {
  static FontObject systemFont = [] {
    FontObject font;
    font.font.lfHeight = 12;
    font.font.lfCharSet = DEFAULT_CHARSET;
    return font;
  }();
  FontObject* font = context != nullptr && context->font != nullptr ? context->font : &systemFont;
  if (!font->face) {
    font->face = Resolve(font->font);
  }
  return font->face.get();
}

// Loads the glyph for `character`, from the face or its fallback. Leaves the
// result in the returned face's glyph slot (rendered when `render`).
FontFace* LoadGlyph(FontFace* font, wchar_t character, bool render) {
  if (font == nullptr) {
    return nullptr;
  }
  FontFace* use = font;
  FT_UInt glyph = FT_Get_Char_Index(font->face, static_cast<FT_ULong>(character));
  if (glyph == 0 && font->fallback != nullptr) {
    const FT_UInt other = FT_Get_Char_Index(font->fallback->face, static_cast<FT_ULong>(character));
    if (other != 0) {
      use = font->fallback.get();
      glyph = other;
    }
  }
  const FT_Int32 target = use->monochrome ? (FT_LOAD_TARGET_MONO | FT_LOAD_MONOCHROME) : FT_LOAD_TARGET_NORMAL;
  if (FT_Load_Glyph(use->face, glyph, FT_LOAD_DEFAULT | target) != 0) {
    return nullptr;
  }
  FT_GlyphSlot slot = use->face->glyph;
  if (use->syntheticItalic && slot->format == FT_GLYPH_FORMAT_OUTLINE) {
    FT_GlyphSlot_Oblique(slot);
  }
  if (use->syntheticBold) {
    FT_GlyphSlot_Embolden(slot);
  }
  if (render && slot->format != FT_GLYPH_FORMAT_BITMAP) {
    if (FT_Render_Glyph(slot, use->monochrome ? FT_RENDER_MODE_MONO : FT_RENDER_MODE_NORMAL) != 0) {
      return nullptr;
    }
  }
  return use;
}

int Advance(FontFace* font, wchar_t character) {
  FontFace* use = LoadGlyph(font, character, false);
  return use != nullptr ? static_cast<int>((use->face->glyph->advance.x + 32) >> 6) : 0;
}

int TextWidth(FontFace* font, const wchar_t* text, int length) {
  int width = 0;
  for (int index = 0; index < length; ++index) {
    width += Advance(font, text[index]);
  }
  return width;
}

void DrawText(DcObject* context, int x, int y, const wchar_t* text, int length) {
  if (context == nullptr || context->bitmap == nullptr || text == nullptr || length <= 0) {
    return;
  }
  FontFace* font = FaceOf(context);
  if (font == nullptr) {
    return;
  }
  BitmapObject& bitmap = *context->bitmap;
  const int width = TextWidth(font, text, length);
  const int height = font->ascent + font->descent;
  switch (context->align & 6) {
    case 2: x -= width; break;      // TA_RIGHT
    case 6: x -= width / 2; break;  // TA_CENTER
    default: break;                 // TA_LEFT
  }
  int baseline;
  switch (context->align & 24) {
    case 24: baseline = y; break;                 // TA_BASELINE
    case 8: baseline = y - font->descent; break;  // TA_BOTTOM
    default: baseline = y + font->ascent; break;  // TA_TOP
  }
  if (context->backgroundMode == OPAQUE) {
    for (int row = baseline - font->ascent; row < baseline - font->ascent + height; ++row) {
      for (int column = x; column < x + width; ++column) {
        PutPixel(bitmap, column, row, context->background);
      }
    }
  }
  int pen = x;
  for (int index = 0; index < length; ++index) {
    FontFace* use = LoadGlyph(font, text[index], true);
    if (use == nullptr) {
      continue;
    }
    const FT_GlyphSlot slot = use->face->glyph;
    const FT_Bitmap& glyph = slot->bitmap;
    const int left = pen + slot->bitmap_left;
    const int top = baseline - slot->bitmap_top;
    for (unsigned row = 0; row < glyph.rows; ++row) {
      const unsigned char* source = glyph.buffer + static_cast<std::ptrdiff_t>(row) * glyph.pitch;
      for (unsigned column = 0; column < glyph.width; ++column) {
        if (glyph.pixel_mode == FT_PIXEL_MODE_MONO) {
          if ((source[column >> 3] & (0x80 >> (column & 7))) != 0) {
            PutPixel(bitmap, left + static_cast<int>(column), top + static_cast<int>(row), context->text);
          }
        } else if (glyph.pixel_mode == FT_PIXEL_MODE_GRAY) {
          BlendPixel(bitmap, left + static_cast<int>(column), top + static_cast<int>(row), context->text, source[column]);
        }
      }
    }
    pen += static_cast<int>((slot->advance.x + 32) >> 6);
  }
}

// Every family name fontconfig knows (installed and added fonts), in the ANSI
// code page, each once.
std::vector<std::string> FamilyNames() {
  std::vector<std::string> names;
  FcPattern* pattern = FcPatternCreate();
  FcObjectSet* objects = FcObjectSetBuild(FC_FAMILY, nullptr);
  FcFontSet* fonts = FcFontList(Config(), pattern, objects);
  if (fonts != nullptr) {
    for (int font = 0; font < fonts->nfont; ++font) {
      FcChar8* family = nullptr;
      for (int index = 0; FcPatternGetString(fonts->fonts[font], FC_FAMILY, index, &family) == FcResultMatch; ++index) {
        const std::string name = Utf8ToAnsi(reinterpret_cast<const char*>(family));
        if (name.size() < LF_FACESIZE && std::find(names.begin(), names.end(), name) == names.end()) {
          names.push_back(name);
        }
      }
    }
    FcFontSetDestroy(fonts);
  }
  FcObjectSetDestroy(objects);
  FcPatternDestroy(pattern);
  return names;
}

}  // namespace

}  // namespace port::win32

using namespace port::win32;

extern "C" {

BOOL TextOutW(HDC dc, int x, int y, LPCWSTR text, int length) {
  std::lock_guard lock(g_textMutex);
  DrawText(Dc(dc), x, y, text, length);
  return TRUE;
}

BOOL TextOutA(HDC dc, int x, int y, LPCSTR text, int length) {
  const std::wstring wide = ToWide(CP_ACP, std::string_view(text != nullptr ? text : "", text != nullptr ? length : 0));
  return TextOutW(dc, x, y, wide.c_str(), static_cast<int>(wide.size()));
}

BOOL GetTextExtentPoint32W(HDC dc, LPCWSTR text, int length, LPSIZE size) {
  if (size == nullptr) {
    return FALSE;
  }
  std::lock_guard lock(g_textMutex);
  FontFace* font = FaceOf(Dc(dc));
  if (font == nullptr) {
    *size = SIZE{0, 0};
    return TRUE;
  }
  *size = SIZE{text != nullptr ? TextWidth(font, text, length) : 0, font->ascent + font->descent};
  return TRUE;
}

BOOL GetTextExtentPoint32A(HDC dc, LPCSTR text, int length, LPSIZE size) {
  const std::wstring wide = ToWide(CP_ACP, std::string_view(text != nullptr ? text : "", text != nullptr ? length : 0));
  return GetTextExtentPoint32W(dc, wide.c_str(), static_cast<int>(wide.size()), size);
}

BOOL GetCharABCWidthsW(HDC dc, UINT first, UINT last, LPABC widths) {
  if (widths == nullptr || last < first) {
    return FALSE;
  }
  std::lock_guard lock(g_textMutex);
  FontFace* font = FaceOf(Dc(dc));
  for (UINT character = first; character <= last; ++character) {
    ABC& abc = widths[character - first];
    abc = ABC{0, 0, 0};
    FontFace* use = LoadGlyph(font, static_cast<wchar_t>(character), false);
    if (use == nullptr) {
      continue;
    }
    // A: left bearing, B: ink width, C: what remains of the advance.
    const FT_Glyph_Metrics& metrics = use->face->glyph->metrics;
    const int advance = static_cast<int>((use->face->glyph->advance.x + 32) >> 6);
    abc.abcA = static_cast<int>(metrics.horiBearingX >> 6);
    abc.abcB = static_cast<UINT>(std::max<long>((metrics.width + 63) >> 6, 0));
    abc.abcC = advance - abc.abcA - static_cast<int>(abc.abcB);
  }
  return TRUE;
}

BOOL GetTextMetricsA(HDC dc, TEXTMETRICA* metrics) {
  if (metrics == nullptr) {
    return FALSE;
  }
  std::lock_guard lock(g_textMutex);
  std::memset(metrics, 0, sizeof(*metrics));
  FontFace* font = FaceOf(Dc(dc));
  if (font == nullptr) {
    return FALSE;
  }
  metrics->tmAscent = font->ascent;
  metrics->tmDescent = font->descent;
  metrics->tmHeight = font->ascent + font->descent;
  metrics->tmAveCharWidth = Advance(font, L'x');
  metrics->tmMaxCharWidth = std::max(Advance(font, L'W'), Advance(font, 0xAC00));
  metrics->tmWeight = font->syntheticBold || (font->face->style_flags & FT_STYLE_FLAG_BOLD) != 0 ? FW_BOLD : FW_NORMAL;
  metrics->tmFirstChar = 0x20;
  metrics->tmLastChar = 0xFF;
  metrics->tmDefaultChar = '?';
  metrics->tmBreakChar = ' ';
  return TRUE;
}

int EnumFontFamiliesExA(HDC, LPLOGFONTA request, FONTENUMPROCA procedure, LPARAM parameter, DWORD) {
  // Like GDI: an empty face name enumerates every family, a name only that
  // family; the procedure stops the enumeration by returning 0.
  if (request == nullptr || procedure == nullptr) {
    return 0;
  }
  std::lock_guard lock(g_textMutex);
  int result = 1;
  for (const std::string& family : FamilyNames()) {
    if (request->lfFaceName[0] != '\0' && strcasecmp(family.c_str(), request->lfFaceName) != 0) {
      continue;
    }
    ENUMLOGFONTEXA entry{};
    entry.elfLogFont = *request;
    std::strncpy(entry.elfLogFont.lfFaceName, family.c_str(), LF_FACESIZE - 1);
    std::strncpy(reinterpret_cast<char*>(entry.elfFullName), family.c_str(), sizeof(entry.elfFullName) - 1);
    TEXTMETRICA metrics{};
    metrics.tmCharSet = request->lfCharSet;
    result = procedure(&entry.elfLogFont, &metrics, 4 /* TRUETYPE_FONTTYPE */, parameter);
    if (result == 0) {
      break;
    }
  }
  return result;
}

int AddFontResourceExA(LPCSTR name, DWORD, PVOID) {
  if (name == nullptr) {
    return 0;
  }
  std::lock_guard lock(g_textMutex);
  const std::string path = HostPath(name);
  if (!FcConfigAppFontAddFile(Config(), reinterpret_cast<const FcChar8*>(path.c_str()))) {
    PORT_LOG_DEBUG("AddFontResourceExA(%s): not a font fontconfig can read", path.c_str());
    return 0;
  }
  return 1;
}

BOOL RemoveFontResourceExA(LPCSTR, DWORD, PVOID) {
  // Added fonts stay until the process ends (fontconfig has no per-file removal).
  return TRUE;
}

}  // extern "C"

// --- GDI+ (private font files) -------------------------------------------------------------

namespace Gdiplus {

Status GdiplusStartup(ULONG_PTR* token, const GdiplusStartupInput*, void*) {
  if (token != nullptr) {
    *token = 1;
  }
  return Ok;
}

void GdiplusShutdown(ULONG_PTR) {}

Status FontFamily::GetFamilyName(WCHAR name[LF_FACESIZE], LANGID) const {
  std::wcsncpy(name, name_, LF_FACESIZE - 1);
  name[LF_FACESIZE - 1] = L'\0';
  return Ok;
}

Status PrivateFontCollection::AddFontFile(const WCHAR* path) {
  if (path == nullptr) {
    return InvalidParameter;
  }
  std::lock_guard lock(g_textMutex);
  const std::string file = HostPath(WideToUtf8(path).c_str(), PathEncoding::Utf8);
  // The family name from the font itself, so the client creates the font by
  // that name (CreateFontA) and fontconfig finds the added file.
  FT_Face face = nullptr;
  if (Library() == nullptr || FT_New_Face(Library(), file.c_str(), 0, &face) != 0) {
    return GenericError;
  }
  const std::wstring family = Utf8ToWide(face->family_name != nullptr ? face->family_name : "");
  FT_Done_Face(face);
  FcConfigAppFontAddFile(Config(), reinterpret_cast<const FcChar8*>(file.c_str()));
  std::wcsncpy(family_, family.c_str(), LF_FACESIZE - 1);
  loaded_ = true;
  return Ok;
}

INT PrivateFontCollection::GetFamilyCount() const {
  return loaded_ ? 1 : 0;
}

Status PrivateFontCollection::GetFamilies(INT wanted, FontFamily* families, INT* found) const {
  if (found == nullptr) {
    return InvalidParameter;
  }
  *found = 0;
  if (loaded_ && wanted > 0 && families != nullptr) {
    std::wcsncpy(families[0].name_, family_, LF_FACESIZE - 1);
    *found = 1;
  }
  return Ok;
}

}  // namespace Gdiplus
