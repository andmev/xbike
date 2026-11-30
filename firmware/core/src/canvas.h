#pragma once
// The drawing surface of screen_render (private to the core library, tested directly).
#include <algorithm>
#include <cstddef>
#include <cstdint>

#include "xbike/ui_view.h"

namespace xbike {

struct Rect {
  int x, y, w, h;
};

// The framebuffer seen through an offset (the burn-in shift). `fill` is the only function that writes pixels
// and holds the only bounds check, so everything drawn through a Canvas may lie partly or wholly off the panel.
class Canvas {
 public:
  Canvas(Framebuffer& fb, int dx, int dy) : fb_(fb), dx_(dx), dy_(dy) {}
  virtual ~Canvas() = default;
  Canvas(const Canvas&) = delete;
  Canvas& operator=(const Canvas&) = delete;

  // Sets (`lit`) or clears the pixels of `r` moved by the offset, cut to the panel.
  void fill(const Rect& r, bool lit) {
    const int x0 = std::max(r.x + dx_, 0);
    const int y0 = std::max(r.y + dy_, 0);
    const int x1 = std::min(r.x + dx_ + r.w, kDisplayWidth);
    const int y1 = std::min(r.y + dy_ + r.h, kDisplayHeight);
    if (x0 >= x1 || y0 >= y1) return;
    for (int y = y0; y < y1; ++y) {
      for (int x = x0; x < x1; ++x) {
        std::uint8_t& byte = fb_[static_cast<std::size_t>(y) * kBytesPerRow + static_cast<std::size_t>(x / 8)];
        const auto mask = static_cast<std::uint8_t>(0x80u >> (x % 8));
        byte = static_cast<std::uint8_t>(lit ? (byte | mask) : (byte & ~mask));
      }
    }
    on_fill((x1 - x0) * (y1 - y0));
  }

 protected:
  // Test hook: told how many pixels each fill wrote. Does nothing in the product.
  virtual void on_fill(int /*pixels*/) {}

 private:
  static constexpr int kBytesPerRow = kDisplayWidth / 8;
  Framebuffer& fb_;
  int dx_;
  int dy_;
};

}  // namespace xbike
