#include "temperature.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace terminal_activity {
namespace {
namespace fs = std::filesystem;

// hwmon drivers that report CPU and GPU die sensors.
constexpr std::array<std::string_view, 4> cpu_chips = {"coretemp", "k10temp", "zenpower", "cpu_thermal"};
constexpr std::array<std::string_view, 3> gpu_chips = {"amdgpu", "nouveau", "radeon"};

template <size_t N>
bool listed(const std::array<std::string_view, N>& chips, const std::string& name) {
  return std::find(chips.begin(), chips.end(), name) != chips.end();
}

struct Sensors {
  std::vector<fs::path> cpu, gpu;  // temp*_input files, in millidegrees Celsius
};

Sensors find_sensors() {
  Sensors s;
  std::error_code ec;
  for (const auto& chip : fs::directory_iterator("/sys/class/hwmon", ec)) {
    std::string name;
    std::ifstream(chip.path() / "name") >> name;
    std::vector<fs::path>* into = listed(cpu_chips, name) ? &s.cpu : listed(gpu_chips, name) ? &s.gpu : nullptr;
    if (!into) continue;
    for (const auto& file : fs::directory_iterator(chip.path(), ec)) {
      const std::string f = file.path().filename();
      if (f.starts_with("temp") && f.ends_with("_input")) into->push_back(file.path());
    }
  }
  return s;
}

std::optional<double> mean_of(const std::vector<fs::path>& files) {
  std::vector<double> values;
  for (const fs::path& f : files) {
    long milli = 0;
    if (std::ifstream(f) >> milli) values.push_back(static_cast<double>(milli) / 1000.0);
  }
  return mean_temperatures(values, false);
}
}  // namespace

Temperatures read_temperatures() {
  static const Sensors sensors = find_sensors();
  return {mean_of(sensors.cpu), mean_of(sensors.gpu)};
}
}  // namespace terminal_activity
