// The playful view: a wall of chips, lit into a shape that moves, the way the video's tiles do.
// The wall is seeded from this Mac (its chip, memory and boot time), and every live reading moves
// it: each core lights its own band, memory sets the colours, network sets the cyan and the
// arrows, cycles set the speed, IPC sets the detail, page-ins and disk set how often chips change,
// and the process names and ports become the labels.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "axtui/ui.hpp"
#include "model.hpp"

namespace terminal_activity {

struct WallState {
  int focus = 0;  // all, CPU, memory, network
  bool legend = true;
  bool seeded = false;
  bool settled = false;   // the first reading is shown at once; later ones ease in
  uint64_t seed = 0;
  double change_clock = 0;  // decides when chips change; runs faster with page-ins and disk use, stops while paused
  double scan = 0;        // where the sweeping line is, from 0 to 1 across the wall
  double phase = 0;       // where the shape is; runs faster when the CPU has more cycles to spend
  double last_at = -1;    // the reading the labels were made from

  // Eased towards the latest reading, each from 0 to 1
  double cpu = 0, cycles = 0, detail = 0, churn = 0, load = 0;
  std::vector<double> cores;
  double weights[6] = {};  // coral, cyan, cream, maroon, salmon, dim
  std::vector<std::string> labels;
  std::vector<int> label_cols;  // the columns each label takes, made with the labels
};

// The seed for this Mac: the same on every run until it reboots.
uint64_t machine_seed(const Rates& r);

// The labels the chips show, made from one reading.
std::vector<std::string> wall_labels(const Rates& r);

// Draws one frame, and moves on by the time since the last one. Stops moving while paused.
axtui::Node wall(axtui::Ui& ui, const Rates& r, WallState& st, bool paused);

// Starts again from a new seed, drawn from what is running now.
void reroll(WallState& st, const Rates& r);

}  // namespace terminal_activity
