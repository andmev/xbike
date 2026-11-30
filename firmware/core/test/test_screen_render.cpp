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
#include "xbike/screen_render.h"

using namespace xbike;

namespace {

// Pixel writes of the most expensive frame: golden "prompt_worst_case" (the lit level block, then the most
// segments every number can light). The bound leaves a little room for layout tweaks.
constexpr std::uint32_t kMaxPixelWrites = 6500;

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

TEST_CASE("screen_render: numbers are right-aligned, digits do not move as values grow") {
  // Each longer value keeps the shorter one's digits where they were: 9 within 19, 99 within 199.
  const auto with = [](void (*edit)(UiView&)) {
    UiView v = ride();
    edit(v);
    return draw(v).fb;
  };
  CHECK(subset(with([](UiView& v) { v.level = 1; }), with([](UiView& v) { v.level = 11; })));
  CHECK(subset(with([](UiView& v) { v.level = 6; }), with([](UiView& v) { v.level = 16; })));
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
    v.screen = static_cast<UiScreen>(rng.next() % 8);  // includes values outside the enum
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
