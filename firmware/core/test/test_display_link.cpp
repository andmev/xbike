// DisplayLink: what the display adapter is told (docs/firmware-architecture.md 3.2, 5.4).
#include "third_party/doctest.h"
#include "xbike/display_link.h"
#include "xbike/screen_render.h"

using namespace xbike;

namespace {

UiView ride(UiBrightness b, std::uint8_t level = 8) {
  UiView v;
  v.screen = UiScreen::Ride;
  v.brightness = b;
  v.level = level;
  return v;
}

UiResult changed() {
  UiResult r;
  r.view_changed = true;
  return r;
}

}  // namespace

TEST_CASE("display_link: power first, then the frame; nothing again until something changes") {
  DisplayLink d;
  CommandQueue q;
  d.note(changed());
  d.flush(ride(UiBrightness::Full), q);
  REQUIRE(q.size() == 2);
  CHECK(q[0].type == CommandType::DisplayPower);
  CHECK(q[0].display_power.level == UiBrightness::Full);
  CHECK(q[1].type == CommandType::DisplayFrame);
  Framebuffer want{};
  render(ride(UiBrightness::Full), want);
  CHECK(d.framebuffer() == want);
  CHECK(d.told() == UiBrightness::Full);
  q.clear();
  d.flush(ride(UiBrightness::Full), q);
  CHECK(q.size() == 0);
  // Dimming alone is a power command; a changed picture is a frame.
  d.flush(ride(UiBrightness::Dim), q);
  REQUIRE(q.size() == 1);
  CHECK(q[0].display_power.level == UiBrightness::Dim);
  q.clear();
  d.note(UiResult{});
  d.note(changed());
  d.note(UiResult{});
  d.flush(ride(UiBrightness::Dim, 9), q);
  REQUIRE(q.size() == 1);
  CHECK(q[0].type == CommandType::DisplayFrame);
}

TEST_CASE("display_link: no frame for an Off view; power_off only when the panel may be lit") {
  DisplayLink d;
  CommandQueue q;
  d.note(changed());
  d.flush(UiView{}, q);  // Off, as the panel already is
  CHECK(q.size() == 0);
  d.power_off(q);
  CHECK(q.size() == 0);
  d.flush(ride(UiBrightness::Dim), q);  // the earlier change does not linger: no frame
  REQUIRE(q.size() == 1);
  CHECK(q[0].type == CommandType::DisplayPower);
  q.clear();
  d.power_off(q);
  REQUIRE(q.size() == 1);
  CHECK(q[0].display_power.level == UiBrightness::Off);
  CHECK(d.told() == UiBrightness::Off);
}

TEST_CASE("display_link: what does not fit the queue is sent with the next flush") {
  DisplayLink d;
  CommandQueue q(1);
  q.push(Command::of(AdvStop{}));  // the queue is full
  d.note(changed());
  d.flush(ride(UiBrightness::Full), q);
  CHECK(q.size() == 1);
  CHECK(q.overflows() == 2);
  CHECK(d.told() == UiBrightness::Off);  // nothing was sent, nothing assumed
  q.clear();
  d.flush(ride(UiBrightness::Full), q);  // room for one: the power
  REQUIRE(q.size() == 1);
  CHECK(q[0].type == CommandType::DisplayPower);
  q.clear();
  d.flush(ride(UiBrightness::Full), q);  // then the frame that was still owed
  REQUIRE(q.size() == 1);
  CHECK(q[0].type == CommandType::DisplayFrame);
  q.clear();
  d.flush(ride(UiBrightness::Full), q);
  CHECK(q.size() == 0);
}

// Mutation campaign: power_off reports whether the panel has really been told Off (D14: the
// bootloader waits for it), and returns true at once when it already was.
TEST_CASE("display_link: power_off on a full queue is not done and is tried again") {
  DisplayLink d;
  CommandQueue q;
  d.flush(ride(UiBrightness::Full), q);
  REQUIRE(d.told() == UiBrightness::Full);
  CommandQueue full(0);
  CHECK_FALSE(d.power_off(full));
  CHECK(d.told() == UiBrightness::Full);
  CHECK(full.overflows() == 1);
  q.clear();
  CHECK(d.power_off(q));
  CHECK(q.size() == 1);
  CHECK(d.told() == UiBrightness::Off);
  CHECK(d.power_off(full));  // already Off: nothing to send, nothing dropped
  CHECK(full.overflows() == 1);
}
