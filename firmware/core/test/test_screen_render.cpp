// screen_render: golden images, alignment, shift and garbage-input safety.
//
// Golden images: every view in `golden_views()` is compared with test/data/screens/<name>.pbm (binary PBM, P4:
// the framebuffer bytes as they are). After an intended change of the look, set XBIKE_UPDATE_GOLDEN=1 to rewrite
// the references instead of comparing (the test then fails on purpose), review them with tools/fw/pbm_to_png.py
// (docs/screens.png) and rerun without it. The variable is ignored when CI is set.
// The cost of a frame is counted by drawing it once more on a Canvas that counts pixel writes.
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "third_party/doctest.h"
#include "../src/screen_draw.h"
#include "../src/screen_font.h"
#include "xbike/screen_render.h"

using namespace xbike;

namespace {

// Pixel writes of the most expensive frame: golden "prompt_worst_case" (the lit level block, then the most
// pixels every number can light): 4 248 with typeface A (3 735 from R5, 6 129 before). The bound leaves a little room.
constexpr std::uint32_t kMaxPixelWrites = 4500;

struct Frame {
  Framebuffer fb{};
  std::uint32_t writes = 0;
};

class CountingCanvas : public Canvas {
 public:
  using Canvas::Canvas;
  std::uint32_t writes = 0;

 protected:
  void on_fill(int pixels) override { writes += static_cast<std::uint32_t>(pixels); }
};

// Pixel writes `render` makes for `v` after its clear.
std::uint32_t cost(const UiView& v) {
  Framebuffer scratch{};
  CountingCanvas c(scratch, clamped_shift(v.shift_x), clamped_shift(v.shift_y));
  draw_screen(v, c);
  return c.writes;
}

Frame draw(const UiView& v) {
  Frame f;
  render(v, f.fb);
  f.writes = cost(v);
  return f;
}

bool lit(const Framebuffer& fb, int x, int y) {
  return (fb[static_cast<std::size_t>(y * (kDisplayWidth / 8) + x / 8)] >> (7 - x % 8)) & 1u;
}

int lit_count(const Framebuffer& fb) {
  int n = 0;
  for (int y = 0; y < kDisplayHeight; ++y)
    for (int x = 0; x < kDisplayWidth; ++x) n += lit(fb, x, y) ? 1 : 0;
  return n;
}

// Every pixel lit in `a` is lit in `b`.
bool subset(const Framebuffer& a, const Framebuffer& b) {
  for (std::size_t i = 0; i < a.size(); ++i)
    if ((a[i] & ~b[i]) != 0) return false;
  return true;
}

UiView ride() {
  UiView v;
  v.screen = UiScreen::Ride;
  v.brightness = UiBrightness::Full;
  v.level = 8;
  v.cadence_rpm = 85;
  v.power_w = 152;
  v.power_valid = true;
  v.battery_percent = 76;
  v.ble_connected = true;
  return v;
}

UiView info() {
  UiView v = ride();
  v.screen = UiScreen::Info;
  const char version[] = "0.3.0-dev";
  std::memcpy(v.fw_version.data(), version, sizeof(version));
  v.battery_mv = 3912;
  v.reset_reason = 4;
  v.address_tail = 0x3C7A;
  return v;
}

struct Named {
  std::string name;
  UiView view;
};

template <typename Edit>
Named named(const char* name, UiView v, Edit edit) {
  edit(v);
  return {name, v};
}

std::vector<Named> golden_views() {
  const auto same = [](UiView&) {};
  return {
      named("ride", ride(), same),
      named("ride_level_0", ride(), [](UiView& v) { v.level = 0; }),
      named("ride_level_1", ride(), [](UiView& v) { v.level = 1; }),
      named("ride_level_9", ride(), [](UiView& v) { v.level = 9; }),
      named("ride_level_10", ride(), [](UiView& v) { v.level = 10; }),
      named("ride_level_16", ride(), [](UiView& v) { v.level = 16; }),
      named("ride_cadence_0", ride(), [](UiView& v) { v.cadence_rpm = 0; }),
      named("ride_cadence_99", ride(), [](UiView& v) { v.cadence_rpm = 99; }),
      named("ride_cadence_100", ride(), [](UiView& v) { v.cadence_rpm = 100; }),
      named("ride_cadence_199", ride(), [](UiView& v) { v.cadence_rpm = 199; }),
      named("ride_power_0", ride(), [](UiView& v) { v.power_w = 0; }),
      named("ride_power_99", ride(), [](UiView& v) { v.power_w = 99; }),
      named("ride_power_100", ride(), [](UiView& v) { v.power_w = 100; }),
      named("ride_power_999", ride(), [](UiView& v) { v.power_w = 999; }),
      named("ride_power_invalid", ride(), [](UiView& v) { v.power_valid = false; }),
      named("ride_safe_mode", ride(), [](UiView& v) { v.safe_mode = true; }),
      named("ride_battery_0", ride(), [](UiView& v) { v.battery_percent = 0; }),
      named("ride_battery_50", ride(), [](UiView& v) { v.battery_percent = 50; }),
      named("ride_battery_5", ride(), [](UiView& v) { v.battery_percent = 5; }),    // 0.6 of 12 columns: 1
      named("ride_battery_96", ride(), [](UiView& v) { v.battery_percent = 96; }),  // 11.52 of 12 columns: 12
      named("ride_battery_100", ride(), [](UiView& v) { v.battery_percent = 100; }),
      named("ride_battery_0_charging", ride(), [](UiView& v) { v.battery_percent = 0; v.charging = true; }),
      named("ride_battery_50_charging", ride(), [](UiView& v) { v.battery_percent = 50; v.charging = true; }),
      named("ride_battery_100_charging", ride(), [](UiView& v) { v.battery_percent = 100; v.charging = true; }),
      named("ride_not_connected", ride(), [](UiView& v) { v.ble_connected = false; }),
      named("ride_shift_1_1", ride(), [](UiView& v) { v.shift_x = 1; v.shift_y = 1; }),
      named("prompt", ride(), [](UiView& v) { v.screen = UiScreen::LevelPrompt; }),
      named("prompt_level_0", ride(), [](UiView& v) { v.screen = UiScreen::LevelPrompt; v.level = 0; }),
      named("prompt_level_16", ride(), [](UiView& v) { v.screen = UiScreen::LevelPrompt; v.level = 16; }),
      named("prompt_shift_1_1", ride(),
            [](UiView& v) { v.screen = UiScreen::LevelPrompt; v.shift_x = 1; v.shift_y = 1; }),
      named("prompt_worst_case", ride(),
            [](UiView& v) {
              v.screen = UiScreen::LevelPrompt;
              v.level = 16;
              v.cadence_rpm = 888;  // beyond 250 rpm, but the most segments a cadence can light
              v.power_w = 888;
              v.battery_percent = 100;
              v.charging = true;
              v.ble_connected = false;
            }),
      named("check_level", ride(), [](UiView& v) { v.screen = UiScreen::CheckLevel; }),
      named("check_level_16", ride(), [](UiView& v) { v.screen = UiScreen::CheckLevel; v.level = 16; }),
      named("low_battery", ride(), [](UiView& v) { v.screen = UiScreen::LowBattery; v.battery_percent = 5; }),
      named("info", info(), same),
      named("info_countdown", info(), [](UiView& v) { v.bootloader_countdown_s = 5; }),
      named("info_countdown_1", info(), [](UiView& v) { v.bootloader_countdown_s = 1; }),
      named("info_countdown_9", info(), [](UiView& v) { v.bootloader_countdown_s = 9; }),
      named("off", ride(), [](UiView& v) { v.screen = UiScreen::Off; }),
      // R5: the dimmed ride (same pixels; the contact sheet shows it dimmed), the boot mark's frames, the
      // "connected" confirmation's frames, and the prompts' other states.
      named("ride_dim", ride(), [](UiView& v) { v.brightness = UiBrightness::Dim; }),
      named("ride_charging_not_connected", ride(), [](UiView& v) { v.charging = true; v.ble_connected = false; }),
      named("boot_0", ride(), [](UiView& v) { v.screen = UiScreen::Boot; v.brightness = UiBrightness::Dim; }),
      named("boot_1", ride(), [](UiView& v) { v.screen = UiScreen::Boot; v.boot_step = 1; }),
      named("boot_2", ride(), [](UiView& v) { v.screen = UiScreen::Boot; v.boot_step = 2; }),
      named("boot_3", ride(), [](UiView& v) { v.screen = UiScreen::Boot; v.boot_step = 3; }),
      named("ride_connected_1", ride(), [](UiView& v) { v.connected_step = 1; }),
      named("ride_connected_2", ride(), [](UiView& v) { v.connected_step = 2; }),
      named("prompt_connected_2", ride(), [](UiView& v) { v.screen = UiScreen::LevelPrompt; v.connected_step = 2; }),
      named("check_level_0", ride(), [](UiView& v) { v.screen = UiScreen::CheckLevel; v.level = 0; v.power_valid = false; }),
      named("low_battery_0", ride(), [](UiView& v) { v.screen = UiScreen::LowBattery; v.battery_percent = 0; }),
      named("low_battery_100", ride(), [](UiView& v) { v.screen = UiScreen::LowBattery; v.battery_percent = 100; }),
      // FW3.18: the open 4 in both numeral sizes (level large; cadence and power medium).
      named("ride_fours", ride(), [](UiView& v) { v.level = 4; v.cadence_rpm = 44; v.power_w = 144; }),
      named("prompt_level_4", ride(), [](UiView& v) { v.screen = UiScreen::LevelPrompt; v.level = 4; }),
      // FW3.14: the celebration, one image per picture (steps 0 to 3: rise, up, then the two that alternate).
      named("celebrate_0", ride(), [](UiView& v) { v.screen = UiScreen::Celebrate; }),
      named("celebrate_1", ride(), [](UiView& v) { v.screen = UiScreen::Celebrate; v.celebrate_step = 1; }),
      named("celebrate_2", ride(), [](UiView& v) { v.screen = UiScreen::Celebrate; v.celebrate_step = 2; }),
      named("celebrate_3", ride(), [](UiView& v) { v.screen = UiScreen::Celebrate; v.celebrate_step = 3; }),
  };
}

std::string golden_path(const std::string& name) {
  return std::string(XBIKE_TEST_DATA_DIR "/screens/") + name + ".pbm";
}

constexpr char kPbmHeader[] = "P4\n128 64\n";

bool write_pbm(const std::string& path, const Framebuffer& fb) {
  std::FILE* f = std::fopen(path.c_str(), "wb");
  if (f == nullptr) return false;
  const bool ok = std::fputs(kPbmHeader, f) >= 0 && std::fwrite(fb.data(), 1, fb.size(), f) == fb.size();
  return std::fclose(f) == 0 && ok;
}

bool read_pbm(const std::string& path, Framebuffer& fb) {
  std::FILE* f = std::fopen(path.c_str(), "rb");
  if (f == nullptr) return false;
  char header[sizeof(kPbmHeader) - 1];
  const bool ok = std::fread(header, 1, sizeof(header), f) == sizeof(header) &&
                  std::memcmp(header, kPbmHeader, sizeof(header)) == 0 &&
                  std::fread(fb.data(), 1, fb.size(), f) == fb.size();
  std::fclose(f);
  return ok;
}

// The first differing row as two strings of '#' and '.', for a readable failure.
std::string first_difference(const Framebuffer& want, const Framebuffer& got) {
  for (int y = 0; y < kDisplayHeight; ++y) {
    std::string a, b;
    for (int x = 0; x < kDisplayWidth; ++x) {
      a += lit(want, x, y) ? '#' : '.';
      b += lit(got, x, y) ? '#' : '.';
    }
    if (a != b) return "row " + std::to_string(y) + "\nwant " + a + "\ngot  " + b;
  }
  return {};
}

// Small deterministic generator for the garbage-input test.
struct Lcg {
  std::uint32_t state;
  std::uint32_t next() {
    state = state * 1664525u + 1013904223u;
    return state >> 8;
  }
  template <typename T>
  T any() {
    return static_cast<T>(next());
  }
};

}  // namespace

TEST_CASE("screen_render: every screen matches its golden image") {
  const char* env = std::getenv("XBIKE_UPDATE_GOLDEN");
  const bool update = env != nullptr && std::strcmp(env, "1") == 0 && std::getenv("CI") == nullptr;
  std::uint32_t worst = 0;
  for (const Named& n : golden_views()) {
    CAPTURE(n.name);
    const Frame got = draw(n.view);
    CHECK(got.writes <= kMaxPixelWrites);
    worst = std::max(worst, got.writes);
    if (update) {
      CHECK(write_pbm(golden_path(n.name), got.fb));
      continue;
    }
    Framebuffer want{};
    REQUIRE_MESSAGE(read_pbm(golden_path(n.name), want), "missing reference; run with XBIKE_UPDATE_GOLDEN=1");
    const std::string diff = first_difference(want, got.fb);
    CHECK_MESSAGE(diff.empty(), diff);
  }
  MESSAGE("worst pixel writes over the golden views: " << worst);
  if (update) FAIL_CHECK("golden images rewritten; review them and rerun without XBIKE_UPDATE_GOLDEN");
}

TEST_CASE("screen_render: Off is all dark and costs nothing") {
  UiView v = ride();
  v.screen = UiScreen::Off;
  Framebuffer fb;
  fb.fill(0xFF);  // the previous frame is cleared
  render(v, fb);
  CHECK(lit_count(fb) == 0);
  CHECK(cost(v) == 0);
}

TEST_CASE("screen_render: the offset moves the whole picture by one pixel and never cuts it") {
  for (const Named& n : golden_views()) {
    CAPTURE(n.name);
    UiView base = n.view;
    base.shift_x = 0;
    base.shift_y = 0;
    const Frame f0 = draw(base);
    for (int dx = 0; dx <= 1; ++dx) {
      for (int dy = 0; dy <= 1; ++dy) {
        UiView moved = base;
        moved.shift_x = static_cast<std::uint8_t>(dx);
        moved.shift_y = static_cast<std::uint8_t>(dy);
        const Frame f1 = draw(moved);
        CHECK(lit_count(f1.fb) == lit_count(f0.fb));  // nothing lost at the edge
        bool same = true;
        for (int y = 0; y + dy < kDisplayHeight; ++y)
          for (int x = 0; x + dx < kDisplayWidth; ++x) same = same && lit(f0.fb, x, y) == lit(f1.fb, x + dx, y + dy);
        CHECK(same);
      }
    }
  }
}

TEST_CASE("screen_render: an offset above 1 is drawn as 1") {
  UiView v = ride();
  v.shift_x = 1;
  v.shift_y = 1;
  UiView big = v;
  big.shift_x = 200;
  big.shift_y = 255;
  CHECK(draw(v).fb == draw(big).fb);
}

TEST_CASE("screen_render: cadence and power are right-aligned, the level left-aligned; digits never move") {
  // Cadence and power keep the shorter value's digits where they were as values grow: 9 within 99, 99 within
  // 199. The level is left-aligned under its caption: its first digit stays (1 within 11 and 16).
  const auto with = [](void (*edit)(UiView&)) {
    UiView v = ride();
    edit(v);
    return draw(v).fb;
  };
  CHECK(subset(with([](UiView& v) { v.level = 1; }), with([](UiView& v) { v.level = 11; })));
  CHECK(subset(with([](UiView& v) { v.level = 1; }), with([](UiView& v) { v.level = 16; })));
  CHECK(subset(with([](UiView& v) { v.cadence_rpm = 9; }), with([](UiView& v) { v.cadence_rpm = 99; })));
  CHECK(subset(with([](UiView& v) { v.cadence_rpm = 99; }), with([](UiView& v) { v.cadence_rpm = 199; })));
  CHECK(subset(with([](UiView& v) { v.power_w = 9; }), with([](UiView& v) { v.power_w = 99; })));
  CHECK(subset(with([](UiView& v) { v.power_w = 99; }), with([](UiView& v) { v.power_w = 999; })));
}

TEST_CASE("screen_render: values that cannot be shown are drawn as -- or clamped") {
  const auto frame = [](void (*edit)(UiView&)) {
    UiView v = ride();
    edit(v);
    return draw(v).fb;
  };
  const Framebuffer no_level = frame([](UiView& v) { v.level = 0; });
  CHECK(frame([](UiView& v) { v.level = 17; }) == no_level);
  CHECK(frame([](UiView& v) { v.level = 200; }) == no_level);
  CHECK(frame([](UiView& v) { v.level = 1; }) != no_level);

  const Framebuffer no_power = frame([](UiView& v) { v.power_valid = false; });
  CHECK(frame([](UiView& v) { v.power_w = 1000; }) == no_power);
  CHECK(frame([](UiView& v) { v.power_w = 65535; }) == no_power);
  CHECK(frame([](UiView& v) { v.power_w = 0; }) != no_power);
  CHECK(frame([](UiView& v) { v.safe_mode = true; }) != no_power);
  CHECK(frame([](UiView& v) { v.safe_mode = true; v.power_valid = false; }) ==
        frame([](UiView& v) { v.safe_mode = true; }));

  const Framebuffer no_cadence = frame([](UiView& v) { v.cadence_rpm = 1000; });
  CHECK(frame([](UiView& v) { v.cadence_rpm = 65535; }) == no_cadence);
  CHECK(frame([](UiView& v) { v.cadence_rpm = 999; }) != no_cadence);

  CHECK(frame([](UiView& v) { v.battery_percent = 255; }) == frame([](UiView& v) { v.battery_percent = 100; }));
}

TEST_CASE("screen_render: the battery fill grows with the percentage") {
  int previous = -1;
  for (int p = 0; p <= 100; p += 10) {
    UiView v = ride();
    v.battery_percent = static_cast<std::uint8_t>(p);
    const int n = lit_count(draw(v).fb);
    CHECK(n >= previous);
    previous = n;
  }
  UiView empty = ride();
  empty.battery_percent = 0;
  UiView full = ride();
  full.battery_percent = 100;
  CHECK(lit_count(draw(full).fb) > lit_count(draw(empty).fb));
}

TEST_CASE("screen_render: Info text handles a version without NUL and the countdown") {
  UiView v = info();
  v.fw_version.fill('W');  // 16 characters, no terminator
  const Frame cut = draw(v);
  CHECK(cut.writes <= kMaxPixelWrites);
  CHECK(lit_count(cut.fb) > lit_count(draw(info()).fb));

  UiView lower = info();
  const char version[] = "0.3.0-dev";
  const char upper[] = "0.3.0-DEV";
  std::memcpy(lower.fw_version.data(), version, sizeof(version));
  UiView shout = info();
  std::memcpy(shout.fw_version.data(), upper, sizeof(upper));
  CHECK(draw(lower).fb == draw(shout).fb);  // lower case is drawn as upper case

  UiView odd = info();
  const char strange[] = "~\x7f\xff";
  std::memcpy(odd.fw_version.data(), strange, sizeof(strange));
  UiView question = info();
  std::memcpy(question.fw_version.data(), "???", 4);
  CHECK(draw(odd).fb == draw(question).fb);  // characters the font lacks are drawn as '?'

  // "UPDATE IN 10" would not fit: anything above 9 is drawn as 9 (the golden images show 1, 5 and 9).
  UiView nine = info();
  nine.bootloader_countdown_s = 9;
  for (int s : {10, 255}) {
    UiView more = info();
    more.bootloader_countdown_s = static_cast<std::uint8_t>(s);
    CHECK(draw(more).fb == draw(nine).fb);
  }

  UiView counting = info();
  counting.bootloader_countdown_s = 255;
  counting.battery_mv = 65535;
  counting.reset_reason = 255;
  CHECK(draw(counting).writes <= kMaxPixelWrites);
}

TEST_CASE("screen_render: thousands of garbage views stay inside the buffer and the bound") {
  // Guard bytes around the buffer catch a write that ASan would not (same object); ASan catches the rest.
  struct Guarded {
    std::array<std::uint8_t, 64> before;
    Framebuffer fb;
    std::array<std::uint8_t, 64> after;
  } g{};
  g.before.fill(0xA5);
  g.after.fill(0xA5);
  Lcg rng{12345};
  std::uint32_t worst = 0;
  for (int i = 0; i < 5000; ++i) {
    UiView v;
    v.screen = static_cast<UiScreen>(rng.next() % 9);  // includes values outside the enum
    v.celebrate_step = rng.any<std::uint8_t>() % 12;    // and steps beyond the last
    v.level = rng.any<std::uint8_t>();
    v.cadence_rpm = rng.any<std::uint16_t>();
    v.power_w = rng.any<std::uint16_t>();
    v.power_valid = (rng.next() & 1u) != 0;
    v.safe_mode = (rng.next() & 3u) == 0;
    v.battery_percent = rng.any<std::uint8_t>();
    v.charging = (rng.next() & 1u) != 0;
    v.ble_connected = (rng.next() & 1u) != 0;
    v.shift_x = rng.any<std::uint8_t>() % 4;
    v.shift_y = rng.any<std::uint8_t>() % 4;
    for (char& ch : v.fw_version) ch = rng.any<char>();
    v.battery_mv = rng.any<std::uint16_t>();
    v.reset_reason = rng.any<std::uint8_t>();
    v.address_tail = rng.any<std::uint16_t>();
    v.bootloader_countdown_s = rng.any<std::uint8_t>();
    render(v, g.fb);
    worst = std::max(worst, cost(v));
  }
  for (std::uint8_t b : g.before) CHECK(b == 0xA5);
  for (std::uint8_t b : g.after) CHECK(b == 0xA5);
  MESSAGE("worst pixel writes over the random views: " << worst);
  CHECK(worst <= kMaxPixelWrites);
}

// ---- Properties of the layout (R5) ------------------------------------------------------------------------------

namespace {

struct Box {
  int x0 = kDisplayWidth, y0 = kDisplayHeight, x1 = -1, y1 = -1;  // inclusive; empty when x1 < x0
  bool empty() const { return x1 < x0; }
};

Box lit_box(const Framebuffer& fb) {
  Box b;
  for (int y = 0; y < kDisplayHeight; ++y)
    for (int x = 0; x < kDisplayWidth; ++x)
      if (lit(fb, x, y)) {
        b.x0 = std::min(b.x0, x);
        b.y0 = std::min(b.y0, y);
        b.x1 = std::max(b.x1, x);
        b.y1 = std::max(b.y1, y);
      }
  return b;
}

bool inside(const Box& b, const Rect& r) {
  return b.empty() || (b.x0 >= r.x && b.y0 >= r.y && b.x1 < r.x + r.w && b.y1 < r.y + r.h);
}

bool overlap(const Rect& a, const Rect& b) {
  return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

Framebuffer value_alone(Part p, int value, int shift = 0) {
  Framebuffer fb{};
  Canvas c(fb, shift, shift);
  draw_value(c, p, value);
  return fb;
}

// What the panel adapter sends for a change from `a` to `b`: one rectangle over every changed byte of the
// controller's layout (8-row pages x columns), in bytes of pixel data.
int changed_rect_bytes(const Framebuffer& a, const Framebuffer& b) {
  int p0 = 8, p1 = -1, c0 = kDisplayWidth, c1 = -1;
  for (int page = 0; page < kDisplayHeight / 8; ++page)
    for (int x = 0; x < kDisplayWidth; ++x)
      for (int y = page * 8; y < page * 8 + 8; ++y)
        if (lit(a, x, y) != lit(b, x, y)) {
          p0 = std::min(p0, page);
          p1 = std::max(p1, page);
          c0 = std::min(c0, x);
          c1 = std::max(c1, x);
        }
  return p1 < p0 ? 0 : (p1 - p0 + 1) * (c1 - c0 + 1);
}

constexpr Part kParts[] = {Part::Caption, Part::Status, Part::Level, Part::Cadence,
                           Part::CadenceUnit, Part::Power, Part::PowerUnit};

Box lit_box_in(const Framebuffer& fb, const Rect& region);

}  // namespace

TEST_CASE("screen_render: the ride screen's parts lie in the design area, two columns in, and never overlap") {
  // The caption and the status marks share the caption band: a long caption ("CHECK LEVEL") reaches into the room
  // the confirmation's word takes after a short one; the next test shows they never meet on one screen.
  const auto shares_band = [](Part a, Part b) {
    return (a == Part::Caption && b == Part::Status) || (a == Part::Status && b == Part::Caption);
  };
  for (Part a : kParts) {
    const Rect r = part_rect(a);
    CAPTURE(static_cast<int>(a));
    CHECK(r.x >= 2);
    CHECK(r.y >= 0);
    CHECK(r.x + r.w <= kDesignArea.w - 2);  // the same margin at the right as at the left
    CHECK(r.y + r.h <= kDesignArea.h);
    for (Part b : kParts) {
      if (a != b && !shares_band(a, b)) CHECK_FALSE(overlap(r, part_rect(b)));
    }
  }
}

TEST_CASE("screen_render: the status marks and the confirmation keep a word space clear of every caption") {
  // DECISION (screen_render.cpp): "CONNECTED" only where it clears the caption by a word space; after "CHECK LEVEL"
  // the check alone at the right margin. On every screen with the caption band and at every step of the
  // confirmation, the caption's pixels are untouched and the first status pixel is at least 6 columns after it.
  for (UiScreen screen : {UiScreen::Ride, UiScreen::LevelPrompt, UiScreen::CheckLevel}) {
    UiView quiet = ride();
    quiet.screen = screen;
    const Framebuffer alone = draw(quiet).fb;
    const Box caption = lit_box_in(alone, {0, 0, 90, 8});
    REQUIRE_FALSE(caption.empty());
    for (bool charging : {false, true}) {
      for (std::uint8_t step = 0; step <= kConnectedSteps; ++step) {
        UiView v = quiet;
        v.charging = charging;
        v.connected_step = step;
        const Framebuffer fb = draw(v).fb;
        CAPTURE(static_cast<int>(screen));
        CAPTURE(static_cast<int>(step));
        bool caption_kept = true;
        for (int y = 0; y < 9; ++y)
          for (int x = 0; x <= caption.x1; ++x) caption_kept = caption_kept && lit(fb, x, y) == lit(alone, x, y);
        CHECK(caption_kept);
        const Box status = lit_box_in(fb, {caption.x1 + 1, 0, kDisplayWidth - caption.x1 - 1, 9});
        REQUIRE_FALSE(status.empty());
        CHECK(status.x0 - caption.x1 - 1 >= 6);
        CHECK(inside(status, part_rect(Part::Status)));
      }
    }
  }
  // The word appears where it fits: after "LEVEL" and "LEVEL?", not after "CHECK LEVEL" (the check alone, which
  // covers fewer pixels).
  UiView prompt = ride();
  prompt.screen = UiScreen::LevelPrompt;
  prompt.connected_step = kConnectedSteps;
  UiView check = prompt;
  check.screen = UiScreen::CheckLevel;
  CHECK(lit_box_in(draw(prompt).fb, {45, 0, 82, 9}).x1 - lit_box_in(draw(prompt).fb, {45, 0, 82, 9}).x0 > 60);
  CHECK(lit_box_in(draw(check).fb, {80, 0, 47, 9}).x1 - lit_box_in(draw(check).fb, {80, 0, 47, 9}).x0 < 7);
}

// draw_value() draws numbers into the three value parts only; asked for a label part it draws nothing (the
// partial redraw asks per part, and a label must never get digits over it).
TEST_CASE("screen_render: draw_value draws nothing for a part that holds no value") {
  for (Part p : {Part::Caption, Part::Status, Part::CadenceUnit, Part::PowerUnit, Part::kCount}) {
    CAPTURE(static_cast<int>(p));
    CHECK(lit_count(value_alone(p, 88)) == 0);
  }
  CHECK(lit_count(value_alone(Part::Level, 8)) > 0);
}

TEST_CASE("screen_render: every level 1..16, cadence and power 0..999 fits its part, nothing clipped") {
  for (int v = -1; v <= 17; ++v) {
    CAPTURE(v);
    CHECK(inside(lit_box(value_alone(Part::Level, v)), part_rect(Part::Level)));
  }
  for (Part p : {Part::Cadence, Part::Power}) {
    for (int v = -1; v <= 1000; ++v) {
      CAPTURE(v);
      const Framebuffer fb = value_alone(p, v);
      CHECK(inside(lit_box(fb), part_rect(p)));
      // Moved by the burn-in offset, every pixel is still on the panel.
      CHECK(lit_count(value_alone(p, v, kMaxShift)) == lit_count(fb));
    }
  }
  // Each whole screen, at every value and both offsets, loses nothing at the edge.
  for (int v = 0; v <= 999; v += 7) {
    UiView a = ride();
    a.cadence_rpm = static_cast<std::uint16_t>(v);
    a.power_w = static_cast<std::uint16_t>(999 - v);
    a.level = static_cast<std::uint8_t>(1 + v % 16);
    for (UiScreen screen : {UiScreen::Ride, UiScreen::LevelPrompt, UiScreen::CheckLevel}) {
      a.screen = screen;
      UiView b = a;
      b.shift_x = 1;
      b.shift_y = 1;
      CHECK(lit_count(draw(a).fb) == lit_count(draw(b).fb));
    }
  }
}

TEST_CASE("screen_render: numerals are tabular: one advance per face, a digit's pixels independent of its neighbours") {
  for (const font::Face* face : {&font::kLarge, &font::kMedium}) {
    const int width = font::glyph(*face, '0').width;
    for (char d = '0'; d <= '9'; ++d) CHECK(font::glyph(*face, d).width == width);
    CHECK(font::glyph(*face, '-').width == width);
  }
  // The units digit of cadence and power looks the same whatever the tens and hundreds are.
  const Rect units{part_rect(Part::Cadence).x + part_rect(Part::Cadence).w - font::glyph(font::kMedium, '0').width,
                   part_rect(Part::Cadence).y, font::glyph(font::kMedium, '0').width, font::kMedium.height};
  for (int v = 0; v <= 999; ++v) {
    const Framebuffer whole = value_alone(Part::Cadence, v);
    const Framebuffer alone = value_alone(Part::Cadence, v % 10);
    bool same = true;
    for (int y = units.y; y < units.y + units.h; ++y)
      for (int x = units.x; x < units.x + units.w; ++x) same = same && lit(whole, x, y) == lit(alone, x, y);
    CAPTURE(v);
    CHECK(same);
  }
}

TEST_CASE("screen_render: a change of one step rewrites a small, bounded region of the panel") {
  // Bounds in bytes of the controller's layout (one rectangle of pages x columns): cadence (rows 19..36) and power
  // (rows 43..60) in three pages of their 37 columns at either vertical offset; the level (rows 19..60) in six pages
  // of its 47. Typeface A puts the medium numbers on the level's top and baseline, not on page boundaries (two pages
  // of 34 columns each before).
  constexpr int kMetricBound = 3 * 37;
  constexpr int kLevelBound = 6 * 47;
  int worst_cadence = 0, worst_power = 0, worst_level = 0;
  for (int shift = 0; shift <= 1; ++shift) {
    UiView base = ride();
    base.shift_x = static_cast<std::uint8_t>(shift);
    base.shift_y = static_cast<std::uint8_t>(shift);
    for (int v = 0; v < 999; ++v) {
      UiView a = base, b = base;
      a.cadence_rpm = static_cast<std::uint16_t>(v);
      b.cadence_rpm = static_cast<std::uint16_t>(v + 1);
      worst_cadence = std::max(worst_cadence, changed_rect_bytes(draw(a).fb, draw(b).fb));
      a = base;
      b = base;
      a.power_w = static_cast<std::uint16_t>(v);
      b.power_w = static_cast<std::uint16_t>(v + 1);
      worst_power = std::max(worst_power, changed_rect_bytes(draw(a).fb, draw(b).fb));
    }
    for (int v = 1; v < 16; ++v) {
      UiView a = base, b = base;
      a.level = static_cast<std::uint8_t>(v);
      b.level = static_cast<std::uint8_t>(v + 1);
      worst_level = std::max(worst_level, changed_rect_bytes(draw(a).fb, draw(b).fb));
    }
  }
  MESSAGE("worst bytes for a one-step change: cadence " << worst_cadence << ", power " << worst_power
                                                        << ", level " << worst_level);
  CHECK(worst_cadence <= kMetricBound);
  CHECK(worst_power <= kMetricBound);
  CHECK(worst_level <= kLevelBound);
  // The confirmation and the boot mark's steps are small too: the status part (one page, 71 columns: the check and
  // the word) and a quarter of the wordmark (its three pages).
  const int status_columns = part_rect(Part::Status).w;
  UiView a = ride(), b = ride();
  b.connected_step = 1;
  CHECK(changed_rect_bytes(draw(a).fb, draw(b).fb) <= 1 * status_columns);
  a = b;
  b.connected_step = 2;
  CHECK(changed_rect_bytes(draw(a).fb, draw(b).fb) <= 1 * status_columns);
  for (std::uint8_t step = 1; step < kBootSteps; ++step) {
    UiView p = ride(), q = ride();
    p.screen = q.screen = UiScreen::Boot;
    p.boot_step = static_cast<std::uint8_t>(step - 1);
    q.boot_step = step;
    CHECK(changed_rect_bytes(draw(p).fb, draw(q).fb) <= 3 * 16);
  }
}

TEST_CASE("screen_render: the boot mark wipes in and a step beyond the last is drawn as the last") {
  UiView v = ride();
  v.screen = UiScreen::Boot;
  int previous = 0;
  for (std::uint8_t step = 0; step < kBootSteps; ++step) {
    v.boot_step = step;
    const int n = lit_count(draw(v).fb);
    CHECK(n > previous);
    previous = n;
  }
  UiView beyond = v;
  beyond.boot_step = 200;
  CHECK(draw(beyond).fb == draw(v).fb);
  CHECK(lit_box(draw(v).fb).x0 > 2);  // centred, not at the margin
}

TEST_CASE("screen_render: the celebration: two mirrored hands, rising, then up with marks that alternate") {
  UiView v = ride();
  v.screen = UiScreen::Celebrate;
  std::vector<Framebuffer> steps;
  for (std::uint8_t step = 0; step < kCelebrateSteps; ++step) {
    v.celebrate_step = step;
    steps.push_back(draw(v).fb);
    CHECK(draw(v).writes <= kMaxPixelWrites);
  }
  // Rise, up, joy A, joy B, then A and B in turn: every step differs from the one before it.
  for (std::size_t i = 1; i < steps.size(); ++i) CHECK(steps[i] != steps[i - 1]);
  for (std::size_t i = 4; i < steps.size(); ++i) CHECK(steps[i] == steps[i - 2]);
  CHECK(steps[0] != steps[2]);
  CHECK(steps[1] != steps[3]);
  // Rising: the hands are lower.
  CHECK(lit_box(steps[0]).y0 > lit_box(steps[1]).y0);
  // Up, without marks: the right hand is the left one mirrored about the design area's centre.
  bool mirrored = true;
  for (int y = 0; y < kDesignArea.h; ++y) {
    for (int x = 0; x < kDesignArea.w; ++x) {
      mirrored = mirrored && lit(steps[1], x, y) == lit(steps[1], kDesignArea.w - 1 - x, y);
    }
  }
  CHECK(mirrored);
  // A step beyond the last shows the last picture; the ride screen's numbers are not drawn.
  UiView beyond = v;
  beyond.celebrate_step = 200;
  CHECK(draw(beyond).fb == steps.back());
  UiView other = v;
  other.level = 4;
  other.cadence_rpm = 199;
  other.power_valid = false;
  CHECK(draw(other).fb == steps.back());
}

TEST_CASE("screen_render: the connection mark: solid when connected, lighter when not, gone during the confirmation") {
  UiView on = ride();
  UiView off = ride();
  off.ble_connected = false;
  const int lit_on = lit_count(draw(on).fb);
  const int lit_off = lit_count(draw(off).fb);
  CHECK(lit_off < lit_on);
  CHECK(lit_off > lit_on - font::kBluetooth.width * font::kBluetooth.height);
  UiView confirm = ride();
  confirm.connected_step = 2;
  UiView confirm_off = confirm;
  confirm_off.ble_connected = false;
  confirm_off.battery_percent = 3;
  CHECK(draw(confirm).fb == draw(confirm_off).fb);  // the marks give way to the confirmation
  UiView odd = confirm;
  odd.connected_step = 255;
  CHECK(draw(odd).fb == draw(confirm).fb);
}

// Mutation campaign: numbers in text keep every digit (a leading 1 included), and a battery percent
// above 100 is drawn as 100.
TEST_CASE("screen_render: INFO numbers keep all their digits; a percent above 100 is drawn as 100") {
  UiView a;
  a.screen = UiScreen::Info;
  a.brightness = UiBrightness::Full;
  a.battery_mv = 1500;
  UiView b = a;
  b.battery_mv = 500;
  Framebuffer fa{}, fb{};
  render(a, fa);
  render(b, fb);
  CHECK(fa != fb);
  UiView r;
  r.screen = UiScreen::Ride;
  r.brightness = UiBrightness::Full;
  r.battery_percent = 100;
  UiView over = r;
  over.battery_percent = 101;
  Framebuffer f100{}, f101{};
  render(r, f100);
  render(over, f101);
  CHECK(f100 == f101);
  UiView low = r;
  low.screen = UiScreen::LowBattery;
  UiView low_over = low;
  low_over.battery_percent = 101;
  render(low, f100);
  render(low_over, f101);
  CHECK(f100 == f101);
}

// ---- Mutation campaign (after the screens redesign): what a rider sees, stated as properties ---------------------

namespace {

// The lit box inside `region` only.
Box lit_box_in(const Framebuffer& fb, const Rect& region) {
  Box b;
  for (int y = region.y; y < region.y + region.h; ++y)
    for (int x = region.x; x < region.x + region.w; ++x)
      if (lit(fb, x, y)) {
        b.x0 = std::min(b.x0, x);
        b.y0 = std::min(b.y0, y);
        b.x1 = std::max(b.x1, x);
        b.y1 = std::max(b.y1, y);
      }
  return b;
}

// The smallest box holding both.
Box merged(const Box& a, const Box& b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  Box m;
  m.x0 = std::min(a.x0, b.x0);
  m.y0 = std::min(a.y0, b.y0);
  m.x1 = std::max(a.x1, b.x1);
  m.y1 = std::max(a.y1, b.y1);
  return m;
}
}  // namespace

TEST_CASE("screen_render: the battery fill is the percentage rounded to the nearest of its eight columns") {
  // The strip battery's inside: x 114..121, y 3..5 (three rows). Only the fill lights it.
  const Rect inside_battery{114, 3, 8, 3};
  for (int p = 0; p <= 100; ++p) {
    CAPTURE(p);
    UiView v = ride();
    v.battery_percent = static_cast<std::uint8_t>(p);
    const Framebuffer fb = draw(v).fb;
    int n = 0;
    for (int y = inside_battery.y; y < inside_battery.y + inside_battery.h; ++y)
      for (int x = inside_battery.x; x < inside_battery.x + inside_battery.w; ++x) n += lit(fb, x, y) ? 1 : 0;
    CHECK(n == 3 * ((8 * p + 50) / 100));
  }
}

TEST_CASE("screen_render: a level outside 1..16 is drawn as -- and 1 and 16 are drawn as themselves") {
  const Framebuffer none = value_alone(Part::Level, -1);
  CHECK(value_alone(Part::Level, 0) == none);
  CHECK(value_alone(Part::Level, 17) == none);
  CHECK(value_alone(Part::Level, 1000) == none);
  CHECK(value_alone(Part::Level, 1) != none);
  CHECK(value_alone(Part::Level, 16) != none);
  CHECK(value_alone(Part::Level, 1) != value_alone(Part::Level, 16));
}

TEST_CASE("screen_render: the status and unit parts are exactly the room their marks need") {
  // Status: the marks (rune, bolt, battery) and the confirmation, all in the caption band at the right.
  Box status;
  for (bool connected : {false, true})
    for (bool charging : {false, true})
      for (int step : {0, 1, 2}) {
        UiView v = ride();
        v.ble_connected = connected;
        v.charging = charging;
        v.connected_step = static_cast<std::uint8_t>(step);
        status = merged(status, lit_box_in(draw(v).fb, {45, 0, kDisplayWidth - 45, 9}));
      }
  const Rect sr = part_rect(Part::Status);
  CAPTURE(status.x0);
  CAPTURE(status.x1);
  CAPTURE(status.y0);
  CAPTURE(status.y1);
  CHECK(status.x0 == sr.x);
  CHECK(status.x1 == sr.x + sr.w - 1);
  CHECK(status.y0 == sr.y);
  CHECK(status.y1 == sr.y + sr.h - 1);
  // Units: the words after the numbers stand on their number's baseline.
  for (bool safe : {false, true}) {
    UiView v = ride();
    v.safe_mode = safe;
    const Framebuffer fb = draw(v).fb;
    const Rect cu = part_rect(Part::CadenceUnit);
    const Rect pu = part_rect(Part::PowerUnit);
    const Box c = lit_box_in(fb, {cu.x, 9, cu.w, 31});
    const Box p = lit_box_in(fb, {pu.x, 40, pu.w, 24});
    CAPTURE(safe);
    CHECK(c.y0 == cu.y);
    CHECK(c.y1 == cu.y + cu.h - 1);
    CHECK(p.y0 == pu.y);
    CHECK(p.y1 == pu.y + pu.h - 1);
    CHECK(c.x0 == cu.x);
    CHECK(p.x0 == pu.x);
  }
}

TEST_CASE("screen_render: the caption part is as wide as the widest caption") {
  Box caption;
  for (UiScreen s : {UiScreen::Ride, UiScreen::LevelPrompt, UiScreen::CheckLevel, UiScreen::LowBattery,
                     UiScreen::Info}) {
    UiView v = info();
    v.screen = s;
    caption = merged(caption, lit_box_in(draw(v).fb, {0, 0, 90, 9}));
  }
  UiView countdown = info();
  countdown.bootloader_countdown_s = 3;
  caption = merged(caption, lit_box_in(draw(countdown).fb, {0, 0, 90, 9}));
  const Rect r = part_rect(Part::Caption);
  CAPTURE(caption.x0);
  CAPTURE(caption.x1);
  CHECK(caption.x0 == r.x);
  CHECK(caption.x1 == r.x + r.w - 1);
  CHECK(caption.y0 == r.y);
  CHECK(caption.y1 == r.y + r.h - 1);
}

TEST_CASE("screen_render: the design area is the panel less the burn-in offset at the right and the bottom") {
  CHECK(kDesignArea.x == 0);
  CHECK(kDesignArea.y == 0);
  CHECK(kDesignArea.x + kDesignArea.w + kMaxShift == kDisplayWidth);
  CHECK(kDesignArea.y + kDesignArea.h + kMaxShift == kDisplayHeight);
}

TEST_CASE("screen_render: every screen leaves the burn-in column and row dark, so no pixel leaves the panel at 1/1") {
  const auto edge_dark = [](const Framebuffer& fb) {
    for (int y = 0; y < kDisplayHeight; ++y)
      if (lit(fb, kDisplayWidth - 1, y)) return false;
    for (int x = 0; x < kDisplayWidth; ++x)
      if (lit(fb, x, kDisplayHeight - 1)) return false;
    return true;
  };
  for (const Named& n : golden_views()) {
    CAPTURE(n.name);
    UiView v = n.view;
    v.shift_x = 0;
    v.shift_y = 0;
    CHECK(edge_dark(draw(v).fb));
  }
  // The widest possible values: an unterminated version of the widest glyph, the largest numbers.
  UiView wide = info();
  wide.fw_version.fill('W');
  wide.battery_mv = 65535;
  wide.reset_reason = 255;
  wide.address_tail = 0xFFFF;
  CHECK(edge_dark(draw(wide).fb));
  UiView fifteen = wide;
  fifteen.fw_version.back() = '\0';
  CHECK(draw(fifteen).fb == draw(wide).fb);  // the 16th character of an unterminated version is not drawn
}
