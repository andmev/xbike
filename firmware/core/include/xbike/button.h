#pragma once
// Buttons: raw edges of "+" (Up) and "-" (Down) in, gestures out (architecture 3.4.1, 5.4, cases U1-U16).
//
// Two stages per button. The debouncer accepts a new level once the raw line has kept it for
// `debounce_ticks` (on press and on release alike), so bounce bursts and short glitches vanish.
// The gesture stage turns debounced presses and releases into events:
//
//   single press   DECISION: Press(id) at the end of the chord window, or at the release if that
//                  comes first (the architecture's "60 ms" row is superseded by the 150 ms window).
//                  Felt latency: the debounce plus the chord window after the contact settles
//                  (20 + 150 = 170 ms) for a held press; release + 20 ms for a quick tap.
//   single hold    Repeat(id) at press + 0.6 s, then every 0.25 s; repeats stop for good once the
//                  hold reaches `max_hold_ticks` (a stuck button, U14) until it is released.
//   both held      the second press within the chord window cancels both pending presses; a second
//                  press after the window lets the first press stand (U10). Either way, while both
//                  are held no Press or Repeat comes from either. BothHeld2s / BothHeld10s after
//                  2 s / 10 s of both held. DECISION: BothReleased when the first of the two is let
//                  go, so a countdown never outlives the gesture; the other button stays silent
//                  until it too is released.
//
// Time is the caller's: every call carries ticks. DECISION: a timestamp older than the newest one
// seen is treated as the newest (the edge's level is still taken, the pin is the truth). Nothing is ever
// emitted by the edge itself, only by time passing, so equal or backward timestamps never emit.
#include <array>
#include <cstddef>
#include <cstdint>

#include "xbike/ticks.h"

namespace xbike {

enum class ButtonId : std::uint8_t { Up, Down };

enum class ButtonEventKind : std::uint8_t {
  Press,         // a short press of `id`
  Repeat,        // `id` is still held alone: one more step
  BothHeld2s,    // both held 2 s: information screen
  BothHeld10s,   // both held 10 s: firmware-update mode
  BothReleased,  // the both-buttons hold ended (the first of the two was released)
};

struct ButtonEvent {
  ButtonEventKind kind;
  ButtonId id;      // meaningful for Press and Repeat only
  std::uint64_t at;  // the tick at which the event fell due (not the time of the call)
};

constexpr std::uint64_t kBothInfoHoldTicks = 2ULL * kTicksPerSecond;
constexpr std::uint64_t kBothBootloaderHoldTicks = 10ULL * kTicksPerSecond;

struct ButtonConfig {
  std::uint64_t debounce_ticks = 20ULL * kTicksPerSecond / 1000;       // 655 ticks
  std::uint64_t chord_window_ticks = 150ULL * kTicksPerSecond / 1000;  // plan section 5
  std::uint64_t repeat_delay_ticks = 600ULL * kTicksPerSecond / 1000;  // first repeat after the press
  std::uint64_t repeat_period_ticks = kTicksPerSecond / 4;             // then 4 per second
  std::uint64_t both_info_ticks = kBothInfoHoldTicks;
  std::uint64_t both_bootloader_ticks = kBothBootloaderHoldTicks;
  // DECISION: 60 s, the value proposed in U14. A stuck button walks the level to its limit within
  // 5 s and then emits nothing more until it is released; the other button keeps working.
  std::uint64_t max_hold_ticks = 60ULL * kTicksPerSecond;
};

// The events that fell due in one call, oldest first.
// DECISION: a list per call rather than one event per call, because one call can cover several
// deadlines (a late poll, or an edge arriving after a timer). Repeats are not caught up: a late
// poll gives at most one Repeat and the next one is a period after that poll. With the default
// timings at most three events fall due between two calls (Press, then BothHeld2s and BothHeld10s
// when the second button went down after the window). Unusual configurations (zero windows) can
// make more fall due at once: those beyond four are dropped and counted (Buttons::dropped_events).
struct ButtonEvents {
  static constexpr std::size_t kCapacity = 4;
  std::array<ButtonEvent, kCapacity> items{};
  std::size_t count = 0;

  const ButtonEvent* begin() const { return items.data(); }
  const ButtonEvent* end() const { return items.data() + count; }
  bool empty() const { return count == 0; }
};

class Buttons {
 public:
  // The repeat period is at least one tick, so no configuration can make a poll loop forever.
  explicit Buttons(const ButtonConfig& config = ButtonConfig());

  // The adapter's obligation at boot (U15, U16): read both pins once and call start_held() for
  // each button found pressed, before reporting any edge. Such a button stays silent (no press,
  // no repeat, no chord, so no bootloader loop after a reset) until it has been released.
  // Without the call both buttons start released; a held one is then noticed only by its first
  // edge, a release, which is a no-op.
  void start_held(ButtonId id);

  // A raw edge of one button.
  ButtonEvents on_edge(ButtonId id, bool pressed, std::uint64_t ticks);
  ButtonEvents poll(std::uint64_t now_ticks);

  // Events that fell due when a call's list was already full (see ButtonEvents). Stays 0 with the
  // default configuration.
  std::uint32_t dropped_events() const { return dropped_; }

  // Ticks from `now_ticks` until poll() could emit or change state (0 if already due), or
  // kNoDeadline. The caller arms one timer with it.
  std::uint64_t ticks_until_deadline(std::uint64_t now_ticks) const;

 private:
  // What a debounced-pressed button is doing. A released button is Idle.
  enum class Phase : std::uint8_t {
    Idle,     // released
    Pending,  // pressed, waiting out the chord window before it is reported
    Holding,  // reported, held alone: repeating
    Chord,    // held together with the other button
    Silent,   // held, but finished: stuck, or left over from a chord. Ignored until released.
  };

  struct Key {
    bool raw = false;          // the line as last reported
    bool stable = false;       // the debounced level
    std::uint64_t raw_since = 0;
    Phase phase = Phase::Idle;
    std::uint64_t pressed_at = 0;  // debounced press time
    std::uint64_t timer_at = 0;    // Pending: end of window; Holding: next repeat
  };

  enum class ChordStage : std::uint8_t { WaitInfo, WaitBootloader, Done };

  std::uint64_t next_due() const;
  std::uint64_t debounce_due(const Key& key) const;
  std::uint64_t phase_due(const Key& key) const;
  std::uint64_t chord_due() const;
  void advance(std::uint64_t to, ButtonEvents& out);
  void step(std::uint64_t at, std::uint64_t to, ButtonEvents& out);
  void on_stable_press(std::size_t index, std::uint64_t at);
  void on_stable_release(std::size_t index, std::uint64_t at, ButtonEvents& out);
  void on_phase_timer(std::size_t index, std::uint64_t at, std::uint64_t to, ButtonEvents& out);
  void on_chord_timer(std::uint64_t at, ButtonEvents& out);
  void emit(ButtonEvents& out, ButtonEventKind kind, ButtonId id, std::uint64_t at);

  ButtonConfig cfg_;
  std::array<Key, 2> keys_{};
  std::uint64_t now_ = 0;
  std::uint64_t chord_since_ = 0;
  ChordStage chord_stage_ = ChordStage::Done;
  std::uint32_t dropped_ = 0;
};

}  // namespace xbike
