#pragma once
// Test-only scenario driver for AppCore: "at time T event E", an emulated adapter layer, a
// reference receiver (Apple Watch) and the cadence-never-blocked checker.
//
// The emulated adapter does what the real one will: delivers 1 Hz Ticks while ArmTick is on and
// the one-shot ArmTimer Tick{Deadline}, answers SampleBattery with a BatterySample, turns
// DisconnectAll into BleDisconnected events, follows the display commands (and checks that no
// frame reaches a display told Off), and stops delivering anything after EnterLowBattery
// (System OFF) or EnterBootloader (reset).
//
// Pedalling comes two ways: pedal() (a burst of pulses, then the time stops at its end) and
// start_pedalling() (pulses keep coming, interleaved in time with everything else, e.g. button
// presses, until stop_pedalling()).
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include <power_table.h>

#include "ref_receiver.h"
#include "xbike/app_core.h"
#include "xbike/app_events.h"

namespace scn {

using namespace xbike;

constexpr std::uint64_t kSec = kTicksPerSecond;
constexpr std::uint64_t kMs = kSec / 1000;  // 32 ticks (0.98 ms): fine for bounce timing
constexpr std::uint64_t kMin = 60ULL * kSec;
constexpr std::uint64_t kNever = UINT64_MAX;

inline Boot default_boot() {
  Boot b{};
  b.reset_reason = ResetReason::PowerOn;
  b.battery_mv = 3900;
  b.pulses_per_rev = 1;
  b.matter_enabled = true;
  return b;
}

// The product: no Matter (the optional Home track off).
inline Boot product_boot(std::uint8_t restored_level = 0) {
  Boot b = default_boot();
  b.matter_enabled = false;
  b.restored_level = restored_level;
  b.fw_version = "1.2.3";
  b.address_tail = 0xBEEF;
  return b;
}

// Independent coast reference (same method as test_coast.cpp): the free-coast ODE integrated
// with RK4 in double; returns pulse times in seconds after the coast start.
inline std::vector<double> coast_pulses(int level, double rpm0, int ppr) {
  constexpr double kPi = 3.14159265358979323846;
  const auto& p = kLevels[static_cast<std::size_t>(level - 1)];
  const double wc = static_cast<double>(kWcRadS);
  auto f = [&](double w) { return -(static_cast<double>(p.a) + static_cast<double>(p.b) * w / (1.0 + (w / wc) * (w / wc))); };
  const double step = 2.0 * kPi / ppr;
  const double dt = 2e-4;
  double t = 0.0, w = rpm0 * 2.0 * kPi / 60.0, th = 0.0, next = step;
  std::vector<double> out;
  while (w > 0.0 && t < 60.0) {
    const double k1 = f(w), k2 = f(w + dt / 2 * k1), k3 = f(w + dt / 2 * k2), k4 = f(w + dt * k3);
    double w2 = w + dt / 6 * (k1 + 2 * k2 + 2 * k3 + k4);
    double h = dt;
    if (w2 <= 0.0) {
      h = dt * w / (w - w2);
      w2 = 0.0;
    }
    const double th2 = th + 0.5 * (w + w2) * h;
    while (th2 >= next) {
      out.push_back(t + h * (next - th) / (th2 - th));
      next += step;
    }
    t += h;
    th = th2;
    w = w2;
  }
  return out;
}

struct Logged {
  std::uint64_t t;
  Command c;
};

struct CpsSample {
  std::uint64_t t;
  int watts;
};

struct RpmSample {
  std::uint64_t t;
  double rpm;
};

class Sim {
 public:
  explicit Sim(const AppConfig& cfg = AppConfig{}, std::size_t queue_capacity = CommandQueue::kMaxCapacity)
      : core(cfg), q(queue_capacity) {}

  AppCore core;
  CommandQueue q;
  std::uint64_t now = 0;
  std::vector<Logged> log;

  // Emulated adapter state.
  bool tick_armed = false;
  std::uint32_t deadline_ticks = 0;  // Tick{Deadline} delivered: the device's timer wake-ups
  std::uint64_t next_tick = kNever;
  std::uint64_t timer_at = kNever;
  bool off = false;  // EnterLowBattery or EnterBootloader executed: nothing is delivered any more
  bool bootloader = false;  // EnterBootloader executed
  std::uint16_t battery_mv = 3900;
  bool usb = false;
  bool charging = false;
  bool auto_reply = true;  // emulate SampleBattery / DisconnectAll replies
  struct Link {
    std::uint16_t conn;
    bool csc;
  };
  std::vector<Link> links;  // as the adapter sees them (from the events it delivers)
  std::vector<std::uint16_t> conns() const {
    std::vector<std::uint16_t> v;
    for (const Link& l : links) v.push_back(l.conn);
    return v;
  }
  int csc_subscribers() const {
    int n = 0;
    for (const Link& l : links) n += l.csc ? 1 : 0;
    return n;
  }
  std::uint8_t ppr = 1;

  // Reference: what the rider did.
  std::uint32_t pulses_sent = 0;
  std::uint32_t expected_revs = 0;
  std::uint64_t last_rev_ticks = 0;
  std::uint64_t last_pulse_ticks = 0;
  bool have_pulse = false;

  // Emulated display: what it was told, and the frames it received.
  UiBrightness display = UiBrightness::Off;
  std::uint32_t frames = 0;
  std::uint32_t frames_while_off = 0;  // DisplayFrame while the display was last told Off: a bug
  std::size_t max_frames_per_event = 0;
  std::uint32_t grip_frames = 0;  // DisplayFrames sent while handling a GripEdge (FW3.14 budget)
  struct FrameSeen {
    std::uint64_t t;
    UiScreen screen;
    std::uint8_t celebrate_step;
    UiView view;  // the whole view the frame was rendered from
  };
  std::vector<FrameSeen> frames_seen;  // every DisplayFrame: when, and what it showed
  bool grip_power = false;        // the grip board, as the last GripPower left it
  std::uint32_t grip_power_commands = 0;
  Framebuffer last_frame{};

  // Background pedalling (start_pedalling): the next reed edge and its kind.
  std::uint64_t bg_period = 0;
  std::uint64_t bg_next = kNever;
  bool bg_close_next = true;
  bool bg_stopping = false;

  // The coast fit's work per handled Tick (AppCore::coast(), counted, not timed): the step bound.
  std::uint32_t coast_max_ops = 0;
  std::uint16_t coast_max_evals = 0;
  std::uint32_t coast_step_ticks = 0;  // Ticks that did fit work

  // Cadence-never-blocked checker.
  std::uint32_t ticks_needing_csc = 0;
  std::uint32_t csc_missing = 0;    // a periodic Tick while ACTIVE and subscribed without NotifyCsc
  std::uint32_t csc_not_first = 0;  // ... whose first command was not the NotifyCsc
  std::uint32_t csc_extra = 0;      // a NotifyCsc from any other event (e.g. a deadline Tick)
  std::uint32_t csc_stale = 0;      // a CSC packet not reflecting every revolution so far
  std::uint32_t csc_packets = 0;
  std::uint64_t last_csc_t = kNever;
  std::uint64_t max_csc_gap = 0;    // while ACTIVE and subscribed

  // Reference receiver.
  bool have_csc = false;
  ref::Crank prev_csc{};
  std::vector<RpmSample> rx_rpm;
  std::vector<CpsSample> rx_watts;

  void boot(Boot b = default_boot(), std::uint64_t t = 0) {
    now = t;
    ppr = b.pulses_per_rev == 0 ? std::uint8_t{1} : b.pulses_per_rev;
    deliver(Event::of(t, b));
  }

  // Delivers every Tick and background reed edge due up to and including t, in time order, then
  // sets the time to t.
  void advance_to(std::uint64_t t) {
    while (!off) {
      const std::uint64_t nt = tick_armed ? next_tick : kNever;
      std::uint64_t next = nt < timer_at ? nt : timer_at;
      if (bg_next < next) next = bg_next;
      if (next == kNever || next > t) break;
      now = next;
      if (next == bg_next) {
        background_edge();
      } else if (next == nt) {
        next_tick += kSec;
        deliver(Event::of(now, Tick{TickKind::Periodic}));
      } else {
        timer_at = kNever;
        ++deadline_ticks;
        deliver(Event::of(now, Tick{TickKind::Deadline}));
      }
    }
    if (t > now) now = t;
  }

  void idle(std::uint64_t ticks) { advance_to(now + ticks); }

  // Scripted event at time t (pending Ticks first).
  template <typename Payload>
  void at(std::uint64_t t, const Payload& p) {
    advance_to(t);
    deliver(Event::of(t, p));
  }
  template <typename Payload>
  void send(const Payload& p) {
    at(now, p);
  }

  // One magnet pass at time t: closing with contact bounce (0.1-2 ms), then open.
  void pulse(std::uint64_t t, bool bounce = true) {
    // The reference counts the pulse when its closing edge is delivered: not at all if the device went
    // off (System OFF or the bootloader) while the time advanced to t, but also when the very event that
    // delivers it ends with the restart.
    advance_to(t);
    if (off) return;
    deliver(Event::of(t, ReedEdge{true}));
    ++pulses_sent;
    have_pulse = true;
    last_pulse_ticks = t;
    if (pulses_sent % ppr == 0) {
      ++expected_revs;
      last_rev_ticks = t;
    }
    if (bounce) {
      at(t + 5, ReedEdge{false});   // 0.15 ms
      at(t + 15, ReedEdge{true});
      at(t + 30, ReedEdge{false});  // ~1 ms
      at(t + 50, ReedEdge{true});
    }
    at(t + 40 * kSec / 1000, ReedEdge{false});  // magnet gone after 40 ms
  }

  // Pedal at a constant cadence for `seconds` from now. Continues the phase of the previous
  // pedal() call (no gap between consecutive calls), otherwise the first pulse is one period on.
  void pedal(double rpm, double seconds, bool bounce = true) {
    const double period = 60.0 * static_cast<double>(kSec) / rpm / static_cast<double>(ppr);
    const std::uint64_t period_t = static_cast<std::uint64_t>(std::llround(period));
    const std::uint64_t end = now + static_cast<std::uint64_t>(seconds * static_cast<double>(kSec));
    const std::uint64_t base = (have_pulse && now - last_pulse_ticks < period_t) ? last_pulse_ticks : now;
    for (std::uint64_t k = 1;; ++k) {
      const std::uint64_t t = base + static_cast<std::uint64_t>(std::llround(period * static_cast<double>(k)));
      if (t > end || off) break;
      pulse(t, bounce);
    }
    advance_to(end);
  }

  // Pedalling that goes on, interleaved with everything else, until stop_pedalling(). One clean
  // closing edge per pulse (no bounce), open again 40 ms later. Keeps the phase of earlier pulses.
  void start_pedalling(double rpm) {
    bg_period = static_cast<std::uint64_t>(std::llround(60.0 * static_cast<double>(kSec) / rpm / ppr));
    bg_stopping = false;
    if (!bg_close_next) return;  // an open edge is pending; the next close follows it
    const bool keep_phase = have_pulse && now - last_pulse_ticks < bg_period;
    bg_next = (keep_phase ? last_pulse_ticks : now) + bg_period;
  }
  void stop_pedalling() {
    bg_stopping = true;
    if (bg_close_next) bg_next = kNever;  // else the pending open edge ends it
  }
  void ride(double rpm, double seconds) {
    start_pedalling(rpm);
    idle(static_cast<std::uint64_t>(seconds * static_cast<double>(kSec)));
  }

  // ---- buttons: raw edges with contact bounce (U1) ------------------------------------------
  void bounce(ButtonId b, bool pressed) {
    // Chatter for 1.5 ms, then the contact settles on `pressed`.
    const std::uint64_t t = now;
    at(t, ButtonEdge{b, pressed});
    at(t + 10, ButtonEdge{b, !pressed});
    at(t + 23, ButtonEdge{b, pressed});
    at(t + 25, ButtonEdge{b, !pressed});
    at(t + 49, ButtonEdge{b, pressed});
  }
  // Hold one button for `seconds`, release it, then let 0.2 s pass (the gesture settles).
  void hold(ButtonId b, double seconds) {
    bounce(b, true);
    idle(static_cast<std::uint64_t>(seconds * static_cast<double>(kSec)));
    bounce(b, false);
    idle(200 * kMs);
  }
  void press(ButtonId b) { hold(b, 0.08); }
  // Both buttons: the second goes down 30 ms after the first (inside the chord window).
  void press_both(double seconds) {
    bounce(ButtonId::Up, true);
    idle(30 * kMs);
    bounce(ButtonId::Down, true);
    idle(static_cast<std::uint64_t>(seconds * static_cast<double>(kSec)));
    bounce(ButtonId::Up, false);
    idle(10 * kMs);
    bounce(ButtonId::Down, false);
    idle(200 * kMs);
  }

  // ---- the grips (FW3.14): the board's output O, low for about 2 ms every 100 ms while both hands are on --------
  // A train of `pulses` falling edges, `spacing` apart, from one spacing on; each low for 2 ms. Interleaved in time
  // with everything else (pedalling, Ticks). Returns the time of the last falling edge.
  std::uint64_t grip_train(int pulses, std::uint64_t spacing = 100 * kMs) {
    std::uint64_t t = now;
    for (int i = 0; i < pulses; ++i) {
      t += spacing;
      at(t, GripEdge{true});
      at(t + 2 * kMs, GripEdge{false});
    }
    advance_to(t + 2 * kMs);
    return t;
  }

  void connect(std::uint16_t conn, bool csc = true, bool cps = true) {
    send(BleConnected{conn});
    if (csc) send(BleSubscribed{conn, BleCharacteristic::Csc, true});
    if (cps) send(BleSubscribed{conn, BleCharacteristic::Cps, true});
  }

  void home(std::int16_t centi, LevelSource src = LevelSource::Home) {
    send(HomeSetpointWritten{centi, src});
  }

  void battery(std::uint16_t mv) {
    battery_mv = mv;
    send(BatterySample{mv, usb, charging});
  }

  // ---- queries over the command log -------------------------------------------------------
  std::size_t mark() const { return log.size(); }
  std::size_t count(CommandType type, std::size_t from = 0, std::size_t to = SIZE_MAX) const {
    std::size_t n = 0;
    for (std::size_t i = from; i < log.size() && i < to; ++i) n += log[i].c.type == type ? 1 : 0;
    return n;
  }
  const Logged* last(CommandType type, std::size_t from = 0) const {
    for (std::size_t i = log.size(); i > from; --i) {
      if (log[i - 1].c.type == type) return &log[i - 1];
    }
    return nullptr;
  }
  const Logged* first(CommandType type, std::size_t from = 0) const {
    for (std::size_t i = from; i < log.size(); ++i) {
      if (log[i].c.type == type) return &log[i];
    }
    return nullptr;
  }
  std::size_t home_commands(std::size_t from = 0) const {
    return count(CommandType::ReportHomeSetpoint, from) + count(CommandType::ReportHomeMode, from) +
           count(CommandType::ReportHomeLocalTemperature, from) + count(CommandType::StartMatter, from);
  }
  std::size_t journal_count(JournalType type) const {
    std::size_t n = 0;
    for (std::size_t i = 0; i < core.journal().size(); ++i) {
      n += core.journal().at(i).type == static_cast<std::uint8_t>(type) ? 1 : 0;
    }
    return n;
  }
  // Receiver samples in [from, to).
  std::vector<double> rpm_between(std::uint64_t from, std::uint64_t to) const {
    std::vector<double> v;
    for (const auto& s : rx_rpm) {
      if (s.t >= from && s.t < to) v.push_back(s.rpm);
    }
    return v;
  }
  std::vector<int> watts_between(std::uint64_t from, std::uint64_t to) const {
    std::vector<int> v;
    for (const auto& s : rx_watts) {
      if (s.t >= from && s.t < to) v.push_back(s.watts);
    }
    return v;
  }

  std::string diag() const {
    return "missing=" + std::to_string(csc_missing) + " not_first=" + std::to_string(csc_not_first) +
           " frames_off=" + std::to_string(frames_while_off) + " stale=" + std::to_string(csc_stale) +
           " accepted=" + std::to_string(core.accepted_pulses()) + " sent=" + std::to_string(pulses_sent) +
           " max_gap=" + std::to_string(max_csc_gap);
  }

  // The cadence-never-blocked property holds for the whole run so far, CSC was the first command
  // of every Tick that owed one, and the display never got a frame while told Off nor two frames
  // for one event.
  bool cadence_never_blocked() const {
    return csc_missing == 0 && csc_not_first == 0 && csc_extra == 0 && csc_stale == 0 &&
           core.accepted_pulses() == pulses_sent && max_csc_gap <= kSec + kSec / 100 &&
           frames_while_off == 0 && max_frames_per_event <= 1;
  }

 private:
  bool subscribed_and_active() const {
    return !off && csc_subscribers() > 0 && core.state() == DeviceState::Active;
  }

  void track_links(const Event& e) {
    if (e.type == EventType::BleConnected) links.push_back({e.connected.conn, false});
    if (e.type == EventType::BleDisconnected) {
      for (std::size_t i = 0; i < links.size(); ++i) {
        if (links[i].conn == e.disconnected.conn) {
          links.erase(links.begin() + static_cast<std::ptrdiff_t>(i));
          break;
        }
      }
    }
    if (e.type == EventType::BleSubscribed && e.subscribed.which == BleCharacteristic::Csc) {
      for (Link& l : links) {
        if (l.conn == e.subscribed.conn) l.csc = e.subscribed.enabled;
      }
    }
  }

  void background_edge() {
    if (bg_close_next) {
      ++pulses_sent;
      have_pulse = true;
      last_pulse_ticks = now;
      if (pulses_sent % ppr == 0) {
        ++expected_revs;
        last_rev_ticks = now;
      }
      bg_close_next = false;
      bg_next = now + 40 * kMs;
      deliver(Event::of(now, ReedEdge{true}));
    } else {
      bg_close_next = true;
      bg_next = bg_stopping ? kNever : last_pulse_ticks + bg_period;
      deliver(Event::of(now, ReedEdge{false}));
    }
  }

  void deliver(const Event& e) {
    if (off) return;
    track_links(e);
    if (!subscribed_and_active()) last_csc_t = kNever;  // the gap check covers one ACTIVE stretch
    // Only the 1 Hz Tick owes a notification; a deadline Tick (buttons, display) must not send one.
    const bool was_active =
        e.type == EventType::Tick && e.tick.kind == TickKind::Periodic && subscribed_and_active();
    q.clear();
    core.handle(e, q);
    if (e.type == EventType::Tick) {
      if (core.coast().last_poll_ops() > coast_max_ops) coast_max_ops = core.coast().last_poll_ops();
      if (core.coast().last_poll_evals() > coast_max_evals) coast_max_evals = core.coast().last_poll_evals();
      coast_step_ticks += core.coast().last_poll_evals() > 0 ? 1U : 0U;
    }
    // A Tick that ends ACTIVE (10 min timeout) or powers off owes no notification.
    const bool needs_csc = was_active && core.state() == DeviceState::Active;
    std::vector<Event> replies;
    bool saw_csc = false;
    std::size_t frames_here = 0;
    for (std::size_t i = 0; i < q.size(); ++i) {
      const Command& c = q[i];
      log.push_back({e.ticks, c});
      frames_here += c.type == CommandType::DisplayFrame ? 1 : 0;
      execute(c, e.ticks, replies, saw_csc);
    }
    if (frames_here > max_frames_per_event) max_frames_per_event = frames_here;
    if (e.type == EventType::GripEdge) grip_frames += static_cast<std::uint32_t>(frames_here);
    if (needs_csc) {
      ++ticks_needing_csc;
      if (!saw_csc) ++csc_missing;
      if (q.size() > 0 && q[0].type != CommandType::NotifyCsc) ++csc_not_first;
    } else if (saw_csc) {
      ++csc_extra;
    }
    for (const Event& r : replies) deliver(r);
  }

  void execute(const Command& c, std::uint64_t t, std::vector<Event>& replies, bool& saw_csc) {
    switch (c.type) {
      case CommandType::ArmTick:
        tick_armed = c.arm_tick.on;
        next_tick = c.arm_tick.on ? t + kSec : kNever;
        break;
      case CommandType::ArmTimer:
        timer_at = c.arm_timer.delay_ticks == kNoDeadline ? kNever : t + c.arm_timer.delay_ticks;
        break;
      case CommandType::SampleBattery:
        if (auto_reply) replies.push_back(Event::of(t, BatterySample{battery_mv, usb, charging}));
        break;
      case CommandType::DisconnectAll:
        if (auto_reply) {
          for (std::uint16_t conn : conns()) replies.push_back(Event::of(t, BleDisconnected{conn}));
        }
        break;
      case CommandType::EnterLowBattery:
        off = true;
        break;
      case CommandType::EnterBootloader:
        off = true;  // the chip resets into the bootloader
        bootloader = true;
        break;
      case CommandType::DisplayPower:
        display = c.display_power.level;
        break;
      case CommandType::DisplayFrame:
        ++frames;
        if (display == UiBrightness::Off) ++frames_while_off;
        last_frame = core.framebuffer();
        frames_seen.push_back({t, core.ui_view().screen, core.ui_view().celebrate_step, core.ui_view()});
        break;
      case CommandType::NotifyCsc:
        saw_csc = true;
        on_csc(c.csc, t);
        break;
      case CommandType::NotifyCps:
        on_cps(c.cps, t);
        break;
      case CommandType::GripPower:
        grip_power = c.grip_power.on;
        ++grip_power_commands;
        break;
      default:
        break;
    }
  }

  void on_csc(const NotifyCsc& n, std::uint64_t t) {
    ++csc_packets;
    const ref::Crank cr = ref::decode_csc(n.bytes);
    // Every revolution so far is in this packet.
    if (cr.revs != static_cast<std::uint16_t>(expected_revs) ||
        (expected_revs > 0 && cr.time != ticks_to_bt_event_time(last_rev_ticks))) {
      ++csc_stale;
    }
    if (subscribed_and_active() && last_csc_t != kNever) {
      const std::uint64_t gap = t - last_csc_t;
      if (gap > max_csc_gap) max_csc_gap = gap;
    }
    last_csc_t = t;
    if (have_csc) {
      const ref::Delta d = ref::delta(cr, prev_csc);
      if (d.time != 0) rx_rpm.push_back({t, ref::cadence_rpm(d)});
      else if (d.revs == 0) rx_rpm.push_back({t, 0.0});  // unchanged counters: receiver sees 0 rpm
    }
    prev_csc = cr;
    have_csc = true;
  }

  void on_cps(const NotifyCps& n, std::uint64_t t) {
    const int watts = static_cast<std::int16_t>(n.bytes[2] | (n.bytes[3] << 8));
    rx_watts.push_back({t, watts});
  }
};

}  // namespace scn
