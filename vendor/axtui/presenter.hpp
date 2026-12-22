// Shows a canvas with the kitty graphics protocol, sending only the parts that changed.
#pragma once
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

#include "axtui/canvas.hpp"
#include "axtui/terminal.hpp"

namespace axtui {

class Presenter {
 public:
  explicit Presenter(Terminal& t);
  ~Presenter();
  Presenter(const Presenter&) = delete;
  Presenter& operator=(const Presenter&) = delete;

  void reset();  // after a resize: send everything again
  // The caret's position lets input methods open their window next to it.
  bool present(const Canvas& c, float caret_x, float caret_y);

  // False once the terminal has refused a picture placed this way.
  bool can_place_sprites() const { return can_place_; }

  struct Stats { size_t tiles = 0, bytes = 0, sprites = 0; };
  const Stats& last() const { return stats_; }

 private:
  // An image covering whole cells. Each update uses the tile's other id and then deletes
  // the old image, so there is never a gap on screen.
  struct Tile { int x, y, w, h; bool second = false, shown = false; };
  void build(const Canvas& c);
  bool changed(const Canvas& c, const Tile& t) const;
  // Can run on any thread: it changes nothing in the presenter.
  void send(std::string& out, const std::string& pixels, const Tile& t, uint32_t id, uint64_t serial) const;

  // Sprites are sent once, and then each change only names the picture and where it goes.
  void place_sprites(std::string& out, const Canvas& c);
  std::string encode(const std::string& pixels, const std::string& head) const;
  struct Loaded { uint32_t image; int frame; };  // the last frame that showed it
  struct Shown { uint32_t sprite, image, placement; int frame; };
  std::unordered_map<uint32_t, Loaded> loaded_;  // by sprite id
  std::unordered_map<uint64_t, Shown> placed_;   // by position
  std::vector<uint32_t> free_images_;            // ids the terminal has deleted, to use again
  uint32_t next_image_ = 0, next_placement_ = 0;
  bool can_place_ = true;

  Terminal& term_;
  uint32_t base_;
  uint64_t serial_ = 0;
  int frames_ = 0;
  std::vector<Tile> tiles_;
  std::vector<uint8_t> shown_;
  int w_ = 0, h_ = 0;
  // The terminal deletes each object after reading it. These are only for cleaning up
  // after a terminal that quit first.
  std::deque<std::string> names_;
  Stats stats_;
};

}  // namespace axtui
