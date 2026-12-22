#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace terminal_activity {
// An AppleSMC key or type code, such as 'flt '.
constexpr uint32_t fourcc(char a, char b, char c, char d) {
  return (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(b) << 16) |
         (static_cast<uint32_t>(c) << 8) | static_cast<uint32_t>(d);
}
struct Temperatures {
  std::optional<double> cpu_c, gpu_c;
};
// Returns a mean of readable core/die sensors (AppleSMC on macOS, hwmon on Linux).
// Missing sensors stay unavailable.
Temperatures read_temperatures();
// SMC flt and sp78 decoders are exposed separately for deterministic tests.
std::optional<double> decode_temperature(uint32_t type, const uint8_t* bytes, uint32_t size);
std::optional<double> mean_temperatures(const std::vector<double>& values, bool reject_sentinel);
}
