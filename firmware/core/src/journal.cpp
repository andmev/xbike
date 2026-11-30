#include "xbike/journal.h"

namespace xbike {

namespace {
constexpr std::uint32_t kU32Max = 0xFFFFFFFFu;

void put16(std::uint8_t* p, std::uint16_t v) {
  p[0] = static_cast<std::uint8_t>(v & 0xFF);
  p[1] = static_cast<std::uint8_t>(v >> 8);
}
void put32(std::uint8_t* p, std::uint32_t v) {
  for (unsigned i = 0; i < 4; ++i) p[i] = static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF);
}
std::uint16_t get16(const std::uint8_t* p) {
  return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}
std::uint32_t get32(const std::uint8_t* p) {
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}
}  // namespace

bool journal_type_known(std::uint8_t type) { return type >= 1 && type <= kJournalLastKnownType; }

void encode_record(const JournalRecord& r, std::uint8_t out[kJournalRecordSize]) {
  put32(out, r.uptime_s);
  out[4] = r.type;
  out[5] = r.arg8;
  put16(out + 6, r.arg16);
}

JournalRecord decode_record(const std::uint8_t in[kJournalRecordSize]) {
  return JournalRecord{get32(in), in[4], in[5], get16(in + 6)};
}

void pack_crash_fingerprint(const CrashFingerprint& f, JournalArgs out[kCrashFingerprintRecords]) {
  out[0] = JournalArgs{static_cast<std::uint8_t>((f.pc >> 16) & 0xFF), static_cast<std::uint16_t>(f.pc & 0xFFFF)};
  out[1] = JournalArgs{static_cast<std::uint8_t>((f.lr >> 16) & 0xFF), static_cast<std::uint16_t>(f.lr & 0xFFFF)};
  out[2] = JournalArgs{static_cast<std::uint8_t>(f.reason > 255 ? 255 : f.reason),
                       static_cast<std::uint16_t>(((f.pc >> 24) & 0xFF) | (((f.lr >> 24) & 0xFF) << 8))};
}

CrashFingerprint unpack_crash_fingerprint(const JournalArgs in[kCrashFingerprintRecords]) {
  CrashFingerprint f{};
  f.pc = (static_cast<std::uint32_t>(in[2].arg16 & 0xFF) << 24) | (static_cast<std::uint32_t>(in[0].arg8) << 16) |
         in[0].arg16;
  f.lr = (static_cast<std::uint32_t>(in[2].arg16 >> 8) << 24) | (static_cast<std::uint32_t>(in[1].arg8) << 16) |
         in[1].arg16;
  f.reason = in[2].arg8;
  return f;
}

std::uint16_t pack_coast_estimate(std::uint8_t level, std::uint8_t kind, std::uint8_t intervals) {
  const unsigned k = kind > 15 ? 15u : kind;
  const unsigned n = intervals > 15 ? 15u : intervals;
  return static_cast<std::uint16_t>(level | (k << 8) | (n << 12));
}
std::uint8_t coast_estimate_level(std::uint16_t packed) { return static_cast<std::uint8_t>(packed & 0xFF); }
std::uint8_t coast_estimate_kind(std::uint16_t packed) { return static_cast<std::uint8_t>((packed >> 8) & 0xF); }
std::uint8_t coast_estimate_intervals(std::uint16_t packed) { return static_cast<std::uint8_t>(packed >> 12); }

void Journal::append(JournalType type, std::uint8_t arg8, std::uint16_t arg16, std::uint64_t now_ticks) {
  const std::uint64_t secs = now_ticks / kTicksPerSecond;
  const JournalRecord r{secs > kU32Max ? kU32Max : static_cast<std::uint32_t>(secs),
                        static_cast<std::uint8_t>(type), arg8, arg16};
  if (count_ == kJournalCapacity) {
    slots_[head_] = r;
    head_ = (head_ + 1) % kJournalCapacity;
    if (dropped_ != kU32Max) ++dropped_;
  } else {
    slots_[(head_ + count_) % kJournalCapacity] = r;
    ++count_;
  }
}

JournalRecord Journal::at(std::size_t i) const {
  if (i >= count_) return JournalRecord{0, 0, 0, 0};
  return slots_[(head_ + i) % kJournalCapacity];
}

void Journal::clear() {
  head_ = 0;
  count_ = 0;
  dropped_ = 0;
}

std::size_t Journal::serialize(std::uint8_t* out, std::size_t len) const {
  if (out == nullptr || len < kJournalHeaderSize) return 0;
  std::size_t fit = (len - kJournalHeaderSize) / kJournalRecordSize;
  const std::size_t n = fit < count_ ? fit : count_;
  out[0] = kJournalFormatVersion;
  out[1] = static_cast<std::uint8_t>(n);
  out[2] = dropped_ > 255 ? 255 : static_cast<std::uint8_t>(dropped_);
  out[3] = 0;
  const std::size_t first = count_ - n;  // skip the oldest ones that do not fit
  for (std::size_t i = 0; i < n; ++i) {
    encode_record(at(first + i), out + kJournalHeaderSize + i * kJournalRecordSize);
  }
  return kJournalHeaderSize + n * kJournalRecordSize;
}

bool Journal::deserialize(const std::uint8_t* in, std::size_t len) {
  clear();
  if (in == nullptr || len < kJournalHeaderSize || in[0] != kJournalFormatVersion) return false;
  const std::size_t n = in[1];
  if (n > kJournalCapacity || n > (len - kJournalHeaderSize) / kJournalRecordSize) return false;
  for (std::size_t i = 0; i < n; ++i) {
    const JournalRecord r = decode_record(in + kJournalHeaderSize + i * kJournalRecordSize);
    if (r.type == 0) {
      clear();
      return false;
    }
    slots_[i] = r;
  }
  count_ = n;
  dropped_ = in[2];
  return true;
}

bool JournalBudget::allow(std::uint64_t now_ticks) {
  window_started_ = false;
  if (!started_ || elapsed_ticks(now_ticks, window_start_) >= kWindowTicks) {
    started_ = true;
    window_start_ = now_ticks;
    used_ = 0;
    window_started_ = true;  // a fresh window always has room for this record
  }
  if (used_ < kMaxPerWindow) {
    ++used_;
    return true;
  }
  if (suppressed_ != kU32Max) ++suppressed_;
  return false;
}

std::uint32_t JournalBudget::take_suppressed() {
  const std::uint32_t n = suppressed_;
  suppressed_ = 0;
  return n;
}

void CrashLoop::record_abnormal_reset(std::uint32_t uptime_seconds) {
  if (uptime_seconds > kWindowSeconds) {
    n_ = 0;
    return;
  }
  if (n_ == kResets) {
    for (std::size_t i = 1; i < kResets; ++i) up_[i - 1] = up_[i];
    --n_;
  }
  up_[n_++] = uptime_seconds;
}

bool CrashLoop::should_enter_safe_mode() const {
  if (n_ < kResets) return false;
  std::uint32_t sum = 0;
  for (std::size_t i = 0; i < n_; ++i) sum += up_[i];  // each <= 600, five of them: no overflow
  return sum < kWindowSeconds;
}

void CrashLoop::restore(const std::uint32_t* uptimes, std::size_t n) {
  n_ = 0;
  if (uptimes == nullptr) return;
  for (std::size_t i = 0; i < n; ++i) record_abnormal_reset(uptimes[i]);
}

std::uint32_t CrashLoop::uptime_at(std::size_t i) const { return i < n_ ? up_[i] : 0; }

}  // namespace xbike
