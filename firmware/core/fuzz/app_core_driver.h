#pragma once
// The whole AppCore with an arbitrary event stream decoded from bytes, driven through the test
// scenario's emulated adapter (test/scenario.h: 1 Hz Ticks, deadline timer, battery replies,
// DisconnectAll, display power, System OFF / bootloader stop delivery). Shared by the libFuzzer target
// (fuzz_app_core.cpp) and the doctest replay of committed crash inputs (test/test_fuzz_regressions.cpp).
// Invariants, checked after every operation:
//   * the cadence is never blocked (scn::Sim::cadence_never_blocked: every accepted pulse counted,
//     CSC first on every 1 Hz Tick that owes it, no notification gap over 1 s, no frame to a display
//     told Off, at most one frame per event);
//   * the command queue never overflows: a full queue drops commands, so overflows() must stay 0;
//   * the deadline the core asks for is never in the past.
// Simulated time per operation is capped (idle <= 70 s, bursts <= 3.5 s) and the idle timeout is 60 s
// instead of 10 min: an input simulates pulse by pulse and Tick by Tick, so this sets the throughput.
// Returns "" when they hold, else a description of the first violation.
#include <string>

#include "fuzz_input.h"
#include "../test/scenario.h"

namespace fuzz {

inline std::string check_app_core(const scn::Sim& s, int op) {
  if (!s.cadence_never_blocked()) return "after op " + std::to_string(op) + ": " + s.diag();
  if (s.q.overflows() != 0) return "after op " + std::to_string(op) + ": command queue overflowed";
  const std::uint64_t d = s.core.next_deadline();
  if (!s.off && d != xbike::kNoDeadline && d + scn::kSec < s.now) {
    return "after op " + std::to_string(op) + ": deadline in the past";
  }
  return {};
}

inline std::string run_app_core(const std::uint8_t* data, std::size_t size) {
  using namespace xbike;
  using scn::kSec;
  Input in(data, size);
  AppConfig cfg;
  cfg.cps_policy = static_cast<CpsPolicy>(in.u8() % 3U);
  // A time jump instead of minutes of Ticks: the ride ends after 60 s without a pulse instead of 10 min
  // (the same states and transitions, a tenth of the simulated Ticks).
  cfg.activity.idle_timeout_ticks = 60ULL * kSec;
  scn::Sim s(cfg);
  Boot b = scn::product_boot(static_cast<std::uint8_t>(in.u8() % 18U));  // 17: out of range
  b.reset_reason = static_cast<ResetReason>(in.u8() % 6U);
  b.battery_mv = static_cast<std::uint16_t>(3000U + in.u16() % 1300U);
  b.pulses_per_rev = static_cast<std::uint8_t>(1U + in.u8() % 3U);
  b.up_held = in.flag();
  b.down_held = in.flag();
  b.store_flags = static_cast<std::uint8_t>(in.u8() & 7U);
  b.previous_uptime_s = in.u16();
  s.boot(b, in.u16());
  std::string bad = check_app_core(s, -1);
  std::uint16_t next_conn = 1;
  bool pedalling = false;
  for (int op = 0; bad.empty() && !in.done() && op < 64 && !s.off; ++op) {
    const std::uint8_t kind = in.u8();
    const ButtonId id = (kind & 0x10U) != 0 ? ButtonId::Up : ButtonId::Down;
    switch (kind % 12U) {
      case 0:  // let time pass: up to 60 s, sometimes past the (shortened) idle timeout
        s.idle((kind & 0x80U) != 0 ? 70ULL * kSec : static_cast<std::uint64_t>(in.u16()) * 30U);
        break;
      case 1:  // pedal in the background at 20..200 rpm (one clean edge per pulse)
        s.start_pedalling(20.0 + static_cast<double>(in.u8() % 181U));
        pedalling = true;
        break;
      case 2:
        s.stop_pedalling();
        pedalling = false;
        break;
      case 3: {  // a burst of pulses with contact bounce (debounce must count each pass once)
        const double rpm = 20.0 + static_cast<double>(in.u8() % 131U);
        const double seconds = 0.5 + static_cast<double>(in.u8() % 4U);  // at most 3.5 s: enough for every state
        if (!pedalling) s.pedal(rpm, seconds);
        break;
      }
      case 4:
        s.press(id);
        break;
      case 5:
        s.hold(id, static_cast<double>(in.u8() % 80U) / 10.0);
        break;
      case 6:  // both buttons, up to 12 s (INFO at 2 s, bootloader at 10 s)
        s.press_both(static_cast<double>(in.u8() % 120U) / 10.0);
        break;
      case 7:
        if (s.links.size() < 3) s.connect(next_conn++, (kind & 0x10U) != 0, (kind & 0x20U) != 0);
        break;
      case 8:
        if (!s.links.empty()) s.send(BleDisconnected{s.links[in.u8() % s.links.size()].conn});
        break;
      case 9:
        if (!s.links.empty()) {
          const std::uint16_t conn = s.links[in.u8() % s.links.size()].conn;
          const auto which = static_cast<BleCharacteristic>(in.u8() % 3U);
          s.send(BleSubscribed{conn, which, in.flag()});
        }
        break;
      case 10: {  // battery: usually healthy, sometimes falling through every threshold
        s.usb = in.flag();
        s.charging = s.usb && in.flag();
        s.battery(static_cast<std::uint16_t>(3200U + in.u16() % 1100U));
        break;
      }
      default:
        if ((kind & 0xC0U) == 0xC0U) {  // the grips (FW3.14): a train of up to 40 pulses 0.25..130 ms apart
          const int pulses = static_cast<int>(in.u8() % 41U);
          const std::uint64_t spacing = 8U + static_cast<std::uint64_t>(in.u16()) % 4260U;
          s.grip_train(pulses, spacing);
          break;
        }
        s.idle(in.u8());  // a raw button or grip edge at an arbitrary sub-second offset (chatter, U30)
        if ((kind & 0x40U) != 0) {
          s.send(GripEdge{(kind & 0x20U) != 0});
        } else {
          s.send(ButtonEdge{id, (kind & 0x20U) != 0});
        }
        break;
    }
    bad = check_app_core(s, op);
  }
  if (bad.empty() && !s.off) {
    s.stop_pedalling();
    s.idle(2ULL * scn::kMin);
    bad = check_app_core(s, 1000);
  }
  if (bad.empty() && !s.off && s.core.state() == DeviceState::Idle && s.core.grip_powered()) {
    bad = "the grip board is still powered while IDLE";
  }
  return bad;
}

// The decoding before the time caps (R3 review), kept so that the inputs found with it
// (test/data/fuzz/app_core_v1/) replay exactly as they were found. Do not change it.
inline std::string run_app_core_v1(const std::uint8_t* data, std::size_t size) {
  using namespace xbike;
  using scn::kSec;
  Input in(data, size);
  AppConfig cfg;
  cfg.cps_policy = static_cast<CpsPolicy>(in.u8() % 3U);
  scn::Sim s(cfg);
  Boot b = scn::product_boot(static_cast<std::uint8_t>(in.u8() % 18U));  // 17: out of range
  b.reset_reason = static_cast<ResetReason>(in.u8() % 6U);
  b.battery_mv = static_cast<std::uint16_t>(3000U + in.u16() % 1300U);
  b.pulses_per_rev = static_cast<std::uint8_t>(1U + in.u8() % 3U);
  b.up_held = in.flag();
  b.down_held = in.flag();
  b.store_flags = static_cast<std::uint8_t>(in.u8() & 7U);
  b.previous_uptime_s = in.u16();
  s.boot(b, in.u16());
  std::string bad = check_app_core(s, -1);
  std::uint16_t next_conn = 1;
  bool pedalling = false;
  for (int op = 0; bad.empty() && !in.done() && op < 64 && !s.off; ++op) {
    const std::uint8_t kind = in.u8();
    const ButtonId id = (kind & 0x10U) != 0 ? ButtonId::Up : ButtonId::Down;
    switch (kind % 12U) {
      case 0:  // let time pass: up to ~4 min, sometimes longer than the 10 min idle timeout
        s.idle((kind & 0x80U) != 0 ? 11ULL * scn::kMin : static_cast<std::uint64_t>(in.u16()) * 4U);
        break;
      case 1:  // pedal in the background at 20..200 rpm (one clean edge per pulse)
        s.start_pedalling(20.0 + static_cast<double>(in.u8() % 181U));
        pedalling = true;
        break;
      case 2:
        s.stop_pedalling();
        pedalling = false;
        break;
      case 3: {  // a burst of pulses with contact bounce (debounce must count each pass once)
        const double rpm = 20.0 + static_cast<double>(in.u8() % 131U);
        const double seconds = 0.5 + static_cast<double>(in.u8() % 8U);
        if (!pedalling) s.pedal(rpm, seconds);
        break;
      }
      case 4:
        s.press(id);
        break;
      case 5:
        s.hold(id, static_cast<double>(in.u8() % 80U) / 10.0);
        break;
      case 6:  // both buttons, up to 12 s (INFO at 2 s, bootloader at 10 s)
        s.press_both(static_cast<double>(in.u8() % 120U) / 10.0);
        break;
      case 7:
        if (s.links.size() < 3) s.connect(next_conn++, (kind & 0x10U) != 0, (kind & 0x20U) != 0);
        break;
      case 8:
        if (!s.links.empty()) s.send(BleDisconnected{s.links[in.u8() % s.links.size()].conn});
        break;
      case 9:
        if (!s.links.empty()) {
          const std::uint16_t conn = s.links[in.u8() % s.links.size()].conn;
          const auto which = static_cast<BleCharacteristic>(in.u8() % 3U);
          s.send(BleSubscribed{conn, which, in.flag()});
        }
        break;
      case 10: {  // battery: usually healthy, sometimes falling through every threshold
        s.usb = in.flag();
        s.charging = s.usb && in.flag();
        s.battery(static_cast<std::uint16_t>(3200U + in.u16() % 1100U));
        break;
      }
      default:  // a raw button edge at an arbitrary sub-second offset (chatter, U30)
        s.idle(in.u8());
        s.send(ButtonEdge{id, (kind & 0x20U) != 0});
        break;
    }
    bad = check_app_core(s, op);
  }
  if (bad.empty() && !s.off) {
    s.stop_pedalling();
    s.idle(2ULL * scn::kMin);
    bad = check_app_core(s, 1000);
  }
  return bad;
}

}  // namespace fuzz
