// The display thread's panel logic (src/adapters/display/panel_control.h) against a recording panel
// that models the controller RAM (perf/recording_panel.h).
#include "third_party/doctest.h"

#include <cstring>

#include "display/panel_control.h"
#include "recording_panel.h"

using namespace xbike;
using namespace xbike::app::display;
using xbike::perf::RecordingPanel;
using Op = RecordingPanel::Op;

namespace {

constexpr ControlConfig kConfig{200, 20};

Framebuffer pattern(std::uint32_t seed) {
  Framebuffer f{};
  std::uint32_t s = seed * 2654435761u + 1u;
  for (auto& b : f) {
    s = s * 1664525u + 1013904223u;
    b = static_cast<std::uint8_t>(s >> 24);
  }
  return f;
}

PageFrame pages_of(const Framebuffer& f) {
  PageFrame p;
  to_pages(f, p);
  return p;
}

std::vector<Op> ops(const RecordingPanel& d, std::size_t from = 0) {
  std::vector<Op> v;
  for (std::size_t i = from; i < d.calls.size(); ++i) v.push_back(d.calls[i].op);
  return v;
}

// Shows `f` (a copy: show() clobbers its argument).
Shown show(PanelControl& c, const Framebuffer& f, std::int64_t ms = 0) {
  Framebuffer copy = f;
  return c.show(copy, ms);
}

}  // namespace

TEST_CASE("panel: bring_up blanks, then clears the whole RAM") {
  RecordingPanel d;
  d.ram.bytes[17] = 0x5A;  // whatever the RAM held at power-up
  PanelControl c(d, kConfig);
  c.bring_up();
  CHECK(ops(d) == std::vector<Op>{Op::BlankOn, Op::Write});
  CHECK(d.calls[1].region == kWholePanel);
  CHECK(d.shows(PageFrame{}));
  CHECK_FALSE(d.lit);
  CHECK(c.power() == PanelControl::Power::Off);
  CHECK(c.errors() == 0);
  CHECK(c.traffic().writes == 1);
  CHECK(c.traffic().bus_bytes == 1036);
}

TEST_CASE("panel: a wake sets the contrast before it unblanks; Dim <-> Full only the contrast") {
  RecordingPanel d;
  PanelControl c(d, kConfig);
  c.bring_up();
  const std::size_t n = d.calls.size();
  CHECK(c.apply_power(UiBrightness::Dim));
  CHECK(ops(d, n) == std::vector<Op>{Op::Contrast, Op::BlankOff});
  CHECK(d.calls[n].arg == 20);
  CHECK(c.apply_power(UiBrightness::Full));
  CHECK(ops(d, n) == std::vector<Op>{Op::Contrast, Op::BlankOff, Op::Contrast});
  CHECK(d.calls[n + 2].arg == 200);
  CHECK(c.apply_power(UiBrightness::Full));  // no change: no call
  CHECK(d.calls.size() == n + 3);
  CHECK(c.apply_power(UiBrightness::Off));
  CHECK(d.calls.back().op == Op::BlankOn);
  CHECK(c.power() == PanelControl::Power::Off);
}

TEST_CASE("panel: a failed power call leaves the state Unknown and the next call retries it") {
  RecordingPanel d;
  PanelControl c(d, kConfig);
  c.bring_up();
  d.fail_next = 1;
  CHECK_FALSE(c.apply_power(UiBrightness::Dim));
  CHECK(c.power() == PanelControl::Power::Unknown);
  CHECK(c.errors() == 1);
  CHECK(c.consecutive_errors() == 1);
  CHECK(std::strcmp(c.last_failure(), "contrast") == 0);
  CHECK(c.last_rc() == -5);
  const std::size_t n = d.calls.size();
  CHECK(c.apply_power(UiBrightness::Dim));
  CHECK(ops(d, n) == std::vector<Op>{Op::Contrast, Op::BlankOff});  // unblanks: it may still be dark
  CHECK(c.consecutive_errors() == 0);
  CHECK(c.errors() == 1);
}

TEST_CASE("panel: a frame lands in the panel RAM byte-exact") {
  RecordingPanel d;
  PanelControl c(d, kConfig);
  c.bring_up();
  REQUIRE(c.apply_power(UiBrightness::Dim));
  for (std::uint32_t i = 1; i <= 5; ++i) {
    const Framebuffer f = pattern(i);
    CHECK(show(c, f) != Shown::Failed);
    CHECK(d.shows(pages_of(f)));
    CHECK(std::memcmp(c.shadow().bytes, pages_of(f).bytes, kFramebufferBytes) == 0);
  }
  CHECK(d.invalid_writes == 0);
}

TEST_CASE("panel: a failed write is counted with its name") {
  RecordingPanel d;
  PanelControl c(d, kConfig);
  c.bring_up();
  REQUIRE(c.apply_power(UiBrightness::Dim));
  d.fail_next = 1;
  CHECK(show(c, pattern(1)) == Shown::Failed);
  CHECK(c.errors() == 1);
  CHECK(std::strcmp(c.last_failure(), "write") == 0);
  CHECK(show(c, pattern(2)) != Shown::Failed);
  CHECK(d.shows(pages_of(pattern(2))));
  CHECK(c.consecutive_errors() == 0);
}

// ---- identical-frame skip (R4 step 1) ----------------------------------------------------------

namespace {

// Brought up and lit, showing `f`.
void lit_with(RecordingPanel& d, PanelControl& c, const Framebuffer& f) {
  c.bring_up();
  REQUIRE(c.apply_power(UiBrightness::Dim));
  REQUIRE(show(c, f) != Shown::Failed);
  REQUIRE(c.content_known());
  REQUIRE(d.shows(pages_of(f)));
}

}  // namespace

TEST_CASE("panel: an identical frame sends nothing; a one-pixel change does") {
  RecordingPanel d;
  PanelControl c(d, kConfig);
  lit_with(d, c, pattern(1));
  const std::size_t n = d.calls.size();
  CHECK(show(c, pattern(1)) == Shown::Skipped);
  CHECK(d.calls.size() == n);
  CHECK(c.traffic().writes == 0);
  CHECK(c.traffic().bus_bytes == 0);
  Framebuffer f = pattern(1);
  f[kFramebufferBytes - 1] ^= 0x01;  // (127, 63)
  CHECK(show(c, f) != Shown::Skipped);
  CHECK(d.calls.size() == n + 1);
  CHECK(d.shows(pages_of(f)));
}

TEST_CASE("panel: after bring_up the RAM is known clear, but a wake forgets it (safe choice)") {
  RecordingPanel d;
  PanelControl c(d, kConfig);
  c.bring_up();
  CHECK(c.content_known());
  REQUIRE(c.apply_power(UiBrightness::Dim));
  CHECK(c.content_known());  // believed right ...
  CHECK(c.whole_next());      // ... but rewritten whole
  CHECK(show(c, Framebuffer{}) == Shown::Full);  // even a dark frame is written after the wake
  CHECK(show(c, Framebuffer{}) == Shown::Skipped);
}

TEST_CASE("panel: the clear failing at bring_up leaves the content unknown") {
  RecordingPanel d;
  PanelControl c(d, kConfig);
  d.fail_next = 2;  // blank and clear
  c.bring_up();
  CHECK_FALSE(c.content_known());
  REQUIRE(c.apply_power(UiBrightness::Dim));
  CHECK(show(c, Framebuffer{}) == Shown::Full);
  CHECK(d.shows(PageFrame{}));
}

TEST_CASE("panel: after a failed write the same frame is written again, not skipped") {
  RecordingPanel d;
  PanelControl c(d, kConfig);
  lit_with(d, c, pattern(1));
  d.fail_next = 1;
  CHECK(show(c, pattern(2)) == Shown::Failed);
  CHECK_FALSE(c.content_known());
  CHECK_FALSE(d.shows(pages_of(pattern(2))));  // garbage where the transfer was cut
  CHECK(show(c, pattern(2)) == Shown::Full);
  CHECK(d.shows(pages_of(pattern(2))));
  CHECK(show(c, pattern(2)) == Shown::Skipped);
}

TEST_CASE("panel: any failed call, even a power command, forgets the content") {
  for (const UiBrightness to : {UiBrightness::Full, UiBrightness::Off}) {
    RecordingPanel d;
    PanelControl c(d, kConfig);
    lit_with(d, c, pattern(1));
    d.fail_next = 1;
    CHECK_FALSE(c.apply_power(to));
    CHECK_FALSE(c.content_known());
    REQUIRE(c.apply_power(UiBrightness::Dim));
    CHECK(show(c, pattern(1)) == Shown::Full);
  }
}

TEST_CASE("panel: a wake from Off writes the whole panel even for the same picture") {
  RecordingPanel d;
  PanelControl c(d, kConfig);
  lit_with(d, c, pattern(1));
  REQUIRE(c.apply_power(UiBrightness::Off));
  CHECK_FALSE(c.whole_next());  // blanking keeps the RAM
  REQUIRE(c.apply_power(UiBrightness::Full));
  CHECK(c.whole_next());
  CHECK(c.repair(0) == Shown::Skipped);  // a wake alone wants no repair: the RAM is believed right
  const std::size_t n = d.calls.size();
  CHECK(show(c, pattern(1)) == Shown::Full);
  CHECK(d.calls.size() == n + 1);
  CHECK(d.calls[n].region == kWholePanel);
  // Dim <-> Full keeps the panel lit: the content stays known.
  REQUIRE(c.apply_power(UiBrightness::Dim));
  CHECK(show(c, pattern(1)) == Shown::Skipped);
}

TEST_CASE("panel: invalidate() (the engine after a bus recovery) forces the next frame out") {
  RecordingPanel d;
  PanelControl c(d, kConfig);
  lit_with(d, c, pattern(1));
  c.invalidate();
  CHECK(show(c, pattern(1)) == Shown::Full);
  CHECK(show(c, pattern(1)) == Shown::Skipped);
}

// ---- partial updates (R4 step 2) ---------------------------------------------------------------

namespace {

// A pixel of a row-major frame.
void flip(Framebuffer& f, int x, int y) {
  f[static_cast<std::size_t>(y) * kRowBytes + static_cast<std::size_t>(x / 8)] ^=
      static_cast<std::uint8_t>(0x80u >> (x % 8));
}

}  // namespace

TEST_CASE("panel: with the content known only the changed rectangle is written") {
  RecordingPanel d;
  PanelControl c(d, kConfig);
  lit_with(d, c, pattern(1));
  Framebuffer f = pattern(1);
  flip(f, 5, 9);    // page 1, column 5
  flip(f, 100, 50);  // page 6, column 100
  const std::size_t n = d.calls.size();
  CHECK(show(c, f) == Shown::Partial);
  REQUIRE(d.calls.size() == n + 1);
  CHECK(d.calls[n].region == Region{1, 6, 5, 96});
  CHECK(d.shows(pages_of(f)));
  CHECK(c.traffic().writes == 1);
  CHECK(c.traffic().bus_bytes == 12 + 6 * 96);
  CHECK(c.content_known());
  // A single pixel: a single byte on the bus.
  flip(f, 127, 63);
  CHECK(show(c, f) == Shown::Partial);
  CHECK(d.calls.back().region == Region{7, 1, 127, 1});
  CHECK(c.traffic().bus_bytes == 13);
  CHECK(d.shows(pages_of(f)));
}

TEST_CASE("panel: a change everywhere is written as the whole panel") {
  RecordingPanel d;
  PanelControl c(d, kConfig);
  lit_with(d, c, pattern(1));
  Framebuffer f = pattern(1);
  flip(f, 0, 0);
  flip(f, 127, 63);
  CHECK(show(c, f) == Shown::Full);
  CHECK(d.calls.back().region == kWholePanel);
  CHECK(d.shows(pages_of(f)));
}

TEST_CASE("panel: a failed partial write is followed by a write of the whole panel") {
  RecordingPanel d;
  PanelControl c(d, kConfig);
  lit_with(d, c, pattern(1));
  Framebuffer f = pattern(1);
  flip(f, 40, 20);
  d.fail_next = 1;
  CHECK(show(c, f) == Shown::Failed);
  CHECK(d.calls.back().region == Region{2, 1, 40, 1});
  CHECK_FALSE(c.content_known());
  CHECK_FALSE(d.shows(pages_of(f)));  // the fake garbled the region
  // The next frame differs elsewhere only: still the whole panel.
  flip(f, 41, 20);
  CHECK(show(c, f) == Shown::Full);
  CHECK(d.calls.back().region == kWholePanel);
  CHECK(d.shows(pages_of(f)));
  flip(f, 42, 20);
  CHECK(show(c, f) == Shown::Partial);
}

// The oracle over long random sequences: frames change a little or a lot, any call may fail, the
// panel is blanked and woken. After every show() that did not fail, the modelled panel RAM equals
// the frame; after a failure the next write is the whole panel; no write ever leaves the panel.
TEST_CASE("panel: random sequences with failures keep the panel equal to the frame") {
  std::uint32_t rng = 99;
  const auto rnd = [&] {
    rng = rng * 1664525u + 1013904223u;
    return rng >> 8;
  };
  RecordingPanel d;
  PanelControl c(d, kConfig);
  c.bring_up();
  Framebuffer f{};
  bool lit = false;
  bool must_be_full = !c.content_known();
  int partials = 0, fulls = 0, skips = 0, fails = 0;
  for (int step = 0; step < 20000; ++step) {
    const std::uint32_t what = rnd() % 100;
    d.fail_next = rnd() % 25 == 0 ? 1 : 0;
    if (what < 4) {
      const UiBrightness b = static_cast<UiBrightness>(rnd() % 3);
      const bool was_off = !lit;
      if (c.apply_power(b)) {
        lit = b != UiBrightness::Off;
        if (lit && was_off) must_be_full = true;
      } else {
        must_be_full = true;
      }
      continue;
    }
    if (what < 70) {
      for (std::uint32_t k = rnd() % 4; k > 0; --k) flip(f, static_cast<int>(rnd() % 128), static_cast<int>(rnd() % 64));
    } else if (what < 80) {
      for (auto& b : f) b = static_cast<std::uint8_t>(rnd());
    }  // else: the same frame again
    const std::size_t n = d.calls.size();
    const Shown s = show(c, f);
    if (s == Shown::Failed) {
      ++fails;
      must_be_full = true;
      continue;
    }
    REQUIRE(d.shows(pages_of(f)));
    if (must_be_full) {
      REQUIRE(s == Shown::Full);
      REQUIRE(d.calls.size() == n + 1);
      REQUIRE(d.calls[n].region == kWholePanel);
      must_be_full = false;
    }
    if (s == Shown::Skipped) REQUIRE(d.calls.size() == n);
    partials += s == Shown::Partial;
    fulls += s == Shown::Full;
    skips += s == Shown::Skipped;
  }
  CHECK(d.invalid_writes == 0);
  // Every kind of outcome was exercised.
  CHECK(partials > 1000);
  CHECK(fulls > 100);
  CHECK(skips > 100);
  CHECK(fails > 100);
}

// ---- robustness: full refresh, promotion, repair (R4 step 3) -----------------------------------

TEST_CASE("panel: the periodic full refresh comes with the first frame after the period") {
  RecordingPanel d;
  ControlConfig cfg = kConfig;
  cfg.full_refresh_ms = 60000;
  PanelControl c(d, cfg);
  c.bring_up();
  REQUIRE(c.apply_power(UiBrightness::Dim));
  REQUIRE(show(c, pattern(1), 1000) == Shown::Full);  // after the wake: whole, at 1 s
  Framebuffer f = pattern(1);
  flip(f, 3, 3);
  CHECK(show(c, f, 30000) == Shown::Partial);
  CHECK(show(c, f, 60999) == Shown::Skipped);  // 59.999 s after the last whole write
  CHECK(show(c, f, 61000) == Shown::Full);     // due: even the same picture is rewritten whole
  CHECK(d.calls.back().region == kWholePanel);
  CHECK(show(c, f, 61001) == Shown::Skipped);  // the period starts again
  flip(f, 4, 4);
  CHECK(show(c, f, 120000) == Shown::Partial);
  flip(f, 5, 5);
  CHECK(show(c, f, 121000) == Shown::Full);  // due, and changed: whole
  CHECK(d.shows(pages_of(f)));
}

TEST_CASE("panel: a whole write for any reason restarts the refresh period; 0 = never") {
  RecordingPanel d;
  ControlConfig cfg = kConfig;
  cfg.full_refresh_ms = 60000;
  PanelControl c(d, cfg);
  c.bring_up();
  REQUIRE(c.apply_power(UiBrightness::Dim));
  REQUIRE(show(c, pattern(1), 0) == Shown::Full);
  d.fail_next = 1;
  Framebuffer f = pattern(1);
  flip(f, 9, 9);
  CHECK(show(c, f, 50000) == Shown::Failed);
  CHECK(show(c, f, 50001) == Shown::Full);     // after the failure
  CHECK(show(c, f, 100000) == Shown::Skipped);  // 50 s after that one, not 100 s after the first
  CHECK(show(c, f, 110001) == Shown::Full);

  RecordingPanel d2;
  PanelControl never(d2, kConfig);  // full_refresh_ms = 0
  never.bring_up();
  REQUIRE(never.apply_power(UiBrightness::Dim));
  REQUIRE(show(never, pattern(1), 0) == Shown::Full);
  CHECK(show(never, pattern(1), 24LL * 3600 * 1000) == Shown::Skipped);
}

TEST_CASE("panel: a rectangle of at least promote_permille of the panel goes out whole") {
  RecordingPanel d;
  ControlConfig cfg = kConfig;
  cfg.promote_permille = 750;  // 768 of 1024 bytes
  PanelControl c(d, cfg);
  lit_with(d, c, Framebuffer{});
  const auto change = [&](int pages, int cols) {
    Framebuffer f{};
    flip(f, 0, 0);
    flip(f, cols - 1, pages * 8 - 1);
    const Shown s = show(c, f);
    CHECK(d.shows(pages_of(f)));
    REQUIRE(show(c, Framebuffer{}) != Shown::Failed);  // back to dark (a rectangle again)
    return s;
  };
  CHECK(change(6, 128) == Shown::Full);     // 768 bytes
  CHECK(change(8, 96) == Shown::Full);      // 768
  CHECK(change(8, 95) == Shown::Partial);   // 760
  CHECK(change(5, 128) == Shown::Partial);  // 640
  CHECK(change(1, 1) == Shown::Partial);
}

TEST_CASE("panel: repair rewrites the whole panel with what it should show, only when unknown") {
  RecordingPanel d;
  PanelControl c(d, kConfig);
  lit_with(d, c, pattern(1));
  std::size_t n = d.calls.size();
  CHECK(c.repair(0) == Shown::Skipped);  // known: nothing to do
  CHECK(d.calls.size() == n);
  Framebuffer f = pattern(1);
  flip(f, 64, 32);
  d.fail_next = 1;
  CHECK(show(c, f) == Shown::Failed);
  CHECK_FALSE(d.shows(pages_of(f)));
  d.fail_next = 1;
  CHECK(c.repair(0) == Shown::Failed);
  CHECK_FALSE(c.content_known());
  n = d.calls.size();
  CHECK(c.repair(0) == Shown::Full);
  CHECK(d.calls.size() == n + 1);
  CHECK(d.calls[n].region == kWholePanel);
  CHECK(d.shows(pages_of(f)));  // the frame that failed, not the one before it
  CHECK(c.content_known());
  CHECK(c.traffic().bus_bytes == 1036);
}

// ---- the write size cap (the board's 257-byte I2C concatenation buffer) ------------------------

TEST_CASE("panel: with a write size cap no write is larger, and the oracle still holds under failures") {
  for (const int cap_bytes : {128, 256, 512}) {
    const auto cap = static_cast<std::uint16_t>(cap_bytes);
    std::uint32_t rng = 1234u + cap;
    const auto rnd = [&] {
      rng = rng * 1664525u + 1013904223u;
      return rng >> 8;
    };
    RecordingPanel d;
    d.max_write_bytes = cap;  // a larger write fails as on the board (-ENOSPC)
    ControlConfig cfg = kConfig;
    cfg.max_write_bytes = cap;
    // Whole-panel writes also while the content is known (refresh, promotion): a failure in one of
    // their later bands must make it unknown too.
    cfg.full_refresh_ms = 20000;
    cfg.promote_permille = 750;
    PanelControl c(d, cfg);
    c.bring_up();
    REQUIRE(c.content_known());
    CHECK(c.traffic().writes == 1024u / cap);  // the clear, in bands
    REQUIRE(c.apply_power(UiBrightness::Dim));
    d.fail_permille = 15;  // any call, any band
    d.fail_seed = cap;
    Framebuffer f{};
    bool must_be_full = true;
    int partials = 0, late_failures = 0;
    for (int step = 0; step < 4000; ++step) {
      if (rnd() % 10 < 8) {
        for (std::uint32_t k = rnd() % 6; k > 0; --k) flip(f, static_cast<int>(rnd() % 128), static_cast<int>(rnd() % 64));
      } else {
        for (auto& b : f) b = static_cast<std::uint8_t>(rnd());
      }
      const std::size_t n = d.calls.size();
      const Shown s = show(c, f, step * 1000);
      if (s == Shown::Failed) {
        must_be_full = true;
        REQUIRE(d.calls.back().rc != 0);  // it stopped at the failing write
        late_failures += d.calls.size() - n >= 2;
        continue;
      }
      REQUIRE(d.shows(pages_of(f)));
      partials += s == Shown::Partial;
      if (must_be_full) {
        REQUIRE(s == Shown::Full);
        int next = 0;  // the whole panel in full-width bands, top to bottom
        for (std::size_t i = n; i < d.calls.size(); ++i) {
          REQUIRE(d.calls[i].region.page0 == next);
          REQUIRE(d.calls[i].region.cols == 128);
          next += d.calls[i].region.pages;
        }
        REQUIRE(next == kPages);
        must_be_full = false;
      }
    }
    CHECK(partials > 1000);
    if (cap < 512) CHECK(late_failures >= 5);  // band 2 or later of a multi-band write failed
    CHECK(d.oversize_writes == 0);
    CHECK(d.invalid_writes == 0);
  }
}

// The review's gap: a failure in band 2, 3 or 4 of a whole-panel write (here one the content was
// known for: the refresh, or a promoted rectangle) and in band 2 of a large rectangle. Each must
// make the content unknown, so the next frame rewrites the whole panel, which then equals it.
TEST_CASE("panel: a failure in a later band of a multi-band write forces a whole rewrite") {
  const auto rig = [](RecordingPanel& d, PanelControl& c) {
    c.bring_up();
    REQUIRE(c.apply_power(UiBrightness::Dim));
    REQUIRE(show(c, pattern(1), 0) == Shown::Full);  // after the wake
    REQUIRE(c.content_known());
    REQUIRE(d.shows(pages_of(pattern(1))));
  };
  ControlConfig cfg = kConfig;
  cfg.max_write_bytes = 256;  // the board: a whole panel is 4 bands of 2 pages
  cfg.full_refresh_ms = 60000;
  cfg.promote_permille = 750;
  for (int band = 2; band <= 4; ++band) {
    for (const bool by_refresh : {true, false}) {
      RecordingPanel d;
      d.max_write_bytes = 256;
      PanelControl c(d, cfg);
      rig(d, c);
      Framebuffer f = pattern(1);
      std::int64_t at = 1000;
      if (by_refresh) {
        flip(f, 3, 3);  // a one-pixel change, but the refresh is due
        at = 60000;
      } else {
        f = pattern(2);  // changes everywhere: promoted to the whole panel
      }
      d.fail_at = band;
      const std::size_t n = d.calls.size();
      CHECK(show(c, f, at) == Shown::Failed);
      REQUIRE(d.calls.size() == n + static_cast<std::size_t>(band));  // stopped at the failing band
      CHECK(d.calls.back().region == Region{static_cast<std::uint8_t>(2 * (band - 1)), 2, 0, 128});
      CHECK_FALSE(c.content_known());
      // The next frame differs by one pixel only: still the whole panel, in 4 bands.
      flip(f, 100, 60);
      const std::size_t m = d.calls.size();
      CHECK(show(c, f, at + 1000) == Shown::Full);
      CHECK(d.calls.size() == m + 4);
      CHECK(d.shows(pages_of(f)));
      CHECK(c.content_known());
    }
  }
  // Band 2 of a large rectangle: 6 pages x 100 columns (600 B < 75 %), 3 bands of 2 pages.
  RecordingPanel d;
  d.max_write_bytes = 256;
  PanelControl c(d, cfg);
  rig(d, c);
  Framebuffer f = pattern(1);
  flip(f, 10, 8);    // page 1, column 10
  flip(f, 109, 55);  // page 6, column 109
  d.fail_at = 2;
  const std::size_t n = d.calls.size();
  CHECK(show(c, f, 1000) == Shown::Failed);
  REQUIRE(d.calls.size() == n + 2);
  CHECK(d.calls[n].region == Region{1, 2, 10, 100});
  CHECK(d.calls[n + 1].region == Region{3, 2, 10, 100});
  CHECK_FALSE(c.content_known());
  flip(f, 50, 30);
  const std::size_t m = d.calls.size();
  CHECK(show(c, f, 2000) == Shown::Full);
  CHECK(d.calls.size() == m + 4);
  CHECK(d.shows(pages_of(f)));
}

// The cap is clamped to one page row (a band is at least one page of the rectangle's width) and
// to a frame: no write ever exceeds the clamped cap, at the boundary values.
TEST_CASE("panel: the write size cap is clamped to 128 .. 1024 bytes") {
  struct Case {
    std::uint16_t asked;
    std::size_t effective;
  };
  for (const Case k : {Case{0, 128}, Case{1, 128}, Case{127, 128}, Case{128, 128}, Case{129, 128},
                       Case{255, 255}, Case{256, 256}, Case{1023, 1023}, Case{1024, 1024}, Case{1025, 1024},
                       Case{65535, 1024}}) {
    RecordingPanel d;
    d.max_write_bytes = k.effective;  // a write above the clamped cap would fail and be counted
    ControlConfig cfg = kConfig;
    cfg.max_write_bytes = k.asked;
    PanelControl c(d, cfg);
    c.bring_up();
    REQUIRE(c.content_known());
    const std::size_t per = k.effective / 128;
    CHECK(c.traffic().writes == (8 + per - 1) / per);  // the clear in bands of whole pages
    REQUIRE(c.apply_power(UiBrightness::Dim));
    for (std::uint32_t i = 1; i <= 30; ++i) {
      Framebuffer f = pattern(i);
      if (i % 2 == 0) {
        f = pattern(i - 1);
        flip(f, static_cast<int>(i * 3), static_cast<int>(i * 2));
      }
      REQUIRE(show(c, f) != Shown::Failed);
      REQUIRE(d.shows(pages_of(f)));
    }
    CHECK(d.oversize_writes == 0);
    for (const auto& call : d.calls)
      if (call.op == RecordingPanel::Op::Write) CHECK(call.region.bytes() <= k.effective);
  }
}
