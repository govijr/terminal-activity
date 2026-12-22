#include "temperature.hpp"
#include <cmath>
#include <cstring>

namespace terminal_activity {
std::optional<double> decode_temperature(uint32_t type, const uint8_t* bytes, uint32_t size) {
  if (!bytes) return {};
  if (type == fourcc('f','l','t',' ') && size == 4) {
    float f; std::memcpy(&f, bytes, sizeof f);
    if (std::isfinite(f)) return static_cast<double>(f);
  } else if (type == fourcc('s','p','7','8') && size == 2) {
    const uint16_t bits = (static_cast<uint16_t>(bytes[0]) << 8) | bytes[1];
    return static_cast<double>(static_cast<int16_t>(bits)) / 256.0;
  }
  return {};
}
std::optional<double> mean_temperatures(const std::vector<double>& values, bool reject_sentinel) {
  double sum = 0; size_t count = 0;
  for (double value : values) {
    if (!std::isfinite(value) || value < 15 || value > 120 || (reject_sentinel && std::fabs(value - 40) < 0.0001)) continue;
    sum += value; ++count;
  }
  return count ? std::optional<double>(sum / count) : std::nullopt;
}
}
