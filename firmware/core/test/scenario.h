#pragma once
// Test-only scenario driver for AppCore: "at time T event E", an emulated adapter layer, a
// reference receiver (Apple Watch) and the cadence-never-blocked checker.
//
// The emulated adapter does what the real one will: delivers 1 Hz Ticks while ArmTick is on and
// the one-shot ArmTimer Tick, answers SampleBattery with a BatterySample, turns DisconnectAll into
// BleDisconnected events, and stops delivering anything after EnterLowBattery (System OFF).
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "ref_receiver.h"
#include "xbike/app_core.h"
#include "xbike/app_events.h"

namespace scn {

using namespace xbike;

constexpr std::uint64_t kSec = kTicksPerSecond;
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
  std::uint64_t next_tick = kNever;
  std::uint64_t timer_at = kNever;
  bool off = false;  // EnterLowBattery executed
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

  // Cadence-never-blocked checker.
  std::uint32_t ticks_needing_csc = 0;
  std::uint32_t csc_missing = 0;    // a Tick while ACTIVE and subscribed without NotifyCsc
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

  // Delivers every Tick due up to and including t, then sets the time to t.
  void advance_to(std::uint64_t t) {
    while (!off) {
      const std::uint64_t nt = tick_armed ? next_tick : kNever;
      const std::uint64_t next = nt < timer_at ? nt : timer_at;
      if (next == kNever || next > t) break;
      now = next;
      if (next == nt) {
        next_tick += kSec;
      } else {
        timer_at = kNever;
      }
      deliver(Event::of(now, Tick{}));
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
    at(t, ReedEdge{true});
    // The reference counts the pulse as soon as the closing edge was delivered.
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
    return "missing=" + std::to_string(csc_missing) + " stale=" + std::to_string(csc_stale) +
           " accepted=" + std::to_string(core.accepted_pulses()) + " sent=" + std::to_string(pulses_sent) +
           " max_gap=" + std::to_string(max_csc_gap);
  }

  // The cadence-never-blocked property holds for the whole run so far.
  bool cadence_never_blocked() const {
    return csc_missing == 0 && csc_stale == 0 && core.accepted_pulses() == pulses_sent &&
           max_csc_gap <= kSec + kSec / 100;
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

  void deliver(const Event& e) {
    if (off) return;
    track_links(e);
    if (!subscribed_and_active()) last_csc_t = kNever;  // the gap check covers one ACTIVE stretch
    const bool was_active = e.type == EventType::Tick && subscribed_and_active();
    q.clear();
    core.handle(e, q);
    // A Tick that ends ACTIVE (10 min timeout) or powers off owes no notification.
    const bool needs_csc = was_active && core.state() == DeviceState::Active;
    std::vector<Event> replies;
    bool saw_csc = false;
    for (std::size_t i = 0; i < q.size(); ++i) {
      const Command& c = q[i];
      log.push_back({e.ticks, c});
      execute(c, e.ticks, replies, saw_csc);
    }
    if (needs_csc) {
      ++ticks_needing_csc;
      if (!saw_csc) ++csc_missing;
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
      case CommandType::NotifyCsc:
        saw_csc = true;
        on_csc(c.csc, t);
        break;
      case CommandType::NotifyCps:
        on_cps(c.cps, t);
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
