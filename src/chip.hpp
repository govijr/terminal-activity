// A chip: a rounded tile with a short label, the unit of the video's look.
#pragma once
#include <string>

#include "axtui/canvas.hpp"
#include "axtui/node.hpp"

namespace terminal_activity {

struct Chip {
  std::string label;
  axtui::Color fill, ink;
};

// Draws the chip into `r`, with its label in the middle, cut to fit.
void draw_chip(axtui::Paint& p, axtui::Rect r, const Chip& c, float radius);

// `s` cut to at most `cols` columns, keeping whole characters.
std::string fit_label(const std::string& s, int cols);

}  // namespace terminal_activity
