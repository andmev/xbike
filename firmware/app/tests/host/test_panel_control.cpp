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
  CHECK_FALSE(c.content_known());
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
  CHECK(c.content_known());  // blanking keeps the RAM
  REQUIRE(c.apply_power(UiBrightness::Full));
  CHECK_FALSE(c.content_known());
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
