// (ii) Rider interface: Buttons -> UiModel -> render, fed arbitrary button edges, activity events,
// pulses, status values and time jumps, wired as AppCore wires them (button events in order, then
// the status). Invariants (from test_button.cpp / test_ui_model.cpp / test_screen_render.cpp):
//   * no crash or UB; render() writes nothing outside the 128 x 64 frame (U29): the frame lives in
//     its own heap block, so ASan sees any write past it, and _GLIBCXX_ASSERTIONS checks std::array;
//   * the view's level is 0..16, cadence 0..250, battery 0..100, shift inside the 2 x 2 square;
//   * brightness is Off exactly when the screen is Off; view_changed is never reported while the
//     screen stays Off;
//   * bounded work: one call returns at most ButtonEvents::kCapacity events, deadlines lie in the
//     future, and walking the deadlines to a far time ends within a fixed number of steps;
//   * a SetLevel command carries a level within 1..16.
#include <cstdio>
#include <cstdlib>
#include <memory>

#include "fuzz_input.h"
#include "xbike/button.h"
#include "xbike/screen_render.h"
#include "xbike/ticks.h"
#include "xbike/ui_model.h"

using namespace xbike;

namespace {

constexpr std::uint8_t kMaxLevelSeen = 16;

struct Rig {
  Buttons buttons;
  UiModel ui;
  UiStatus status{};
  std::unique_ptr<Framebuffer> fb = std::make_unique<Framebuffer>();
  bool was_off = true;
  bool reached[8] = {};             // the screens a run has shown (fuzz_ui_reach below)
  bool reached_confirmation = false;

  void check_result(const UiResult& r) {
    if (r.command == UiCommand::SetLevel) {
      FUZZ_CHECK2(r.level >= 1 && r.level <= 16, r.level, 0);
    }
    const UiView& v = ui.view();
    if (r.view_changed) {
      FUZZ_CHECK(!(was_off && v.screen == UiScreen::Off));
    }
    was_off = v.screen == UiScreen::Off;
  }

  void check_view(bool draw = true) {
    const UiView& v = ui.view();
    FUZZ_CHECK2((v.screen == UiScreen::Off) == (v.brightness == UiBrightness::Off),
                static_cast<unsigned>(v.screen), static_cast<unsigned>(v.brightness));
    FUZZ_CHECK2(v.level <= kMaxLevelSeen, v.level, 0);
    FUZZ_CHECK2(v.cadence_rpm <= 250, v.cadence_rpm, 0);
    FUZZ_CHECK2(v.battery_percent <= 100, v.battery_percent, 0);
    FUZZ_CHECK2(v.shift_x <= 1 && v.shift_y <= 1, v.shift_x, v.shift_y);  // a 2 x 2 square
    FUZZ_CHECK(v.fw_version.back() == '\0');
    FUZZ_CHECK2(v.screen != UiScreen::Boot || v.boot_step < kBootSteps, v.boot_step, 0);
    FUZZ_CHECK2(v.connected_step <= kConnectedSteps, v.connected_step, 0);
    FUZZ_CHECK2(v.celebrate_step < kCelebrateSteps, v.celebrate_step, 0);
    FUZZ_CHECK2(v.screen == UiScreen::Celebrate || v.celebrate_step == 0, static_cast<unsigned>(v.screen),
                v.celebrate_step);
    reached[static_cast<std::size_t>(v.screen)] = true;
    if (v.connected_step != 0) reached_confirmation = true;
    if (draw) render(v, *fb);
  }

  void apply(const ButtonEvents& evs) {
    FUZZ_CHECK2(evs.count <= ButtonEvents::kCapacity, evs.count, 0);
    // Four events per call are always enough: nothing is ever dropped (button.cpp emit()).
    FUZZ_CHECK2(buttons.dropped_events() == 0, buttons.dropped_events(), 0);
    for (const ButtonEvent& e : evs) check_result(ui.on_button(e));
  }

  void walk(std::uint64_t from, std::uint64_t to) {
    // As the app thread does: sleep until the earliest deadline, poll, repeat.
    std::uint64_t now = from;
    for (int steps = 0;; ++steps) {
      FUZZ_CHECK2(steps < 10000, from, to);  // bounded work: no deadline storm
      const std::uint64_t db = buttons.ticks_until_deadline(now);
      const std::uint64_t du = ui.ticks_until_deadline(now);
      const std::uint64_t d = db < du ? db : du;
      if (d == kNoDeadline || add_sat(now, d) > to) break;
      FUZZ_CHECK2(d > 0 || steps == 0, now, d);  // a deadline at "now" is served once
      now = add_sat(now, d);
      apply(buttons.poll(now));
      check_result(ui.poll(now));
      check_result(ui.set_status(status, now));
      check_view(false);  // drawn once per operation below: keeps the rate up
    }
  }
};

}  // namespace

namespace {
// How many inputs reached the boot mark and the CONNECTED confirmation (printed at exit: the run's log
// shows that the fuzzer gets there).
std::uint64_t g_inputs = 0, g_boot = 0, g_confirmation = 0, g_celebration = 0;
void report_reach() {
  std::fprintf(stderr, "fuzz_ui reach: %llu inputs, boot mark %llu, connected confirmation %llu, celebration %llu\n",
               static_cast<unsigned long long>(g_inputs), static_cast<unsigned long long>(g_boot),
               static_cast<unsigned long long>(g_confirmation), static_cast<unsigned long long>(g_celebration));
}
}  // namespace

extern "C" int LLVMFuzzerInitialize(int*, char***) {
  std::atexit(report_reach);
  return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  fuzz::Input in(data, size);
  auto rig = std::make_unique<Rig>();
  std::uint64_t now = in.u16();
  if (in.flag()) rig->buttons.start_held(ButtonId::Up);
  if (in.flag()) rig->buttons.start_held(ButtonId::Down);
  int ops = 0;
  while (!in.done() && ops++ < 1024) {
    const std::uint8_t op = in.u8();
    const std::uint64_t next = add_sat(now, in.dt());
    rig->walk(now, next);
    now = next;
    switch (op % 7U) {
      case 0:
      case 1:
      case 2:
        rig->apply(rig->buttons.on_edge((op & 0x10U) != 0 ? ButtonId::Up : ButtonId::Down,
                                        (op & 0x20U) != 0, now));
        break;
      case 3:
        rig->check_result(rig->ui.on_activity(static_cast<ActivityEvent>(in.u8() % 3U), now));
        break;
      case 4:
        if ((op & 0xC0U) == 0xC0U) {  // a celebration is due (FW3.14): shown on the ride screen only
          const bool was_off = rig->ui.view().screen == UiScreen::Off;
          rig->check_result(rig->ui.on_celebrate(now));
          FUZZ_CHECK(!was_off || rig->ui.view().screen == UiScreen::Off);  // it never wakes the display
          break;
        }
        if ((op & 0x40U) != 0) {  // power-on: the boot mark (also while the display is already on)
          rig->check_result(rig->ui.on_boot(now));
          break;
        }
        rig->check_result(rig->ui.on_pulse(now));
        break;
      case 5: {
        UiStatus& s = rig->status;
        s.level = static_cast<std::uint8_t>(in.u8() % 17U);
        s.trust = static_cast<TrustState>(in.u8() % 4U);
        s.battery = static_cast<BatteryState>(in.u8() % 4U);
        s.battery_percent = static_cast<std::uint8_t>(in.u8() % 101U);
        s.charging = in.flag();
        s.ble_connected = in.flag();
        s.ble_subscribed = s.ble_connected && in.flag();  // a Watch subscribing: the confirmation
        s.cadence_rpm = static_cast<std::uint16_t>(in.u16() % 251U);
        s.power_w = in.u16();
        s.power_valid = in.flag();
        s.safe_mode = in.flag();
        for (std::size_t i = 0; i + 1 < s.fw_version.size(); ++i) s.fw_version[i] = static_cast<char>(in.u8());
        s.fw_version.back() = '\0';
        s.battery_mv = in.u16();
        s.reset_reason = in.u8();
        s.address_tail = in.u16();
        break;
      }
      default:
        rig->apply(rig->buttons.poll(now));
        rig->check_result(rig->ui.poll(now));
        break;
    }
    rig->check_result(rig->ui.set_status(rig->status, now));
    rig->check_view();
    if ((op & 0xC0U) == 0xC0U) {
      // U29 directly: any screen, any values, any pixel offset, drawn inside the frame only.
      UiView v{};
      v.screen = static_cast<UiScreen>(in.u8() % 9U);  // every screen, and one value outside the enum
      v.brightness = static_cast<UiBrightness>(in.u8() % 3U);
      v.level = in.u8();
      v.cadence_rpm = in.u16();
      v.power_w = in.u16();
      v.power_valid = in.flag();
      v.safe_mode = in.flag();
      v.battery_percent = in.u8();
      v.charging = in.flag();
      v.ble_connected = in.flag();
      v.shift_x = in.u8();
      v.shift_y = in.u8();
      for (std::size_t i = 0; i + 1 < v.fw_version.size(); ++i) v.fw_version[i] = static_cast<char>(in.u8());
      v.battery_mv = in.u16();
      v.reset_reason = in.u8();
      v.address_tail = in.u16();
      v.bootloader_countdown_s = in.u8();
      v.boot_step = in.u8();
      v.connected_step = in.u8();
      v.celebrate_step = in.u8();
      render(v, *rig->fb);
    }
  }
  rig->walk(now, add_sat(now, 120ULL * kTicksPerSecond));
  ++g_inputs;
  if (rig->reached[static_cast<std::size_t>(UiScreen::Boot)]) ++g_boot;
  if (rig->reached_confirmation) ++g_confirmation;
  if (rig->reached[static_cast<std::size_t>(UiScreen::Celebrate)]) ++g_celebration;
  return 0;
}
