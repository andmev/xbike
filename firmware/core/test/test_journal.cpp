#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>

#include "third_party/doctest.h"
#include "xbike/journal.h"

using namespace xbike;

namespace {
constexpr std::uint64_t kSec = kTicksPerSecond;

void fill(Journal& j, unsigned n, std::uint8_t arg8_base = 0) {
  for (unsigned i = 0; i < n; ++i) {
    j.append(JournalType::LevelSet, static_cast<std::uint8_t>(arg8_base + i), static_cast<std::uint16_t>(i),
             static_cast<std::uint64_t>(i) * kSec);
  }
}
}  // namespace

TEST_CASE("journal: type values are fixed forever") {
  CHECK(static_cast<int>(JournalType::Boot) == 1);
  CHECK(static_cast<int>(JournalType::SafeModeEntered) == 2);
  CHECK(static_cast<int>(JournalType::LevelSet) == 3);
  CHECK(static_cast<int>(JournalType::TrustStateChanged) == 4);
  CHECK(static_cast<int>(JournalType::CoastEstimate) == 5);
  CHECK(static_cast<int>(JournalType::BatteryState) == 6);
  CHECK(static_cast<int>(JournalType::LowBatteryShutdown) == 7);
  CHECK(static_cast<int>(JournalType::FlashWriteDeferred) == 8);
  CHECK(static_cast<int>(JournalType::PulseQueueOverflow) == 9);
  CHECK(static_cast<int>(JournalType::ThreadState) == 10);
  CHECK(static_cast<int>(JournalType::MatterState) == 11);
  CHECK(static_cast<int>(JournalType::PowerClampHigh) == 12);
  CHECK(static_cast<int>(JournalType::WatchdogReset) == 13);
  CHECK(journal_type_known(1));
  CHECK(static_cast<int>(JournalType::SettingsProblem) == 14);
  CHECK(static_cast<int>(JournalType::CrashPc) == 15);
  CHECK(static_cast<int>(JournalType::CrashLr) == 16);
  CHECK(static_cast<int>(JournalType::CrashFaultHigh) == 17);
  CHECK(static_cast<int>(JournalType::JournalSuppressed) == 18);
  CHECK(journal_type_known(13));
  CHECK(static_cast<int>(JournalType::BootloaderRequested) == 19);
  CHECK(journal_type_known(18));
  CHECK(journal_type_known(19));
  CHECK_FALSE(journal_type_known(0));
  CHECK_FALSE(journal_type_known(20));
  // LevelSet arg16: the origins are fixed forever too.
  CHECK(static_cast<int>(LevelSetOrigin::Home) == 0);
  CHECK(static_cast<int>(LevelSetOrigin::Button) == 2);
  CHECK(static_cast<int>(LevelSetOrigin::Confirm) == 3);
  CHECK_FALSE(journal_type_known(255));
}

TEST_CASE("journal: record golden bytes, little-endian") {
  JournalRecord r{0x01020304u, 5, 0xAB, 0xCDEF};
  std::uint8_t b[kJournalRecordSize];
  encode_record(r, b);
  const std::uint8_t want[8] = {0x04, 0x03, 0x02, 0x01, 0x05, 0xAB, 0xEF, 0xCD};
  CHECK(std::memcmp(b, want, 8) == 0);
  const JournalRecord d = decode_record(want);
  CHECK(d.uptime_s == 0x01020304u);
  CHECK(d.type == 5);
  CHECK(d.arg8 == 0xAB);
  CHECK(d.arg16 == 0xCDEF);
}

TEST_CASE("journal: coast packing") {
  CHECK(pack_coast_estimate(7, 1, 3) == 0x3107);
  CHECK(pack_coast_estimate(16, 3, 15) == 0xF310);
  // kind and intervals are clamped to 4 bits
  CHECK(pack_coast_estimate(1, 200, 99) == 0xFF01);
  CHECK(coast_estimate_level(0x3107) == 7);
  CHECK(coast_estimate_kind(0x3107) == 1);
  CHECK(coast_estimate_intervals(0x3107) == 3);
}

TEST_CASE("journal: append stores uptime in whole seconds") {
  Journal j;
  CHECK(j.size() == 0);
  CHECK(j.dropped() == 0);
  j.append(JournalType::Boot, 3, 0, 5 * kSec + 100);
  REQUIRE(j.size() == 1);
  const JournalRecord r = j.at(0);
  CHECK(r.uptime_s == 5);
  CHECK(r.type == 1);
  CHECK(r.arg8 == 3);
}

TEST_CASE("journal: uptime saturates, huge tick counts do not wrap") {
  Journal j;
  j.append(JournalType::Boot, 0, 0, ~std::uint64_t{0});
  CHECK(j.at(0).uptime_s == 0xFFFFFFFFu);
  j.append(JournalType::Boot, 0, 0, (std::uint64_t{1} << 40));
  CHECK(j.at(1).uptime_s == (std::uint32_t{1} << 25));
}

TEST_CASE("journal: at() out of range returns an empty record") {
  Journal j;
  CHECK(j.at(0).type == 0);
  fill(j, 2);
  CHECK(j.at(2).type == 0);
  CHECK(j.at(1000).type == 0);
}

TEST_CASE("journal: ring overwrites oldest and counts dropped") {
  Journal j;
  fill(j, kJournalCapacity);
  CHECK(j.size() == kJournalCapacity);
  CHECK(j.dropped() == 0);
  CHECK(j.at(0).arg8 == 0);
  fill(j, 3, 100);
  CHECK(j.size() == kJournalCapacity);
  CHECK(j.dropped() == 3);
  // oldest three (0,1,2) gone; oldest is now original #3
  CHECK(j.at(0).arg8 == 3);
  CHECK(j.at(kJournalCapacity - 4).arg8 == kJournalCapacity - 1);
  CHECK(j.at(kJournalCapacity - 1).arg8 == 102);
}

TEST_CASE("journal: clear") {
  Journal j;
  fill(j, kJournalCapacity + 5);
  j.clear();
  CHECK(j.size() == 0);
  CHECK(j.dropped() == 0);
}

TEST_CASE("journal: serialize exact buffer") {
  Journal j;
  fill(j, 3);
  std::uint8_t b[kJournalHeaderSize + 3 * kJournalRecordSize];
  CHECK(j.serialize(b, sizeof b) == sizeof b);
  CHECK(b[0] == 1);
  CHECK(b[1] == 3);
  CHECK(b[2] == 0);
  CHECK(b[3] == 0);
  CHECK(decode_record(b + 4).arg8 == 0);
  CHECK(decode_record(b + 12).arg8 == 1);
  CHECK(decode_record(b + 20).arg8 == 2);
}

TEST_CASE("journal: serialize golden bytes") {
  Journal j;
  j.append(JournalType::BatteryState, 2, 3412, 7 * kSec);
  std::uint8_t b[12];
  CHECK(j.serialize(b, sizeof b) == 12);
  const std::uint8_t want[12] = {1, 1, 0, 0, 7, 0, 0, 0, 6, 2, 0x54, 0x0D};
  CHECK(std::memcmp(b, want, 12) == 0);
}

TEST_CASE("journal: serialize into a short buffer keeps the newest whole records") {
  Journal j;
  fill(j, 5);
  std::uint8_t b[kJournalHeaderSize + 2 * kJournalRecordSize + 7];  // 2 whole records + 7 spare
  const std::size_t n = j.serialize(b, sizeof b);
  CHECK(n == kJournalHeaderSize + 2 * kJournalRecordSize);
  CHECK(b[1] == 2);
  CHECK(decode_record(b + 4).arg8 == 3);  // newest two, oldest first
  CHECK(decode_record(b + 12).arg8 == 4);
}

TEST_CASE("journal: serialize into tiny and zero-length buffers") {
  Journal j;
  fill(j, 5);
  std::uint8_t b[16];
  std::memset(b, 0xEE, sizeof b);
  CHECK(j.serialize(b, 0) == 0);
  CHECK(j.serialize(b, 3) == 0);
  CHECK(b[0] == 0xEE);
  CHECK(j.serialize(nullptr, 100) == 0);
  // header fits, no whole record does
  CHECK(j.serialize(b, 4) == 4);
  CHECK(b[1] == 0);
  CHECK(j.serialize(b, 11) == 4);
  CHECK(b[4] == 0xEE);  // nothing beyond the header was touched
}

TEST_CASE("journal: serialize of an empty journal is just the header") {
  Journal j;
  std::uint8_t b[8];
  CHECK(j.serialize(b, sizeof b) == 4);
  CHECK(b[1] == 0);
}

TEST_CASE("journal: dropped counter saturates at 255 on the wire") {
  Journal j;
  fill(j, kJournalCapacity + 300);
  CHECK(j.dropped() == 300);
  std::uint8_t b[kJournalHeaderSize + kJournalCapacity * kJournalRecordSize];
  CHECK(j.serialize(b, sizeof b) == sizeof b);
  CHECK(b[2] == 255);
  CHECK(b[1] == kJournalCapacity);
}

TEST_CASE("journal: round trip, including a wrapped ring") {
  Journal a;
  fill(a, kJournalCapacity + 10);
  std::uint8_t b[kJournalHeaderSize + kJournalCapacity * kJournalRecordSize];
  const std::size_t n = a.serialize(b, sizeof b);
  Journal c;
  CHECK(c.deserialize(b, n));
  CHECK(c.size() == a.size());
  CHECK(c.dropped() == 10);
  for (std::size_t i = 0; i < a.size(); ++i) {
    CHECK(c.at(i).arg8 == a.at(i).arg8);
    CHECK(c.at(i).uptime_s == a.at(i).uptime_s);
  }
  // restored journal keeps working
  c.append(JournalType::Boot, 9, 0, 0);
  CHECK(c.size() == kJournalCapacity);
  CHECK(c.dropped() == 11);
  CHECK(c.at(kJournalCapacity - 1).arg8 == 9);
}

TEST_CASE("journal: deserialize rejects bad input and leaves an empty journal") {
  Journal good;
  fill(good, 4);
  std::uint8_t b[64];
  const std::size_t n = good.serialize(b, sizeof b);
  REQUIRE(n == 36);

  Journal j;
  fill(j, 2);
  CHECK_FALSE(j.deserialize(nullptr, 10));
  CHECK(j.size() == 0);

  fill(j, 2);
  CHECK_FALSE(j.deserialize(b, 0));
  CHECK(j.size() == 0);
  CHECK_FALSE(j.deserialize(b, 3));
  CHECK_FALSE(j.deserialize(b, n - 1));  // truncated last record
  CHECK(j.size() == 0);

  std::uint8_t bad[64];
  std::memcpy(bad, b, n);
  bad[0] = 2;  // wrong version
  fill(j, 2);
  CHECK_FALSE(j.deserialize(bad, n));
  CHECK(j.size() == 0);
  bad[0] = 0;
  CHECK_FALSE(j.deserialize(bad, n));

  std::memcpy(bad, b, n);
  bad[1] = 5;  // count larger than data
  CHECK_FALSE(j.deserialize(bad, n));
  bad[1] = 255;
  CHECK_FALSE(j.deserialize(bad, n));
  bad[1] = kJournalCapacity + 1;  // larger than capacity
  CHECK_FALSE(j.deserialize(bad, n));

  std::memcpy(bad, b, n);
  bad[4 + 8 + 4] = 0;  // record with type 0 (empty slot) is garbage
  CHECK_FALSE(j.deserialize(bad, n));
  CHECK(j.size() == 0);
  CHECK(j.dropped() == 0);
}

TEST_CASE("journal: deserialize ignores trailing bytes and the reserved byte") {
  Journal good;
  fill(good, 2);
  std::uint8_t b[40];
  std::memset(b, 0x77, sizeof b);
  good.serialize(b, sizeof b);
  b[3] = 0x55;
  Journal j;
  CHECK(j.deserialize(b, sizeof b));
  CHECK(j.size() == 2);
}

TEST_CASE("journal: deserialize survives pseudo-random garbage") {
  std::uint32_t s = 12345;
  Journal j;
  for (int iter = 0; iter < 2000; ++iter) {
    std::uint8_t b[100];
    for (auto& x : b) {
      s = s * 1664525u + 1013904223u;
      x = static_cast<std::uint8_t>(s >> 24);
    }
    if (iter % 2 == 0) b[0] = 1;
    const std::size_t len = (s >> 8) % sizeof b;
    const bool ok = j.deserialize(b, len);
    if (!ok) CHECK(j.size() == 0);
    CHECK(j.size() <= kJournalCapacity);
  }
}

TEST_CASE("journal: unknown types are kept and decode as unknown") {
  Journal j;
  j.append(static_cast<JournalType>(200), 1, 2, 0);
  std::uint8_t b[12];
  CHECK(j.serialize(b, sizeof b) == 12);
  Journal c;
  CHECK(c.deserialize(b, 12));
  CHECK(c.at(0).type == 200);
  CHECK_FALSE(journal_type_known(c.at(0).type));
}

TEST_CASE("journal_budget: 50 per day, then suppressed") {
  JournalBudget b;
  CHECK(JournalBudget::kMaxPerWindow == 50);
  for (int i = 0; i < 50; ++i) CHECK(b.allow(static_cast<std::uint64_t>(i)));
  CHECK_FALSE(b.allow(100));
  CHECK_FALSE(b.allow(200));
  CHECK(b.suppressed() == 2);
  CHECK(b.used() == 50);
}

TEST_CASE("journal_budget: window boundary at 24 h") {
  const std::uint64_t day = 86400ull * kSec;
  JournalBudget b;
  for (int i = 0; i < 50; ++i) CHECK(b.allow(1000));  // window starts at tick 1000
  CHECK_FALSE(b.allow(1000 + day - 1));
  CHECK(b.allow(1000 + day));  // new window
  CHECK(b.used() == 1);
  CHECK(b.suppressed() == 1);  // suppressed count is kept across windows
}

TEST_CASE("journal_budget: near 2^40 ticks") {
  const std::uint64_t t0 = (std::uint64_t{1} << 40) - 10;
  const std::uint64_t day = 86400ull * kSec;
  JournalBudget b;
  for (int i = 0; i < 50; ++i) CHECK(b.allow(t0 + static_cast<std::uint64_t>(i)));
  CHECK_FALSE(b.allow(t0 + day - 1));
  CHECK(b.allow(t0 + day));
  CHECK(b.allow(t0 + day + 1));
  CHECK(b.used() == 2);
}

TEST_CASE("journal_budget: a time step backwards does not reset the window") {
  JournalBudget b;
  for (int i = 0; i < 50; ++i) CHECK(b.allow(1'000'000));
  CHECK_FALSE(b.allow(5));
  CHECK(b.suppressed() == 1);
}

TEST_CASE("journal_budget: take_suppressed reads and clears the counter") {
  JournalBudget b;
  for (int i = 0; i < 53; ++i) (void)b.allow(0);
  CHECK(b.take_suppressed() == 3);
  CHECK(b.suppressed() == 0);
}

TEST_CASE("journal_budget: suppressed counter saturates") {
  JournalBudget b;
  for (int i = 0; i < 50; ++i) (void)b.allow(0);
  b.set_suppressed(0xFFFFFFFEu);
  (void)b.allow(0);
  (void)b.allow(0);
  CHECK(b.suppressed() == 0xFFFFFFFFu);
}

TEST_CASE("crash_loop: five quick abnormal resets enter safe mode, four do not") {
  CrashLoop c;
  CHECK_FALSE(c.should_enter_safe_mode());
  for (int i = 0; i < 4; ++i) {
    c.record_abnormal_reset(10);
    CHECK_FALSE(c.should_enter_safe_mode());
  }
  c.record_abnormal_reset(10);
  CHECK(c.should_enter_safe_mode());
}

TEST_CASE("crash_loop: 599 s total enters, 600 s does not") {
  CrashLoop a;
  for (int i = 0; i < 4; ++i) a.record_abnormal_reset(100);
  a.record_abnormal_reset(199);  // 599
  CHECK(a.should_enter_safe_mode());
  CrashLoop b;
  for (int i = 0; i < 4; ++i) b.record_abnormal_reset(100);
  b.record_abnormal_reset(200);  // 600
  CHECK_FALSE(b.should_enter_safe_mode());
}

TEST_CASE("crash_loop: a boot that lived longer than 10 minutes clears the streak") {
  CrashLoop c;
  for (int i = 0; i < 4; ++i) c.record_abnormal_reset(1);
  c.record_abnormal_reset(601);  // survived: not part of a loop
  CHECK(c.count() == 0);
  c.record_abnormal_reset(1);
  for (int i = 0; i < 3; ++i) c.record_abnormal_reset(1);
  CHECK_FALSE(c.should_enter_safe_mode());  // only four since the long boot
  c.record_abnormal_reset(1);
  CHECK(c.should_enter_safe_mode());
}

TEST_CASE("crash_loop: exactly 600 s uptime is not longer than 10 minutes") {
  CrashLoop c;
  for (int i = 0; i < 4; ++i) c.record_abnormal_reset(1);
  c.record_abnormal_reset(600);
  CHECK(c.count() == 5);
  CHECK_FALSE(c.should_enter_safe_mode());  // sum 604
}

TEST_CASE("crash_loop: only the last five boots count; clean reset clears") {
  CrashLoop c;
  c.record_abnormal_reset(550);
  for (int i = 0; i < 4; ++i) c.record_abnormal_reset(10);  // 590 -> enter
  CHECK(c.should_enter_safe_mode());
  c.record_abnormal_reset(10);  // the 550 slides out: 50
  CHECK(c.count() == 5);
  CHECK(c.should_enter_safe_mode());
  c.record_clean_reset();
  CHECK(c.count() == 0);
  CHECK_FALSE(c.should_enter_safe_mode());
}

TEST_CASE("crash_loop: restore from storage and read back") {
  const std::uint32_t saved[7] = {900, 1, 2, 3, 4, 5, 6};  // oldest first; 900 clears the streak
  CrashLoop c;
  c.restore(saved, 7);
  CHECK(c.count() == 5);
  CHECK(c.uptime_at(0) == 2);
  CHECK(c.uptime_at(4) == 6);
  CHECK(c.uptime_at(5) == 0);
  CHECK(c.should_enter_safe_mode());
  c.restore(nullptr, 3);
  CHECK(c.count() == 0);
  const std::uint32_t with_long[3] = {1, 2000, 3};
  c.restore(with_long, 3);
  CHECK(c.count() == 1);
}

TEST_CASE("crash_loop: huge uptimes clear the streak without overflow") {
  CrashLoop c;
  for (int i = 0; i < 4; ++i) c.record_abnormal_reset(0xFFFFFFFFu);
  CHECK(c.count() == 0);
  CHECK_FALSE(c.should_enter_safe_mode());
}

TEST_CASE("crash fingerprint: round trip, including all zeros and all ones") {
  const std::uint32_t reasons[] = {0u, 3u, 255u};
  const std::uint32_t values[] = {0u, 1u, 0x00012345u, 0x20001000u, 0xFFFFFFFFu, 0xFFFFFFF9u, 0x80000000u};
  for (std::uint32_t pc : values) {
    for (std::uint32_t lr : values) {
      for (std::uint32_t reason : reasons) {
        JournalArgs a[kCrashFingerprintRecords];
        pack_crash_fingerprint(CrashFingerprint{pc, lr, reason}, a);
        const CrashFingerprint d = unpack_crash_fingerprint(a);
        CHECK(d.pc == pc);
        CHECK(d.lr == lr);
        CHECK(d.reason == reason);
      }
    }
  }
}

TEST_CASE("crash fingerprint: documented layout") {
  JournalArgs a[3];
  pack_crash_fingerprint(CrashFingerprint{0xAABBCCDDu, 0x11223344u, 5}, a);
  // CrashPc: pc bits 0-23. CrashLr: lr bits 0-23. CrashFaultHigh: arg8 reason, arg16 pc[31:24] | lr[31:24] << 8.
  CHECK(a[0].arg8 == 0xBB);
  CHECK(a[0].arg16 == 0xCCDD);
  CHECK(a[1].arg8 == 0x22);
  CHECK(a[1].arg16 == 0x3344);
  CHECK(a[2].arg8 == 5);
  CHECK(a[2].arg16 == 0x11AA);
}

TEST_CASE("crash fingerprint: a reason above 255 saturates") {
  JournalArgs a[3];
  pack_crash_fingerprint(CrashFingerprint{1, 2, 0xFFFFFFFFu}, a);
  CHECK(unpack_crash_fingerprint(a).reason == 255);
}

TEST_CASE("journal_budget: a new window reports whether it just started") {
  const std::uint64_t day = 86400ull * kSec;
  JournalBudget b;
  CHECK(b.allow(0));
  CHECK(b.window_started());
  CHECK(b.allow(1));
  CHECK_FALSE(b.window_started());
  for (int i = 0; i < 48; ++i) (void)b.allow(2);
  CHECK_FALSE(b.allow(3));
  CHECK_FALSE(b.window_started());
  CHECK(b.allow(day));
  CHECK(b.window_started());
}

// ---- Mutation campaign (docs/mutation-report.md): exact boundaries of every clamp and field ---------

TEST_CASE("journal: at() out of range is all zeros, also right after the newest record") {
  Journal j;
  fill(j, 3);
  for (std::size_t i : {std::size_t{3}, std::size_t{4}, std::size_t{1000}}) {
    const JournalRecord r = j.at(i);
    CHECK(r.uptime_s == 0);
    CHECK(r.type == 0);
    CHECK(r.arg8 == 0);
    CHECK(r.arg16 == 0);
  }
}

TEST_CASE("journal: clamps at exactly 15 (coast kind, intervals), 255 (reason, dropped on the wire)") {
  CHECK(pack_coast_estimate(1, 16, 0) == 0x0F01);
  CHECK(pack_coast_estimate(1, 0, 16) == 0xF001);
  CHECK(pack_coast_estimate(1, 15, 15) == 0xFF01);
  JournalArgs a[3];
  pack_crash_fingerprint(CrashFingerprint{1, 2, 256}, a);
  CHECK(unpack_crash_fingerprint(a).reason == 255);
  pack_crash_fingerprint(CrashFingerprint{1, 2, 255}, a);
  CHECK(unpack_crash_fingerprint(a).reason == 255);
  Journal j;
  fill(j, kJournalCapacity + 256);
  REQUIRE(j.dropped() == 256);
  std::uint8_t b[kJournalHeaderSize + kJournalCapacity * kJournalRecordSize];
  REQUIRE(j.serialize(b, sizeof b) == sizeof b);
  CHECK(b[2] == 255);
}

TEST_CASE("journal: the reserved header byte is written as 0") {
  Journal j;
  fill(j, 2);
  std::uint8_t b[kJournalHeaderSize + 2 * kJournalRecordSize];
  std::memset(b, 0xAA, sizeof b);
  REQUIRE(j.serialize(b, sizeof b) == sizeof b);
  CHECK(b[3] == 0);
}

TEST_CASE("journal: a header with no records deserializes to an empty journal") {
  const std::uint8_t b[kJournalHeaderSize] = {kJournalFormatVersion, 0, 7, 0};
  Journal j;
  fill(j, 3);
  CHECK(j.deserialize(b, sizeof b));
  CHECK(j.size() == 0);
  CHECK(j.dropped() == 7);
}

TEST_CASE("journal: deserialize into a journal whose ring had wrapped keeps the stored order") {
  Journal src;
  fill(src, 5, 10);
  std::uint8_t b[kJournalHeaderSize + 5 * kJournalRecordSize];
  REQUIRE(src.serialize(b, sizeof b) == sizeof b);
  Journal j;
  fill(j, kJournalCapacity + 7);  // head is no longer slot 0
  REQUIRE(j.deserialize(b, sizeof b));
  REQUIRE(j.size() == 5);
  for (std::size_t i = 0; i < 5; ++i) CHECK(j.at(i).arg8 == 10 + i);
  j.append(JournalType::Boot, 99, 0, 0);
  CHECK(j.at(5).arg8 == 99);
}

TEST_CASE("crash_loop: a sixth reset drops exactly the oldest, the others keep their order") {
  CrashLoop c;
  for (std::uint32_t u : {11u, 22u, 33u, 44u, 55u, 66u}) c.record_abnormal_reset(u);
  REQUIRE(c.count() == 5);
  CHECK(c.uptime_at(0) == 22);
  CHECK(c.uptime_at(1) == 33);
  CHECK(c.uptime_at(2) == 44);
  CHECK(c.uptime_at(3) == 55);
  CHECK(c.uptime_at(4) == 66);
}

TEST_CASE("journal: at(size()) of a full, wrapped ring is all zeros, not the oldest record") {
  Journal j;
  fill(j, kJournalCapacity + 6, 1);
  const JournalRecord r = j.at(j.size());
  CHECK(r.uptime_s == 0);
  CHECK(r.type == 0);
  CHECK(r.arg8 == 0);
  CHECK(r.arg16 == 0);
}
