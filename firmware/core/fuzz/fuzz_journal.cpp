// (iv) Persisted bytes read back at boot: Journal::deserialize and the store adapter's value codec
// (firmware/app/src/adapters/store/store_codec.*, pure) with arbitrary bytes. Invariants: no crash or
// UB; a journal that deserializes holds at most kJournalCapacity records and survives a
// serialize -> deserialize round trip unchanged; a rejected journal is left empty; every store value
// that decodes re-encodes to the same bytes, and decoded values respect the documented ranges.
#include <cstring>
#include <vector>

#include "fuzz_input.h"
#include "store_codec.h"
#include "xbike/journal.h"

using namespace xbike;
namespace st = xbike::app::store;

namespace {

void journal(const std::uint8_t* data, std::size_t size) {
  Journal j;
  j.append(JournalType::Boot, 1, 2, 3);  // a rejected input must not leave old records behind
  const bool ok = j.deserialize(data, size);
  FUZZ_CHECK2(j.size() <= kJournalCapacity, j.size(), 0);
  if (!ok) {
    FUZZ_CHECK2(j.size() == 0, j.size(), size);
    return;
  }
  std::vector<std::uint8_t> buf(kJournalHeaderSize + kJournalCapacity * kJournalRecordSize + 16);
  const std::size_t n = j.serialize(buf.data(), buf.size());
  FUZZ_CHECK(n > 0 && n <= buf.size());
  Journal k;
  FUZZ_CHECK(k.deserialize(buf.data(), n));
  FUZZ_CHECK2(k.size() == j.size(), k.size(), j.size());
  for (std::size_t i = 0; i < j.size(); ++i) {
    const JournalRecord a = j.at(i);
    const JournalRecord b = k.at(i);
    FUZZ_CHECK(a.uptime_s == b.uptime_s && a.type == b.type && a.arg8 == b.arg8 && a.arg16 == b.arg16);
  }
  // A too-small buffer gets the newest records that fit (or nothing below the header), never overrun.
  std::vector<std::uint8_t> small(n - 1);
  const std::size_t m = j.serialize(small.data(), small.size());
  FUZZ_CHECK2(m <= small.size() && (m == 0) == (small.size() < kJournalHeaderSize), m, small.size());
}

void same(const std::uint8_t* a, std::size_t na, const std::uint8_t* b, std::size_t nb) {
  FUZZ_CHECK2(na == nb, na, nb);
  FUZZ_CHECK(std::memcmp(a, b, na) == 0);
}

void store(const std::uint8_t* data, std::size_t size) {
  std::uint8_t out[st::kMaxValue + 8];
  std::uint8_t v = 0;
  if (st::decode_version(data, size, v)) same(data, size, out, st::encode_version(v, out));
  std::uint8_t level = 0;
  if (st::decode_level(data, size, level)) {
    FUZZ_CHECK2(level >= 1 && level <= st::kMaxStoredLevel, level, 0);
    same(data, size, out, st::encode_level(level, out));
  }
  st::CrashData c;
  if (st::decode_crash(data, size, c)) {
    FUZZ_CHECK2(c.count <= 5, c.count, 0);
    for (std::size_t i = c.count; i < 5; ++i) FUZZ_CHECK(c.uptimes[i] == 0);
    // Unused uptimes are read as 0 whatever the bytes held, so the canonical form round-trips.
    st::CrashData again;
    FUZZ_CHECK(st::decode_crash(out, st::encode_crash(c, out), again));
    FUZZ_CHECK(again.count == c.count && std::memcmp(again.uptimes, c.uptimes, sizeof c.uptimes) == 0);
  }
  st::JournalPage p;
  if (st::decode_page(data, size, p)) {
    FUZZ_CHECK2(p.base_seq % st::kRecordsPerPage == 0 && p.n >= 1 && p.n <= st::kRecordsPerPage, p.base_seq, p.n);
    for (std::size_t i = 0; i < p.n; ++i) FUZZ_CHECK(p.rec[i].type != 0);
    same(data, size, out, st::encode_page(p, out));
  }
  // Key names: arbitrary NUL-terminated text.
  char name[32];
  const std::size_t len = size < sizeof(name) - 1 ? size : sizeof(name) - 1;
  std::memcpy(name, data, len);
  name[len] = '\0';
  const int page = st::parse_page_name(name);
  FUZZ_CHECK2(page >= -1 && page < static_cast<int>(st::kJournalPages), static_cast<unsigned>(page + 1), 0);
  if (page >= 0) {
    char key[st::kPageKeySize];
    st::page_key(static_cast<std::size_t>(page), key);
    FUZZ_CHECK(std::strlen(key) < st::kPageKeySize);
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  journal(data, size);
  store(data, size);
  return 0;
}
