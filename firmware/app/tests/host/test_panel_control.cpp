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
