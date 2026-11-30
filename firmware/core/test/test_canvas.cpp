// Canvas: the single clipping pixel writer under screen_render. Every fill must change exactly the in-panel part
// of its rectangle: nothing wraps into the next row and nothing lands outside the buffer.
#include <array>
#include <cstdint>

#include "../src/canvas.h"
#include "third_party/doctest.h"

using namespace xbike;

namespace {

constexpr std::uint8_t kGuard = 0xA5;

// A buffer with guard bytes on both sides: a write past either end lands in a guard (same object, so ASan alone
// would not see it).
struct Guarded {
  std::array<std::uint8_t, 64> before;
  Framebuffer fb;
  std::array<std::uint8_t, 64> after;
};

bool lit(const Framebuffer& fb, int x, int y) {
  return (fb[static_cast<std::size_t>(y * (kDisplayWidth / 8) + x / 8)] >> (7 - x % 8)) & 1u;
}

bool inside(const Rect& r, int dx, int dy, int x, int y) {
  return x >= r.x + dx && x < r.x + dx + r.w && y >= r.y + dy && y < r.y + dy + r.h;
}

// Fills `r` on a buffer that starts all `!lit` and checks every pixel and both guards.
void check_fill(const Rect& r, int dx, int dy, bool lit_value) {
  CAPTURE(r.x);
  CAPTURE(r.y);
  CAPTURE(r.w);
  CAPTURE(r.h);
  CAPTURE(dx);
  CAPTURE(dy);
  CAPTURE(lit_value);
  Guarded g{};
  g.before.fill(kGuard);
  g.after.fill(kGuard);
  g.fb.fill(lit_value ? 0x00 : 0xFF);
  Canvas c(g.fb, dx, dy);
  c.fill(r, lit_value);
  int wrong = 0;
  for (int y = 0; y < kDisplayHeight; ++y)
    for (int x = 0; x < kDisplayWidth; ++x) {
      const bool want = inside(r, dx, dy, x, y) ? lit_value : !lit_value;
      wrong += lit(g.fb, x, y) == want ? 0 : 1;
    }
  CHECK(wrong == 0);
  for (std::uint8_t b : g.before) CHECK(b == kGuard);
  for (std::uint8_t b : g.after) CHECK(b == kGuard);
}

}  // namespace

TEST_CASE("canvas: fills inside, across and beyond every edge change only in-panel pixels") {
  const Rect cases[] = {
      {10, 10, 7, 5},       // inside
      {-3, 10, 6, 4},       // across the left edge
      {-10, 10, 5, 4},      // left of the panel
      {125, 10, 6, 4},      // across the right edge (must not wrap into the next row)
      {128, 10, 4, 4},      // right of the panel
      {10, -2, 4, 5},       // across the top edge
      {10, -9, 4, 5},       // above the panel
      {10, 61, 4, 6},       // across the bottom edge
      {10, 64, 4, 3},       // below the panel
      {-2, -2, 4, 4},       // top left corner
      {126, 62, 5, 5},      // bottom right corner (the last byte of the buffer)
      {-5, -5, 140, 80},    // larger than the panel
      {10, 10, 0, 5},       // empty
      {10, 10, -3, 5},      // negative size
  };
  for (const Rect& r : cases) {
    for (int shift = 0; shift <= 1; ++shift) {
      check_fill(r, shift, shift, true);
      check_fill(r, shift, shift, false);
    }
  }
}

TEST_CASE("canvas: the offset moves a fill off the last column and row") {
  check_fill({127, 63, 1, 1}, 1, 1, true);
  check_fill({127, 0, 1, 1}, 1, 0, true);
  check_fill({0, 63, 1, 1}, 0, 1, true);
}

namespace {
class CountingCanvas : public Canvas {
 public:
  using Canvas::Canvas;
  long long pixels = 0;
  int calls = 0;

 protected:
  void on_fill(int n) override {
    pixels += n;
    ++calls;
  }
};
}  // namespace

// Mutation campaign: the test hook hears exactly the pixels written, and nothing for a fill that
// misses the panel (a rectangle beside the panel in one axis and on it in the other).
TEST_CASE("canvas: the fill hook counts the written pixels only") {
  Framebuffer fb{};
  CountingCanvas c(fb, 0, 0);
  c.fill({10, 10, 7, 5}, true);
  CHECK(c.pixels == 35);
  c.fill({-3, 10, 6, 4}, true);  // 3 columns on the panel
  CHECK(c.pixels == 35 + 12);
  const int before = c.calls;
  c.fill({-20, 10, 10, 4}, true);  // left of the panel, rows on it
  c.fill({10, 70, 4, 4}, true);    // below the panel, columns on it
  c.fill({-20, 70, 10, 4}, true);  // off in both
  CHECK(c.pixels == 47);
  CHECK(c.calls == before);
}

TEST_CASE("canvas: an empty rectangle on the panel writes nothing and calls no hook") {
  Framebuffer fb{};
  CountingCanvas c(fb, 0, 0);
  c.fill({10, 10, 0, 5}, true);
  c.fill({10, 10, 5, 0}, true);
  CHECK(c.calls == 0);
  CHECK(c.pixels == 0);
}
