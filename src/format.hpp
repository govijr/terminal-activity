// Numbers as people read them: 1.2 GB, 4.2G, 37%, 3d 4h.
#pragma once
#include <cstdint>
#include <string>

namespace terminal_activity {

// A printf with one number, such as "%.1f".
std::string printf_text(const char* format, double value);

// Bytes. Memory is counted in 1024s, as macOS shows it; network traffic in 1000s.
std::string size_text(double bytes, double base = 1000);

// Big counts, such as cycles: 4.2G
std::string count_text(double n);

// A fraction, as a percentage: 0.37 is 37%
std::string percent_text(double fraction);

// Seconds, as the time since boot: 3d 4h, 4h 12m or 12m
std::string uptime_text(uint64_t seconds);

}  // namespace terminal_activity
