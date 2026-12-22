#include "axtui/presenter.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <zlib.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <thread>

#include "axtui/log.hpp"
#include "axtui/text.hpp"

namespace axtui {

namespace {
// About the size of a chip on the wall. A tile is sent whole when any of it changes, so bigger tiles send
// mostly unchanged pixels, and a terminal on another machine falls further behind with every frame.
constexpr int kTileCols = 12, kTileRows = 2;

bool to_shared_memory(const std::string& name, const std::string& bytes) {
  int fd = shm_open(name.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600);
  if (fd < 0) return false;
  bool ok = ftruncate(fd, static_cast<off_t>(bytes.size())) == 0;
  void* p = ok ? mmap(nullptr, bytes.size(), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
  ok = p != MAP_FAILED;
  if (ok) {
    std::memcpy(p, bytes.data(), bytes.size());
    munmap(p, bytes.size());
  }
  ::close(fd);
  if (!ok) shm_unlink(name.c_str());
  return ok;
}
}  // namespace

Presenter::Presenter(Terminal& t) : term_(t), base_((static_cast<uint32_t>(getpid()) & 0x7FFF) << 16) {}

Presenter::~Presenter() {
  for (const std::string& n : names_) shm_unlink(n.c_str());
}

void Presenter::reset() {
  std::string out;
  for (size_t i = 0; i < tiles_.size(); ++i)
    for (int k = 0; k < 2; ++k)
      if (tiles_[i].shown) out += "\x1b_Ga=d,d=I,q=2,i=" + std::to_string(base_ + i * 2 + k + 1) + "\x1b\\";
  for (const auto& [sprite, l] : loaded_) out += "\x1b_Ga=d,d=I,q=2,i=" + std::to_string(l.image) + "\x1b\\";
  loaded_.clear();
  free_images_.clear();
  next_image_ = 0;
  placed_.clear();
  out += "\x1b[2J";
  term_.write(out);
  tiles_.clear();
  shown_.clear();
}

void Presenter::build(const Canvas& c) {
  w_ = c.width();
  h_ = c.height();
  tiles_.clear();
  const int tw = kTileCols * term_.size().cell_w, th = kTileRows * term_.size().cell_h;
  for (int y = 0; y < h_; y += th)
    for (int x = 0; x < w_; x += tw) tiles_.push_back({x, y, std::min(tw, w_ - x), std::min(th, h_ - y)});
}

bool Presenter::changed(const Canvas& c, const Tile& t) const {
  if (!t.shown) return true;
  for (int y = t.y; y < t.y + t.h; ++y) {
    const size_t at = (static_cast<size_t>(y) * w_ + t.x) * 4;
    if (std::memcmp(c.data() + at, shown_.data() + at, static_cast<size_t>(t.w) * 4) != 0) return true;
  }
  return false;
}

void Presenter::send(std::string& out, const std::string& pixels, const Tile& t, uint32_t id, uint64_t serial) const {
  // C=1 keeps the cursor still, and q=1 asks only for errors.
  const std::string head = "\x1b[" + std::to_string(t.y / term_.size().cell_h + 1) + ";" +
                           std::to_string(t.x / term_.size().cell_w + 1) + "H\x1b_Ga=T,q=1,C=1,f=24,i=" + std::to_string(id) +
                           ",p=1,s=" + std::to_string(t.w) + ",v=" + std::to_string(t.h);
  if (term_.shared_memory()) {
    const std::string name = "/axtui-" + std::to_string(getpid()) + "-" + std::to_string(serial);
    if (to_shared_memory(name, pixels)) {
      out += head + ",t=s;" + base64(name) + "\x1b\\";
      return;
    }
  }
  out += encode(pixels, head);
}

// A picture sent through the terminal's input, compressed, in the pieces the protocol asks for.
std::string Presenter::encode(const std::string& pixels, const std::string& head) const {
  std::string out;
  uLongf n = compressBound(pixels.size());
  std::string packed(n, '\0');
  compress2(reinterpret_cast<Bytef*>(packed.data()), &n, reinterpret_cast<const Bytef*>(pixels.data()), pixels.size(), 1);
  packed.resize(n);
  const std::string data = base64(packed);
  for (size_t i = 0; i < data.size(); i += 4096) {
    const bool more = i + 4096 < data.size();
    out += i == 0 ? head + ",t=d,o=z,m=" : std::string("\x1b_Gq=1,m=");
    out += more ? "1;" : "0;";
    out.append(data, i, 4096);
    out += "\x1b\\";
  }
  return out;
}

void Presenter::place_sprites(std::string& out, const Canvas& c) {
  constexpr uint32_t kFirstImage = 0x8000;  // tiles use the ids below
  const int cw = term_.size().cell_w, ch = term_.size().cell_h;
  std::string gone;
  for (const Canvas::Placed& p : c.placed()) {
    const Sprite& s = *p.sprite;
    auto [l, fresh] = loaded_.try_emplace(s.id, Loaded{0, frames_});
    if (fresh) {
      if (free_images_.empty()) free_images_.push_back(base_ + kFirstImage + next_image_++);
      l->second.image = free_images_.back();
      free_images_.pop_back();
      std::string pixels(static_cast<size_t>(s.w) * s.h * 3, '\0');
      for (size_t i = 0, n = static_cast<size_t>(s.w) * s.h; i < n; ++i) std::memcpy(pixels.data() + i * 3, s.rgba.data() + i * 4, 3);
      out += encode(pixels, "\x1b_Ga=t,q=1,f=24,i=" + std::to_string(l->second.image) + ",s=" + std::to_string(s.w) + ",v=" + std::to_string(s.h));
    }
    l->second.frame = frames_;
    auto [at, added] = placed_.try_emplace(static_cast<uint64_t>(p.y) << 32 | static_cast<uint32_t>(p.x), Shown{});
    Shown& shown = at->second;
    if (added || shown.sprite != s.id) {
      if (!added) gone += "\x1b_Ga=d,d=i,q=2,i=" + std::to_string(shown.image) + ",p=" + std::to_string(shown.placement) + "\x1b\\";
      shown = {s.id, l->second.image, ++next_placement_, frames_};
      out += "\x1b[" + std::to_string(p.y / ch + 1) + ";" + std::to_string(p.x / cw + 1) + "H\x1b_Ga=p,q=1,C=1,z=1,i=" + std::to_string(shown.image) +
             ",p=" + std::to_string(shown.placement) + ",X=" + std::to_string(p.x % cw) + ",Y=" + std::to_string(p.y % ch) + "\x1b\\";
      ++stats_.sprites;
    }
    shown.frame = frames_;
  }
  out += gone;  // after the new ones are in place, so there's never a gap on screen
  std::erase_if(placed_, [&](const auto& entry) {
    const Shown& s = entry.second;
    if (s.frame == frames_) return false;
    out += "\x1b_Ga=d,d=i,q=2,i=" + std::to_string(s.image) + ",p=" + std::to_string(s.placement) + "\x1b\\";
    return true;
  });
  std::erase_if(loaded_, [&](const auto& entry) {
    // Pictures nothing shows are deleted at once: older versions of kitty free them all whenever any image is deleted.
    if (entry.second.frame == frames_) return false;
    free_images_.push_back(entry.second.image);
    out += "\x1b_Ga=d,d=I,q=2,i=" + std::to_string(entry.second.image) + "\x1b\\";
    return true;
  });
}

bool Presenter::present(const Canvas& c, float caret_x, float caret_y) {
  stats_ = {};
  if (term_.image_failed() && can_place_ && !loaded_.empty()) {
    log("a placed sprite may have failed, drawing them into the picture instead");
    can_place_ = false;
    term_.clear_image_failed();
    reset();
  } else if (term_.image_failed()) {
    // What's on screen may be missing. Send all of it again, the slower way.
    log(term_.shared_memory() ? "switching to direct transfer, and sending everything again" : "an image failed with direct transfer too");
    if (term_.shared_memory()) {
      term_.stop_shared_memory();
      if (!tiles_.empty()) reset();
    } else {
      term_.stop_shared_memory();  // clears it, so this is logged once
    }
  }
  if (tiles_.empty() || c.width() != w_ || c.height() != h_) {
    if (!tiles_.empty()) reset();
    build(c);
    shown_.assign(static_cast<size_t>(w_) * h_ * 4, 0);
  }
  // Each changed tile is a job. Compressing is most of the work, and the tiles don't
  // depend on each other, so they're done at the same time and joined in order.
  struct Job {
    size_t tile;
    uint32_t id;
    uint64_t serial;
    std::string pixels, out;
  };
  std::vector<Job> jobs;
  for (size_t i = 0; i < tiles_.size(); ++i) {
    Tile& t = tiles_[i];
    if (!changed(c, t)) continue;
    Job job{i, 0, serial_++, {}, {}};
    job.pixels.resize(static_cast<size_t>(t.w) * t.h * 3);  // the canvas is opaque, so alpha isn't sent
    char* to = job.pixels.data();
    for (int y = t.y; y < t.y + t.h; ++y) {
      const size_t at = (static_cast<size_t>(y) * w_ + t.x) * 4;
      for (const uint8_t *from = c.data() + at, *end = from + static_cast<size_t>(t.w) * 4; from < end; from += 4, to += 3) std::memcpy(to, from, 3);
      std::memcpy(shown_.data() + at, c.data() + at, static_cast<size_t>(t.w) * 4);
    }
    const uint32_t first = base_ + static_cast<uint32_t>(i) * 2 + 1;
    const bool next = t.shown ? !t.second : false;
    job.id = first + next;
    jobs.push_back(std::move(job));
  }
  std::string sprites;
  place_sprites(sprites, c);
  if (jobs.empty() && sprites.empty()) {
    ++frames_;
    return true;
  }
  std::atomic<size_t> taken{0};
  auto work = [&] {
    for (size_t k; (k = taken++) < jobs.size();) send(jobs[k].out, jobs[k].pixels, tiles_[jobs[k].tile], jobs[k].id, jobs[k].serial);
  };
  // Starting a thread costs about as much as compressing a tile, so each one gets several.
  constexpr size_t kTilesPerThread = 16;
  const size_t helpers = std::min<size_t>(jobs.size() / kTilesPerThread, std::max(1u, std::thread::hardware_concurrency()) - 1);
  std::vector<std::thread> threads;
  for (size_t i = 0; i < std::min<size_t>(helpers, 7); ++i) threads.emplace_back(work);
  work();
  for (std::thread& th : threads) th.join();

  std::string out = "\x1b[?2026h";  // show all of it at once
  for (Job& job : jobs) {
    Tile& t = tiles_[job.tile];
    out += job.out;
    // Only now is the old image replaced, so there's never a gap on screen.
    if (t.shown) out += "\x1b_Ga=d,d=I,q=2,i=" + std::to_string(job.id == base_ + job.tile * 2 + 1 ? job.id + 1 : job.id - 1) + "\x1b\\";
    if (term_.shared_memory()) {
      names_.push_back("/axtui-" + std::to_string(getpid()) + "-" + std::to_string(job.serial));
      if (names_.size() > std::max<size_t>(512, tiles_.size() * 2)) names_.pop_front();
    }
    t.second = job.id != base_ + job.tile * 2 + 1;
    t.shown = true;
    ++stats_.tiles;
  }
  out += sprites;
  const TermSize& s = term_.size();
  out += "\x1b[" + std::to_string(std::clamp(static_cast<int>(caret_y) / s.cell_h + 1, 1, s.rows)) + ";" +
         std::to_string(std::clamp(static_cast<int>(caret_x) / s.cell_w + 1, 1, s.cols)) + "H\x1b[?2026l";
  if (logging() && frames_ < 3) log("frame %d: %zu images, %zu bytes, %s", frames_, stats_.tiles, out.size(), term_.shared_memory() ? "shared memory" : "direct");
  ++frames_;
  stats_.bytes = out.size();
  return term_.write(out);
}

}  // namespace axtui
