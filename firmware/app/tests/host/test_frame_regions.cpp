// The partial-update region computation (src/adapters/display/frame_regions.h), exhaustively and
// against a brute-force oracle: applying the region taken from the new frame to the old frame must
// give the new frame exactly, and the region must be the smallest rectangle that does.
#include "third_party/doctest.h"

#include <algorithm>
#include <cstring>
#include <vector>

#include "display/frame_regions.h"

using namespace xbike;
using namespace xbike::app::display;

namespace {

std::uint32_t g_rng = 12345;
std::uint32_t rnd() {
  g_rng = g_rng * 1664525u + 1013904223u;
  return g_rng >> 8;
}

PageFrame random_frame() {
  PageFrame f;
  for (auto& b : f.bytes) b = static_cast<std::uint8_t>(rnd());
  return f;
}

std::uint8_t& at(PageFrame& f, int page, int x) { return f.bytes[static_cast<std::size_t>(page * kDisplayWidth + x)]; }
std::uint8_t at(const PageFrame& f, int page, int x) {
  return f.bytes[static_cast<std::size_t>(page * kDisplayWidth + x)];
}

bool same(const PageFrame& a, const PageFrame& b) { return std::memcmp(a.bytes, b.bytes, sizeof(a.bytes)) == 0; }

// The oracle: write `r` of `next` into `panel` the way the controller would (row after row of the
// data the writer hands over), using region_data() as the product does.
void apply(PageFrame& panel, const PageFrame& next, const Region& r) {
  std::vector<std::uint8_t> scratch(r.bytes(), 0xEE);
  const std::uint8_t* data = region_data(next, r, scratch.data());
  for (int p = 0; p < r.pages; ++p)
    for (int c = 0; c < r.cols; ++c) at(panel, r.page0 + p, r.col0 + c) = data[p * r.cols + c];
}

bool page_changed(const PageFrame& a, const PageFrame& b, int p, int c0, int c1) {
  for (int x = c0; x <= c1; ++x)
    if (at(a, p, x) != at(b, p, x)) return true;
  return false;
}
bool column_changed(const PageFrame& a, const PageFrame& b, int x, int p0, int p1) {
  for (int p = p0; p <= p1; ++p)
    if (at(a, p, x) != at(b, p, x)) return true;
  return false;
}

// The whole contract for one pair of frames.
void check_pair(const PageFrame& before, const PageFrame& after) {
  Region r;
  const bool any = bounding_region(diff_pages(before, after), r);
  if (!any) {
    CHECK(same(before, after));
    return;
  }
  REQUIRE(r.valid());
  PageFrame panel = before;
  apply(panel, after, r);
  CHECK(same(panel, after));  // reproduces the new frame exactly
  // ... and nothing outside the region differs, and each of its four edges holds a change
  // (minimal: no smaller rectangle covers every change).
  const int p1 = r.page0 + r.pages - 1, c1 = r.col0 + r.cols - 1;
  for (int p = 0; p < kPages; ++p)
    for (int x = 0; x < kDisplayWidth; ++x)
      if (p < r.page0 || p > p1 || x < r.col0 || x > c1) REQUIRE(at(before, p, x) == at(after, p, x));
  CHECK(page_changed(before, after, r.page0, r.col0, c1));
  CHECK(page_changed(before, after, p1, r.col0, c1));
  CHECK(column_changed(before, after, r.col0, r.page0, p1));
  CHECK(column_changed(before, after, c1, r.page0, p1));
}

Region region_of(const PageFrame& a, const PageFrame& b) {
  Region r{};
  REQUIRE(bounding_region(diff_pages(a, b), r));
  return r;
}

}  // namespace

TEST_CASE("regions: nothing changed -> no region, no write") {
  const PageFrame a = random_frame();
  Region r{1, 1, 1, 1};
  CHECK_FALSE(bounding_region(diff_pages(a, a), r));
  CHECK(r == Region{1, 1, 1, 1});  // untouched
  for (const ColumnSpan& s : diff_pages(a, a)) CHECK(s.empty());
}

TEST_CASE("regions: a single pixel anywhere -> exactly its byte (all 8192 pixels)") {
  const Framebuffer base{};
  PageFrame before;
  to_pages(base, before);
  for (int y = 0; y < kDisplayHeight; ++y) {
    for (int x = 0; x < kDisplayWidth; ++x) {
      Framebuffer f = base;
      f[static_cast<std::size_t>(y) * kRowBytes + static_cast<std::size_t>(x / 8)] ^=
          static_cast<std::uint8_t>(0x80u >> (x % 8));
      PageFrame after;
      to_pages(f, after);
      const Region r = region_of(before, after);
      REQUIRE(r == Region{static_cast<std::uint8_t>(y / 8), 1, static_cast<std::uint8_t>(x), 1});
      PageFrame panel = before;
      apply(panel, after, r);
      REQUIRE(same(panel, after));
    }
  }
}

TEST_CASE("regions: one byte anywhere on an arbitrary picture") {
  const PageFrame before = random_frame();
  for (int p = 0; p < kPages; ++p) {
    for (int x = 0; x < kDisplayWidth; ++x) {
      PageFrame after = before;
      at(after, p, x) ^= 0x10;
      REQUIRE(region_of(before, after) == Region{static_cast<std::uint8_t>(p), 1, static_cast<std::uint8_t>(x), 1});
      check_pair(before, after);
    }
  }
}

TEST_CASE("regions: the four edges and the four corners") {
  const PageFrame before{};
  const auto changed = [&](std::initializer_list<std::pair<int, int>> pts) {
    PageFrame after = before;
    for (auto [p, x] : pts) at(after, p, x) = 0xFF;
    check_pair(before, after);
    return region_of(before, after);
  };
  // Corners alone.
  CHECK(changed({{0, 0}}) == Region{0, 1, 0, 1});
  CHECK(changed({{0, 127}}) == Region{0, 1, 127, 1});
  CHECK(changed({{7, 0}}) == Region{7, 1, 0, 1});
  CHECK(changed({{7, 127}}) == Region{7, 1, 127, 1});
  // Opposite corners: the whole panel.
  CHECK(changed({{0, 0}, {7, 127}}) == kWholePanel);
  CHECK(changed({{0, 127}, {7, 0}}) == kWholePanel);
  // Whole edges.
  std::vector<std::pair<int, int>> top, bottom, left, right;
  for (int x = 0; x < kDisplayWidth; ++x) top.push_back({0, x}), bottom.push_back({7, x});
  for (int p = 0; p < kPages; ++p) left.push_back({p, 0}), right.push_back({p, 127});
  const auto edge = [&](const std::vector<std::pair<int, int>>& pts) {
    PageFrame after = before;
    for (auto [p, x] : pts) at(after, p, x) = 0x01;
    check_pair(before, after);
    return region_of(before, after);
  };
  CHECK(edge(top) == Region{0, 1, 0, 128});
  CHECK(edge(bottom) == Region{7, 1, 0, 128});
  CHECK(edge(left) == Region{0, 8, 0, 1});
  CHECK(edge(right) == Region{0, 8, 127, 1});
}

TEST_CASE("regions: two distant changes -> one rectangle over both") {
  PageFrame before = random_frame(), after = before;
  at(after, 1, 5) ^= 1;
  at(after, 6, 100) ^= 1;
  CHECK(region_of(before, after) == Region{1, 6, 5, 96});
  check_pair(before, after);
  PageFrame after2 = before;
  at(after2, 2, 120) ^= 1;  // the right one higher than the left one
  at(after2, 3, 7) ^= 1;
  CHECK(region_of(before, after2) == Region{2, 2, 7, 114});
  check_pair(before, after2);
}

TEST_CASE("regions: everything changed -> the whole panel") {
  PageFrame before = random_frame(), after = before;
  for (auto& b : after.bytes) b = static_cast<std::uint8_t>(~b);
  CHECK(region_of(before, after) == kWholePanel);
  check_pair(before, after);
}

TEST_CASE("regions: diff_columns finds the first and the last changed byte of a page") {
  std::uint8_t a[kDisplayWidth] = {}, b[kDisplayWidth] = {};
  CHECK(diff_columns(a, b).empty());
  for (int i = 0; i < kDisplayWidth; ++i)
    for (int j = i; j < kDisplayWidth; j += 7) {
      std::memset(b, 0, sizeof(b));
      b[i] = 1;
      b[j] = 2;
      const ColumnSpan s = diff_columns(a, b);
      REQUIRE(s.first == i);
      REQUIRE(s.last == j);
      REQUIRE_FALSE(s.empty());
    }
}

TEST_CASE("regions: region_data hands over rows in place when contiguous, repacked otherwise") {
  const PageFrame f = random_frame();
  std::vector<std::uint8_t> scratch(kFramebufferBytes);
  // One page high, any width: in place.
  const Region one_page{3, 1, 10, 50};
  CHECK(region_data(f, one_page, scratch.data()) == &f.bytes[3 * 128 + 10]);
  // Full width, several pages: in place.
  const Region full_width{2, 4, 0, 128};
  CHECK(region_data(f, full_width, scratch.data()) == &f.bytes[2 * 128]);
  CHECK(region_data(f, kWholePanel, scratch.data()) == f.bytes);
  // Narrower and taller: repacked row after row.
  for (int trial = 0; trial < 500; ++trial) {
    const int p0 = static_cast<int>(rnd() % kPages), c0 = static_cast<int>(rnd() % kDisplayWidth);
    const int pages = 1 + static_cast<int>(rnd() % static_cast<std::uint32_t>(kPages - p0));
    const int cols = 1 + static_cast<int>(rnd() % static_cast<std::uint32_t>(kDisplayWidth - c0));
    const Region r{static_cast<std::uint8_t>(p0), static_cast<std::uint8_t>(pages), static_cast<std::uint8_t>(c0),
                   static_cast<std::uint8_t>(cols)};
    const std::uint8_t* data = region_data(f, r, scratch.data());
    for (int p = 0; p < pages; ++p)
      for (int c = 0; c < cols; ++c) REQUIRE(data[p * cols + c] == at(f, p0 + p, c0 + c));
  }
}

TEST_CASE("regions: random frame pairs against the oracle") {
  for (int trial = 0; trial < 4000; ++trial) {
    const PageFrame before = random_frame();
    PageFrame after = before;
    // From one byte to most of the panel: a few random rectangles and scattered bytes.
    const int blobs = static_cast<int>(rnd() % 4);
    for (int k = 0; k < blobs; ++k) {
      const int p0 = static_cast<int>(rnd() % kPages), c0 = static_cast<int>(rnd() % kDisplayWidth);
      const int p1 = p0 + static_cast<int>(rnd() % static_cast<std::uint32_t>(kPages - p0));
      const int c1 = c0 + static_cast<int>(rnd() % static_cast<std::uint32_t>(kDisplayWidth - c0));
      for (int p = p0; p <= p1; ++p)
        for (int x = c0; x <= c1; ++x)
          if (rnd() % 3 == 0) at(after, p, x) = static_cast<std::uint8_t>(rnd());
    }
    const int dots = static_cast<int>(rnd() % 5);
    for (int k = 0; k < dots; ++k)
      at(after, static_cast<int>(rnd() % kPages), static_cast<int>(rnd() % kDisplayWidth)) ^=
          static_cast<std::uint8_t>(1u << (rnd() % 8));
    check_pair(before, after);
  }
}

TEST_CASE("regions: split_rows covers every region in order, within the cap, in the fewest writes") {
  for (const std::size_t cap : {128u, 200u, 256u, 512u, 1024u}) {
    for (int p0 = 0; p0 < kPages; ++p0)
      for (int pages = 1; p0 + pages <= kPages; ++pages)
        for (int c0 = 0; c0 < kDisplayWidth; c0 += 3)
          for (int cols = 1; c0 + cols <= kDisplayWidth; cols += 5) {
            const Region r{static_cast<std::uint8_t>(p0), static_cast<std::uint8_t>(pages),
                           static_cast<std::uint8_t>(c0), static_cast<std::uint8_t>(cols)};
            const RegionWrites w = split_rows(r, cap);
            const int per = std::min<int>(pages, static_cast<int>(cap / static_cast<std::size_t>(cols)));
            REQUIRE(w.count == (pages + per - 1) / per);
            int next = p0;
            for (int i = 0; i < w.count; ++i) {
              const Region& part = w.parts[i];
              REQUIRE(part.valid());
              REQUIRE(part.page0 == next);
              REQUIRE(part.col0 == r.col0);
              REQUIRE(part.cols == r.cols);
              REQUIRE(part.bytes() <= cap);
              next += part.pages;
            }
            REQUIRE(next == p0 + pages);
          }
  }
  // The whole panel at the board's 256: four bands of two pages, full width.
  const RegionWrites w = split_rows(kWholePanel, 256);
  REQUIRE(w.count == 4);
  for (int i = 0; i < 4; ++i) CHECK(w.parts[i] == Region{static_cast<std::uint8_t>(2 * i), 2, 0, 128});
  CHECK(split_rows(kWholePanel, 1024).count == 1);
}

// Region::valid() is the precondition of DisplayDevice::write(), what the SSD1306 driver accepts. Each bound at
// the last value inside and the first outside. Run-time values: a constant region would be folded by the compiler.
TEST_CASE("regions: valid() accepts the panel and refuses empty or out-of-panel regions") {
  const auto check = [](std::uint8_t page0, std::uint8_t pages, std::uint8_t col0, std::uint8_t cols) {
    const Region r{page0, pages, col0, cols};
    return r.valid();
  };
  CHECK(check(0, 8, 0, 128));       // the whole panel
  CHECK(check(7, 1, 127, 1));       // its last byte
  CHECK_FALSE(check(0, 0, 0, 1));   // no pages
  CHECK_FALSE(check(0, 1, 0, 0));   // no columns
  CHECK_FALSE(check(7, 2, 0, 1));   // one page past the bottom
  CHECK_FALSE(check(0, 1, 127, 2)); // one column past the right edge
}

// A cap below one row of the region cannot be met by splitting rows (columns are never split): one page per
// write, the smallest writes possible, rather than none.
TEST_CASE("regions: split_rows with a cap below one row writes page by page") {
  const RegionWrites w = split_rows(Region{2, 3, 0, 128}, 64);
  REQUIRE(w.count == 3);
  for (int i = 0; i < 3; ++i) CHECK(w.parts[i] == Region{static_cast<std::uint8_t>(2 + i), 1, 0, 128});
}
