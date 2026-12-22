#include <png.h>

#include <algorithm>
#include <cmath>

#include "axtui/image.hpp"

namespace axtui {

// Linux reads PNG only, through libpng.
Bitmap load_image(const std::string& path, int max_side) {
  Bitmap out;
  max_side = std::clamp(max_side, 1, 8192);
  png_image img{};
  img.version = PNG_IMAGE_VERSION;
  if (!png_image_begin_read_from_file(&img, path.c_str())) return out;
  if (img.width == 0 || img.height == 0 || img.width > 16384 || img.height > 16384) {
    png_image_free(&img);
    return out;
  }
  img.format = PNG_FORMAT_RGBA;
  Bitmap full;
  full.w = static_cast<int>(img.width);
  full.h = static_cast<int>(img.height);
  full.rgba.resize(PNG_IMAGE_SIZE(img));
  if (!png_image_finish_read(&img, nullptr, full.rgba.data(), 0, nullptr)) return out;
  const double k = std::min(1.0, static_cast<double>(max_side) / std::max(full.w, full.h));
  if (k >= 1) return full;
  return resized(full, std::max(1, static_cast<int>(std::lround(full.w * k))), std::max(1, static_cast<int>(std::lround(full.h * k))));
}

}  // namespace axtui
