#include "axtui/typeface_freetype.hpp"

#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H

#include <cmath>
#include <optional>
#include <stdexcept>
#include <strings.h>
#include <unordered_map>

#include "axtui/text.hpp"

namespace axtui {

namespace {

FT_Library library() {
  static FT_Library lib = [] {
    FT_Library l = nullptr;
    if (FT_Init_FreeType(&l) != 0) throw std::runtime_error("FreeType failed to start");
    if (!FcInit()) throw std::runtime_error("fontconfig failed to start");
    return l;
  }();
  return lib;
}

struct FontFile {
  std::string path;
  int index = 0;
};

bool has_name(FcPattern* font, const char* object, const std::string& want) {
  FcChar8* have = nullptr;
  for (int i = 0; FcPatternGetString(font, object, i, &have) == FcResultMatch; ++i)
    if (strcasecmp(reinterpret_cast<const char*>(have), want.c_str()) == 0) return true;
  return false;
}

// fontconfig always answers with something, so a named family only counts when it is what came back.
std::optional<FontFile> find(TypefaceStyle style, const std::string& family, const FcCharSet* needs = nullptr) {
  FcPattern* want = FcPatternCreate();
  FcPatternAddString(want, FC_FAMILY, reinterpret_cast<const FcChar8*>(family.c_str()));
  FcPatternAddInteger(want, FC_WEIGHT, style.bold ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR);
  FcPatternAddInteger(want, FC_SLANT, style.italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
  FcPatternAddBool(want, FC_COLOR, FcFalse);  // colour bitmaps don't scale to a cell
  if (needs) FcPatternAddCharSet(want, FC_CHARSET, needs);
  FcConfigSubstitute(nullptr, want, FcMatchPattern);
  FcDefaultSubstitute(want);
  FcResult result;
  FcPattern* got = FcFontMatch(nullptr, want, &result);
  FcPatternDestroy(want);
  if (!got) return {};
  std::optional<FontFile> out;
  FcChar8* path = nullptr;
  const bool generic = family == "monospace" || family == "serif" || family == "sans-serif";
  const bool named = generic || needs || has_name(got, FC_FAMILY, family) || has_name(got, FC_FULLNAME, family) ||
                     has_name(got, FC_POSTSCRIPT_NAME, family);
  if (named && FcPatternGetString(got, FC_FILE, 0, &path) == FcResultMatch) {
    int index = 0;
    FcPatternGetInteger(got, FC_INDEX, 0, &index);
    out = FontFile{reinterpret_cast<const char*>(path), index};
  }
  FcPatternDestroy(got);
  return out;
}

FT_Face open(const FontFile& file) {
  FT_Face face = nullptr;
  return FT_New_Face(library(), file.path.c_str(), file.index, &face) == 0 ? face : nullptr;
}

constexpr float from26_6(FT_Pos v) { return static_cast<float>(v) / 64.f; }
constexpr int32_t load_flags = FT_LOAD_TARGET_LIGHT;

}  // namespace

struct Typeface::Impl {
  TypefaceStyle style;
  float px = 16;
  FT_Face main = nullptr;
  std::unordered_map<std::string, FT_Face> fallbacks;  // by file path
  std::unordered_map<char32_t, FT_Face> chosen;        // the face each missing character came from

  ~Impl() {
    for (auto& [path, face] : fallbacks) FT_Done_Face(face);
    if (main) FT_Done_Face(main);
  }

  void size(FT_Face face) const { FT_Set_Char_Size(face, 0, static_cast<FT_F26Dot6>(std::lround(px * 64)), 72, 72); }

  FT_Face fallback_for(char32_t c) {
    if (auto it = chosen.find(c); it != chosen.end()) return it->second;
    FcCharSet* needs = FcCharSetCreate();
    FcCharSetAddChar(needs, c);
    const auto file = find({style.bold, style.italic, false}, style.monospace ? "monospace" : "serif", needs);
    FcCharSetDestroy(needs);
    FT_Face face = main;
    if (file) {
      auto& f = fallbacks[file->path];
      if (!f && (f = open(*file))) size(f);
      if (f && FT_Get_Char_Index(f, c)) face = f;
    }
    return chosen[c] = face;
  }

  // The face that has `c`, and its glyph. A character no font has is drawn as the missing-glyph box.
  std::pair<FT_Face, FT_UInt> glyph(char32_t c) {
    if (FT_UInt i = FT_Get_Char_Index(main, c)) return {main, i};
    FT_Face f = fallback_for(c);
    return {f, FT_Get_Char_Index(f, c)};
  }

  // Calls `each(face, glyph, pen_x)` per character and returns the advance.
  template <class Each>
  float lay_out(std::string_view s, float scale, Each&& each) {
    float pen = 0;
    FT_Face last_face = nullptr;
    FT_UInt last = 0;
    for (size_t i = 0; i < s.size();) {
      const auto [face, g] = glyph(decode(s, i));
      if (face == last_face && last && FT_HAS_KERNING(face)) {
        FT_Vector k{};
        FT_Get_Kerning(face, last, g, FT_KERNING_UNFITTED, &k);
        pen += from26_6(k.x) * scale;
      }
      if (FT_Load_Glyph(face, g, load_flags) != 0) continue;
      each(face, g, pen);
      pen += static_cast<float>(face->glyph->linearHoriAdvance) / 65536.f * scale;
      last_face = face;
      last = g;
    }
    return pen;
  }

  float metric_height(char32_t c) {
    const auto [face, g] = glyph(c);
    return g && FT_Load_Glyph(face, g, load_flags) == 0 ? from26_6(face->glyph->metrics.horiBearingY) : 0;
  }
};

Typeface::Typeface(const std::vector<std::string>& families, TypefaceStyle style, float px) : p_(new Impl) {
  p_->style = style;
  p_->px = std::max(1.f, px);
  for (const std::string& family : families)
    if (auto file = find(style, family); file && (p_->main = open(*file))) break;
  if (!p_->main)
    if (auto file = find(style, style.monospace ? "monospace" : "serif")) p_->main = open(*file);
  if (!p_->main) throw std::runtime_error("fontconfig found no usable font");
  p_->size(p_->main);
}

Typeface::~Typeface() = default;

float Typeface::measure(std::string_view s) {
  return p_->lay_out(s, 1, [](FT_Face, FT_UInt, float) {});
}

Glyph Typeface::render(std::string_view s, int w, int h, float x, int baseline, float scale) {
  Glyph out;
  out.w = w;
  out.h = h;
  out.data.assign(static_cast<size_t>(w) * h, 0);
  p_->lay_out(s, scale, [&](FT_Face face, FT_UInt g, float pen) {
    const float at = x + pen;
    FT_Matrix m{static_cast<FT_Fixed>(scale * 65536), 0, 0, static_cast<FT_Fixed>(scale * 65536)};
    FT_Vector shift{static_cast<FT_Pos>(std::lround((at - std::floor(at)) * 64)), 0};
    FT_Set_Transform(face, &m, &shift);
    const bool drawn = FT_Load_Glyph(face, g, load_flags | FT_LOAD_RENDER) == 0;
    FT_Set_Transform(face, nullptr, nullptr);
    if (!drawn) return;
    const FT_GlyphSlot slot = face->glyph;
    const FT_Bitmap& bm = slot->bitmap;
    const int ox = static_cast<int>(std::floor(at)) + slot->bitmap_left, oy = baseline - slot->bitmap_top;
    for (int row = 0; row < static_cast<int>(bm.rows); ++row) {
      const int y = oy + row;
      if (y < 0 || y >= h) continue;
      const unsigned char* src = bm.buffer + row * bm.pitch;
      for (int col = 0; col < static_cast<int>(bm.width); ++col) {
        const int px = ox + col;
        if (px < 0 || px >= w) continue;
        const uint8_t v = bm.pixel_mode == FT_PIXEL_MODE_MONO ? ((src[col >> 3] >> (7 - (col & 7))) & 1) * 255 : src[col];
        uint8_t& dst = out.data[static_cast<size_t>(y) * w + px];
        dst = std::max(dst, v);
      }
    }
  });
  return out;
}

float Typeface::ascent() const { return from26_6(p_->main->size->metrics.ascender); }
float Typeface::descent() const { return -from26_6(p_->main->size->metrics.descender); }

float Typeface::cap_height() const {
  const auto* os2 = static_cast<const TT_OS2*>(FT_Get_Sfnt_Table(p_->main, FT_SFNT_OS2));
  if (os2 && os2->version >= 2 && os2->sCapHeight > 0) return os2->sCapHeight * p_->px / p_->main->units_per_EM;
  return p_->metric_height('H');
}

float Typeface::x_height() const {
  const auto* os2 = static_cast<const TT_OS2*>(FT_Get_Sfnt_Table(p_->main, FT_SFNT_OS2));
  if (os2 && os2->version >= 2 && os2->sxHeight > 0) return os2->sxHeight * p_->px / p_->main->units_per_EM;
  return p_->metric_height('x');
}

std::string Typeface::name() const {
  std::string n = p_->main->family_name ? p_->main->family_name : "";
  if (p_->main->style_name) n += std::string(" ") + p_->main->style_name;
  return n;
}

}  // namespace axtui
