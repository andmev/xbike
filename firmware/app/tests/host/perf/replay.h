#pragma once
// Host replay harness for performance measurements (docs/perf-ledger.md): drives the real AppCore
// with a script of events, emulates the adapter layer the way the app thread does (1 Hz ArmTick
// timer, one-shot ArmTimer, SampleBattery replies, DisconnectAll), and hands every DisplayFrame
// to a sink in the SSD1306 page layout (display/frame_convert.h) together with the view it shows.
// It counts events, commands, the core's timer ticks and the app thread's watchdog-feed wake-ups
// (modelled: the thread's take() times out after CONFIG_XBIKE_WDT_FEED_INTERVAL_MS without an
// event), so that rates per state can be computed.
//
// Reusable: R4 (partial updates) can replay the same sessions through its own frame sink.
// Not part of the product image; plain C++17, no Zephyr.
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

#include <xbike/app_core.h>
#include <xbike/app_events.h>
#include <xbike/ticks.h>

#include "display/frame_convert.h"

namespace xbike::perf {

using xbike::app::display::PageFrame;

constexpr std::uint64_t kSec = kTicksPerSecond;
constexpr std::uint64_t kMin = 60ULL * kSec;
// CONFIG_XBIKE_WDT_FEED_INTERVAL_MS (20000): the app thread's longest wait for an event.
constexpr std::uint64_t kWdtFeedTicks = 20ULL * kSec;
constexpr std::size_t kEventTypes = static_cast<std::size_t>(EventType::GripEdge) + 1;  // the last EventType
constexpr std::size_t kCommandTypes = static_cast<std::size_t>(CommandType::GripPower) + 1;  // the last CommandType

const char* event_name(EventType t);
const char* command_name(CommandType t);

struct Counters {
  std::array<std::uint64_t, kEventTypes> events{};
  std::array<std::uint64_t, kCommandTypes> commands{};
  std::uint64_t ticks_periodic = 0;  // core timer ticks: 1 Hz ArmTick expiries
  std::uint64_t ticks_deadline = 0;  // core timer ticks: one-shot ArmTimer expiries
  std::uint64_t feed_wakes = 0;      // app thread woke with no event, only to feed the watchdog
  std::uint64_t handled = 0;         // events handled in all

  std::uint64_t commands_total() const;
  Counters operator-(const Counters& earlier) const;
};

struct FrameRecord {
  std::uint64_t ticks = 0;
  UiView view{};
  PageFrame pages{};
  Framebuffer frame{};  // the core's framebuffer, as the app thread hands it to the display adapter
};

class Replay {
 public:
  using FrameSink = std::function<void(const FrameRecord&)>;
  using PowerSink = std::function<void(std::uint64_t ticks, UiBrightness level)>;

  explicit Replay(const AppConfig& config = AppConfig{});

  void set_frame_sink(FrameSink sink) { sink_ = std::move(sink); }
  // Every DisplayPower command, in order with the frames (the display adapter's set_power).
  void set_power_sink(PowerSink sink) { power_sink_ = std::move(sink); }
  // Delivers every timer tick and adapter reply due up to `e.ticks`, then `e`. Events must come in
  // time order; an event earlier than now() is delivered at now().
  void post(const Event& e);
  void run_until(std::uint64_t ticks);

  std::uint64_t now() const { return now_; }
  const Counters& counters() const { return counters_; }
  const AppCore& core() const { return core_; }
  bool stopped() const { return stopped_; }  // EnterLowBattery or EnterBootloader was executed

  // The emulated adapter layer for one command (what AppThread::execute does). Public so that its
  // timer semantics can be tested directly.
  void apply(const Command& c);

 private:
  void advance_to(std::uint64_t t);
  void handle(const Event& e);
  void account_feed(std::uint64_t t);

  AppCore core_;
  CommandQueue out_;
  FrameSink sink_;
  PowerSink power_sink_;
  Counters counters_;
  std::uint64_t now_ = 0;
  std::uint64_t periodic_at_ = kNoDeadline;
  std::uint64_t deadline_at_ = kNoDeadline;
  std::vector<Event> replies_;  // adapter replies, in time order
  std::uint64_t last_wake_ = 0;  // the app thread's last event or feed wake-up
  bool stopped_ = false;
};

// A time-ordered list of input events (reed edges, buttons, BLE), built per session.
class Script {
 public:
  void add(const Event& e) { events_.push_back(e); }
  // Pedal from `from` to `to`: a pulse (closed 20 ms) per revolution at rpm(t). jitter = relative
  // spread of each period (deterministic pseudo-random, uniform in +-jitter).
  void pedal(std::uint64_t from, std::uint64_t to, const std::function<double(std::uint64_t)>& rpm,
             double jitter = 0.0, std::uint32_t seed = 1);
  void press(ButtonId id, std::uint64_t at, std::uint64_t hold);
  void both(std::uint64_t at, std::uint64_t hold);
  void connect(std::uint64_t at, std::uint16_t conn = 1);  // connected + CSC subscribed
  // Stable sort by time (equal times keep the order they were added in).
  void sort();
  const std::vector<Event>& events() const { return events_; }
  // sort(), then feed every event into `r`.
  void play(Replay& r);
  std::size_t size() const { return events_.size(); }

 private:
  std::vector<Event> events_;
};

// The product's boot: ble_only, battery 3.9 V, the stored level.
Boot product_boot(std::uint8_t level = 8);

}  // namespace xbike::perf
