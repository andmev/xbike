#pragma once
// Diagnostic journal (docs/firmware-architecture.md 4, 5.7; edge cases S2, S9).
//
// A compact ring of fixed 8-byte records kept in RAM and serialised to bytes. The storage adapter
// persists the bytes to flash, a read-only BLE characteristic exposes them, a Mac tool decodes them.
//
// Record wire format, little-endian, 8 bytes:
//   u32 uptime_seconds | u8 type | u8 arg8 | u16 arg16
// Serialised journal: 4-byte header, then records oldest first.
//   byte 0: format version (1)   byte 1: record count   byte 2: dropped count, saturating at 255
//   byte 3: reserved (0, ignored on read)
// Standalone: only ticks.h is shared with other modules.
#include <cstddef>
#include <cstdint>

#include "xbike/ticks.h"

namespace xbike {

// Values are fixed forever; 0 is an empty slot. New types are only ever appended.
enum class JournalType : std::uint8_t {
  Boot = 1,                // arg8 = reset reason
  SafeModeEntered = 2,
  LevelSet = 3,            // arg8 = level, arg16 = LevelSetOrigin
  TrustStateChanged = 4,   // arg8 = new state, arg16 = reason
  CoastEstimate = 5,       // arg8 = level set by the rider, arg16 = pack_coast_estimate(...)
  BatteryState = 6,        // arg8 = state, arg16 = millivolts
  LowBatteryShutdown = 7,  // arg16 = millivolts
  FlashWriteDeferred = 8,
  PulseQueueOverflow = 9,  // arg16 = count
  ThreadState = 10,
  MatterState = 11,
  PowerClampHigh = 12,     // arg16 = cadence
  WatchdogReset = 13,
  SettingsProblem = 14,    // arg8 = StoreFlags: 1 corrupt value, 2 other schema version, 4 mount failed
  CrashPc = 15,            // crash fingerprint 1 of 3: arg8 = pc bits 16-23, arg16 = pc bits 0-15
  CrashLr = 16,            // crash fingerprint 2 of 3: arg8 = lr bits 16-23, arg16 = lr bits 0-15
  CrashFaultHigh = 17,     // crash fingerprint 3 of 3: arg8 = fault reason, arg16 = pc[31:24] | lr[31:24] << 8
  JournalSuppressed = 18,  // arg16 = records the daily budget kept out of flash in the previous window
  BootloaderRequested = 19,  // both buttons held 10 s: restarting into the UF2 bootloader
};

constexpr std::uint8_t kJournalLastKnownType = 19;

// LevelSet arg16: where the level came from. Values are fixed forever (0 and 1 are the values the
// records of LevelSource had before the buttons).
// NOLINTNEXTLINE(performance-enum-size): the value is a journal arg16 (wire format), sized to match it.
enum class LevelSetOrigin : std::uint16_t {
  Home = 0,     // written in Apple Home (optional track)
  Button = 2,   // stepped with the buttons; one record when the level settles (10 s after the last step)
  Confirm = 3,  // a press closed LEVEL? or CHECK LEVEL: the rider confirmed the level in use
};
constexpr std::size_t kJournalCapacity = 64;
constexpr std::size_t kJournalRecordSize = 8;
constexpr std::size_t kJournalHeaderSize = 4;
constexpr std::uint8_t kJournalFormatVersion = 1;

// True for a type this firmware knows. A reader must keep and show records of any other type
// as "unknown", never fail on them.
bool journal_type_known(std::uint8_t type);

struct JournalRecord {
  std::uint32_t uptime_s;
  std::uint8_t type;  // raw value, so that types from a newer firmware survive a round trip
  std::uint8_t arg8;
  std::uint16_t arg16;
};

void encode_record(const JournalRecord& r, std::uint8_t out[kJournalRecordSize]);
JournalRecord decode_record(const std::uint8_t in[kJournalRecordSize]);

// CoastEstimate arg16: bits 0-7 estimated level, bits 8-11 CoastKind, bits 12-15 number of
// intervals used. Kind and intervals are clamped to 15.
std::uint16_t pack_coast_estimate(std::uint8_t level, std::uint8_t kind, std::uint8_t intervals);
std::uint8_t coast_estimate_level(std::uint16_t packed);
std::uint8_t coast_estimate_kind(std::uint16_t packed);
std::uint8_t coast_estimate_intervals(std::uint16_t packed);

// Crash fingerprint (docs/diagnostics.md). 72 bits (pc 32, lr 32, reason 8) do not fit one record
// (24 payload bits), so three consecutive records carry them: CrashPc, CrashLr, CrashFaultHigh in
// that order. A reader matches them by type and order; if the ring overwrote part of a triple it
// shows what is left.
struct JournalArgs {
  std::uint8_t arg8;
  std::uint16_t arg16;
};
struct CrashFingerprint {
  std::uint32_t pc;
  std::uint32_t lr;
  std::uint32_t reason;  // Zephyr K_ERR_* value; saturates at 255 when packed
};
constexpr std::size_t kCrashFingerprintRecords = 3;
// out[0] goes with CrashPc, out[1] with CrashLr, out[2] with CrashFaultHigh.
void pack_crash_fingerprint(const CrashFingerprint& f, JournalArgs out[kCrashFingerprintRecords]);
CrashFingerprint unpack_crash_fingerprint(const JournalArgs in[kCrashFingerprintRecords]);

class Journal {
 public:
  // Time is converted to whole seconds since boot (saturating at 2^32 - 1). When full, the oldest
  // record is overwritten and counted as dropped.
  void append(JournalType type, std::uint8_t arg8, std::uint16_t arg16, std::uint64_t now_ticks);

  std::size_t size() const { return count_; }
  std::uint32_t dropped() const { return dropped_; }
  // Oldest first. Out of range returns an all-zero record (type 0).
  JournalRecord at(std::size_t i) const;
  void clear();

  // Writes header + records oldest-first and returns the bytes written. Never overruns `len`.
  // If the records do not all fit, the NEWEST ones that fit as whole records are written (the
  // header count says how many); the omitted older ones are not added to the dropped counter.
  // Returns 0 if even the header does not fit.
  std::size_t serialize(std::uint8_t* out, std::size_t len) const;

  // Restores from serialize() output. Returns false and leaves the journal empty on a wrong
  // version, short data, a count above capacity or beyond the data, or a record of type 0.
  // Trailing bytes and the reserved byte are ignored.
  bool deserialize(const std::uint8_t* in, std::size_t len);

 private:
  JournalRecord slots_[kJournalCapacity] = {};
  std::size_t head_ = 0;  // index of the oldest record
  std::size_t count_ = 0;
  std::uint32_t dropped_ = 0;
};

// Wear guard (S9): at most 50 records persisted per 24 h window. Only persistence is limited;
// the RAM ring is unaffected. The window starts at the first allowed record after the previous
// window ended (not aligned to midnight), so the limit holds over any 24 h span the firmware sees.
class JournalBudget {
 public:
  static constexpr std::uint32_t kMaxPerWindow = 50;
  static constexpr std::uint64_t kWindowTicks = 86400ull * kTicksPerSecond;

  // True if one more record may be persisted now. Otherwise counts it as suppressed.
  bool allow(std::uint64_t now_ticks);
  // True if the last allow() call that returned true opened a new window (the first one ever, or
  // the first after the previous window ended).
  bool window_started() const { return window_started_; }
  std::uint32_t used() const { return used_; }
  std::uint32_t suppressed() const { return suppressed_; }
  void set_suppressed(std::uint32_t n) { suppressed_ = n; }  // restoring a persisted counter
  std::uint32_t take_suppressed();                           // read and reset

 private:
  bool started_ = false;
  bool window_started_ = false;
  std::uint64_t window_start_ = 0;
  std::uint32_t used_ = 0;
  std::uint32_t suppressed_ = 0;
};

// Crash-loop detector (S2). Uptime restarts at every boot, so the input is, per abnormal reset,
// "seconds that boot stayed up before it reset" (read it from the last journal record or a
// retained counter). The last five of these are kept. Safe mode when there are five and their sum
// is below 600 s. A boot that stayed up longer than 600 s, or a clean reset, clears the streak.
class CrashLoop {
 public:
  static constexpr std::size_t kResets = 5;
  static constexpr std::uint32_t kWindowSeconds = 600;

  void record_abnormal_reset(std::uint32_t uptime_seconds);
  void record_clean_reset() { n_ = 0; }
  bool should_enter_safe_mode() const;

  // Persistence: oldest first. restore() replays record_abnormal_reset for each entry.
  void restore(const std::uint32_t* uptimes, std::size_t n);
  std::size_t count() const { return n_; }
  std::uint32_t uptime_at(std::size_t i) const;  // 0 when out of range

 private:
  std::uint32_t up_[kResets] = {};
  std::size_t n_ = 0;
};

}  // namespace xbike
