#include <cmath>
#include <map>
#include <unordered_map>

#include "axtui/font.hpp"
#include "axtui/text.hpp"
#include "axtui/typeface_freetype.hpp"

namespace axtui {

struct Font::Impl {
  std::unique_ptr<Typeface> regular, bold;
  float advance = 8, size = 13;
  float spacing = 1.65f;
  std::string asked;  // the name it was opened with
  std::unordered_map<std::string, Glyph> cache;
  std::map<int, std::unique_ptr<Font>> sizes;

  Glyph render(std::string_view cluster, int cols, bool want_bold) {
    Typeface& face = want_bold ? *bold : *regular;
    const double natural = face.measure(cluster);
    const double room = cols * advance;
    // A fallback font can be wider than its columns: shrink it. Otherwise centre it.
    const double scale = natural > room + 0.5 ? room / natural : 1;
    const double shift = (room - natural * scale) / 2;
    const int pad = 2;
    const int w = static_cast<int>(std::ceil(room)) + pad * 2;
    const int top = static_cast<int>(std::ceil(regular->ascent())) + pad;  // the baseline, down from the top
    const int h = top + static_cast<int>(std::ceil(regular->descent())) + pad;
    Glyph out = face.render(cluster, w, h, static_cast<float>(pad + shift), top, static_cast<float>(scale));
    out.left = -pad;
    out.top = top;
    return out;
  }
};

Font::Font(const std::string& name, float advance, float spacing) : p_(new Impl) {
  p_->asked = name;
  p_->spacing = spacing;
  p_->advance = std::max(4.f, std::round(advance));
  const std::vector<std::string> families = name.empty() ? std::vector<std::string>{} : std::vector<std::string>{name};
  p_->size = p_->advance / Typeface(families, {.monospace = true}, 100).measure("M") * 100;
  p_->regular = std::make_unique<Typeface>(families, TypefaceStyle{.monospace = true}, p_->size);
  p_->bold = std::make_unique<Typeface>(families, TypefaceStyle{.bold = true, .monospace = true}, p_->size);
}

Font::~Font() = default;

Font& Font::scaled(float scale) {
  const int advance = static_cast<int>(std::clamp(std::round(p_->advance * scale), 4.f, 400.f));
  if (!(scale > 0) || advance == static_cast<int>(p_->advance)) return *this;
  auto& f = p_->sizes[advance];
  // Large text needs less space between its lines.
  if (!f) f = std::make_unique<Font>(p_->asked, static_cast<float>(advance), advance > p_->advance * 1.3f ? 1.3f : p_->spacing);
  return *f;
}

float Font::advance() const { return p_->advance; }
float Font::size() const { return p_->size; }
float Font::line_height() const { return std::round(p_->size * p_->spacing); }
std::string Font::name() const { return p_->regular->name(); }

const Glyph& Font::glyph(std::string_view cluster, int cols, bool bold) {
  std::string key(cluster);
  key.push_back(bold ? 'b' : 'r');
  auto it = p_->cache.find(key);
  if (it != p_->cache.end()) return it->second;
  if (p_->cache.size() > 4096) p_->cache.clear();  // keeps memory small with unusual text
  return p_->cache.emplace(std::move(key), p_->render(cluster, cols, bold)).first->second;
}

float Font::draw(Canvas& c, std::string_view s, float x, float y, Color color, bool bold) {
  const float start = x;
  const float text_h = p_->regular->ascent() + p_->regular->descent();
  const int baseline = static_cast<int>(std::lround(y + (line_height() - text_h) / 2 + p_->regular->ascent()));
  for (size_t i = 0; i < s.size();) {
    Cluster cl = next_cluster(s, i);
    const float w = cl.cols * p_->advance;
    if (cl.bytes != " " && !c.clipped_out({x - 2, y, w + 4, line_height()}))
      c.glyph(glyph(cl.bytes, cl.cols, bold), static_cast<int>(std::lround(x)), baseline, color);
    x += w;
  }
  return x - start;
}

}  // namespace axtui
