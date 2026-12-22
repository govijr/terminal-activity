// One font at one size, drawn with FreeType and found with fontconfig. Characters it lacks
// come from whichever installed font has them. Font and Face are built on it on Linux.
#pragma once
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "axtui/canvas.hpp"

namespace axtui {

struct TypefaceStyle {
  bool bold = false, italic = false, monospace = false;
};

class Typeface {
 public:
  // `families` are tried in order; fontconfig's monospace or serif is used if none is installed.
  Typeface(const std::vector<std::string>& families, TypefaceStyle style, float px);
  ~Typeface();
  Typeface(const Typeface&) = delete;
  Typeface& operator=(const Typeface&) = delete;

  float measure(std::string_view s);  // the advance, in pixels, with kerning
  // Coverage of `s` in a w x h box, its pen starting at `x` on a baseline `baseline` px down,
  // drawn `scale` times its size. `left` and `top` are left for the caller.
  Glyph render(std::string_view s, int w, int h, float x, int baseline, float scale = 1);

  float ascent() const;
  float descent() const;
  float cap_height() const;
  float x_height() const;
  std::string name() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> p_;
};

}  // namespace axtui
