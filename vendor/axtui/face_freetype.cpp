#include <cmath>
#include <optional>
#include <unordered_map>

#include "axtui/face.hpp"
#include "axtui/typeface_freetype.hpp"

namespace axtui {

struct Face::Impl {
  std::unique_ptr<Typeface> font;
  float px = 16;
  FaceStyle style;
  struct Word {
    float advance = 0;
    std::optional<Glyph> glyph;  // drawn when first needed
  };
  std::unordered_map<std::string, Word> words;
  float space_w = -1;

  Word& word(std::string_view s) {
    std::string key(s);
    auto it = words.find(key);
    if (it != words.end()) return it->second;
    if (words.size() > 30000) words.clear();  // keeps memory bounded with very long texts
    Word w;
    w.advance = font->measure(s);
    return words.emplace(std::move(key), std::move(w)).first->second;
  }

  Glyph render(std::string_view s, float advance) {
    // Italics and swashes reach past the advance, so leave room on both sides.
    const int pad = static_cast<int>(std::ceil(px * 0.35f)) + 2;
    const int w = static_cast<int>(std::ceil(advance)) + pad * 2;
    const int top = static_cast<int>(std::ceil(font->ascent())) + pad;  // the baseline, down from the top
    const int h = top + static_cast<int>(std::ceil(font->descent())) + pad;
    Glyph out = font->render(s, w, h, static_cast<float>(pad), top);
    out.left = -pad;
    out.top = top;
    return out;
  }
};

Face::Face(const std::vector<std::string>& families, float px, FaceStyle style) : p_(new Impl) {
  p_->px = std::max(4.f, px);
  p_->style = style;
  p_->font = std::make_unique<Typeface>(families, TypefaceStyle{.bold = style.bold, .italic = style.italic}, p_->px);
}

Face::~Face() = default;

float Face::measure(std::string_view s) { return s.empty() ? 0 : p_->word(s).advance; }

float Face::draw(Canvas& c, std::string_view s, float x, float baseline, Color color) {
  if (s.empty()) return 0;
  Impl::Word& w = p_->word(s);
  if (s == " ") return w.advance;
  const Rect box{x - p_->px, baseline - p_->font->ascent() - p_->px, w.advance + p_->px * 2,
                 p_->font->ascent() + p_->font->descent() + p_->px * 2};
  if (c.clipped_out(box)) return w.advance;
  if (!w.glyph) w.glyph = p_->render(s, w.advance);
  c.glyph(*w.glyph, static_cast<int>(std::lround(x)), static_cast<int>(std::lround(baseline)), color);
  return w.advance;
}

float Face::px() const { return p_->px; }
float Face::ascent() const { return p_->font->ascent(); }
float Face::descent() const { return p_->font->descent(); }
float Face::cap_height() const { return p_->font->cap_height(); }
float Face::x_height() const { return p_->font->x_height(); }
float Face::space() {
  if (p_->space_w < 0) p_->space_w = measure(" ");
  return p_->space_w;
}
FaceStyle Face::style() const { return p_->style; }
std::string Face::name() const { return p_->font->name(); }

}  // namespace axtui
