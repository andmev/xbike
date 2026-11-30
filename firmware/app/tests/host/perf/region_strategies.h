#pragma once
// Candidate strategies for partial display updates (R4 step 2), evaluated by perf_host on the same
// recorded frame sequences (docs/perf-ledger.md section 3). Measurement only: the strategy the
// product uses is display/frame_regions.h; the others stay here so that the comparison can be rerun.
//
// Every strategy turns the difference between the frame the panel shows and the next one into a
// list of rectangles (display_device.h Region: whole pages x any column window, what the SSD1306
// driver takes). Each rectangle is one display_write = two I2C transactions with 12 bytes of
// overhead (frame_diff.h). Candidates:
//   bbox        one rectangle over every change
//   per_page    one rectangle per changed page, over that page's changed columns
//   bands       changed pages grouped into horizontal bands, the grouping that minimises the bus time
//               at an assumed per-transaction time (exact: dynamic programming over the 8 pages)
//   guillotine  up to 3 rectangles, cut along page boundaries or along unchanged column gaps,
//               the cut set that minimises the bus time at an assumed per-transaction time
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

#include "display/display_device.h"
#include "frame_diff.h"

namespace xbike::perf {

using app::display::Region;

enum class Strategy : std::uint8_t { BBox, PerPage, Bands, Guillotine2, Guillotine3 };
inline constexpr int kStrategies = 5;
inline constexpr const char* kStrategyNames[kStrategies] = {"bbox", "per_page", "bands", "guill_2", "guill_3"};
// The per-transaction time the tuned strategies assume when they choose (the middle column).
inline constexpr double kAssumedTxUs = 150.0;

// Which page bytes differ.
struct ChangeMask {
  std::array<std::array<bool, kDisplayWidth>, kPages> changed{};
  ChangeMask(const PageFrame& a, const PageFrame& b) {
    for (int p = 0; p < kPages; ++p)
      for (int x = 0; x < kDisplayWidth; ++x) {
        const std::size_t i = static_cast<std::size_t>(p * kDisplayWidth + x);
        changed[static_cast<std::size_t>(p)][static_cast<std::size_t>(x)] = a.bytes[i] != b.bytes[i];
      }
  }
  bool at(int p, int x) const { return changed[static_cast<std::size_t>(p)][static_cast<std::size_t>(x)]; }
};

inline BusCost cost_of(const std::vector<Region>& rects) {
  BusCost c;
  for (const Region& r : rects) {
    c.bytes += kCmdTransactionBytes + kDataTransactionOverhead + static_cast<int>(r.bytes());
    c.transactions += 2;
  }
  return c;
}

inline double time_us(const BusCost& c, double tx_us) { return wire_us(c) + c.transactions * tx_us; }

inline Region make_region(int p0, int p1, int c0, int c1) {
  return Region{static_cast<std::uint8_t>(p0), static_cast<std::uint8_t>(p1 - p0 + 1), static_cast<std::uint8_t>(c0),
                static_cast<std::uint8_t>(c1 - c0 + 1)};
}

// The smallest rectangle inside pages p0..p1 x columns c0..c1 that holds every change there.
// false if nothing changed there.
inline bool shrink(const ChangeMask& m, int& p0, int& p1, int& c0, int& c1) {
  int np0 = kPages, np1 = -1, nc0 = kDisplayWidth, nc1 = -1;
  for (int p = p0; p <= p1; ++p)
    for (int x = c0; x <= c1; ++x)
      if (m.at(p, x)) {
        np0 = std::min(np0, p);
        np1 = std::max(np1, p);
        nc0 = std::min(nc0, x);
        nc1 = std::max(nc1, x);
      }
  if (np1 < 0) return false;
  p0 = np0, p1 = np1, c0 = nc0, c1 = nc1;
  return true;
}

inline std::vector<Region> plan_bbox(const ChangeMask& m) {
  int p0 = 0, p1 = kPages - 1, c0 = 0, c1 = kDisplayWidth - 1;
  if (!shrink(m, p0, p1, c0, c1)) return {};
  return {make_region(p0, p1, c0, c1)};
}

inline std::vector<Region> plan_per_page(const ChangeMask& m) {
  std::vector<Region> v;
  for (int p = 0; p < kPages; ++p) {
    int p0 = p, p1 = p, c0 = 0, c1 = kDisplayWidth - 1;
    if (shrink(m, p0, p1, c0, c1)) v.push_back(make_region(p0, p1, c0, c1));
  }
  return v;
}

// Bands: best[i] = cheapest cover of the changed pages among the first i changed pages.
inline std::vector<Region> plan_bands(const ChangeMask& m, double tx_us) {
  std::vector<int> pages;
  for (int p = 0; p < kPages; ++p) {
    int p0 = p, p1 = p, c0 = 0, c1 = kDisplayWidth - 1;
    if (shrink(m, p0, p1, c0, c1)) pages.push_back(p);
  }
  const std::size_t n = pages.size();
  std::vector<double> best(n + 1, 1e18);
  std::vector<std::size_t> from(n + 1, 0);
  best[0] = 0;
  for (std::size_t i = 1; i <= n; ++i)
    for (std::size_t j = 0; j < i; ++j) {  // a band of changed pages j..i-1
      int p0 = pages[j], p1 = pages[i - 1], c0 = 0, c1 = kDisplayWidth - 1;
      shrink(m, p0, p1, c0, c1);
      const double t = best[j] + time_us(cost_of({make_region(p0, p1, c0, c1)}), tx_us);
      if (t < best[i]) best[i] = t, from[i] = j;
    }
  std::vector<Region> v;
  for (std::size_t i = n; i > 0; i = from[i]) {
    int p0 = pages[from[i]], p1 = pages[i - 1], c0 = 0, c1 = kDisplayWidth - 1;
    shrink(m, p0, p1, c0, c1);
    v.push_back(make_region(p0, p1, c0, c1));
  }
  std::reverse(v.begin(), v.end());
  return v;
}

// Guillotine cuts: the cheapest cover of the changes inside a rectangle with at most k rectangles.
inline std::vector<Region> guillotine(const ChangeMask& m, int p0, int p1, int c0, int c1, int k, double tx_us) {
  if (!shrink(m, p0, p1, c0, c1)) return {};
  std::vector<Region> best{make_region(p0, p1, c0, c1)};
  double best_t = time_us(cost_of(best), tx_us);
  if (k < 2) return best;
  const auto consider = [&](int ap0, int ap1, int ac0, int ac1, int bp0, int bp1, int bc0, int bc1) {
    for (int k1 = 1; k1 < k; ++k1) {
      std::vector<Region> a = guillotine(m, ap0, ap1, ac0, ac1, k1, tx_us);
      const std::vector<Region> b = guillotine(m, bp0, bp1, bc0, bc1, k - k1, tx_us);
      a.insert(a.end(), b.begin(), b.end());
      const double t = time_us(cost_of(a), tx_us);
      if (t < best_t) best_t = t, best = a;
    }
  };
  for (int p = p0; p < p1; ++p) consider(p0, p, c0, c1, p + 1, p1, c0, c1);
  for (int x = c0; x < c1; ++x) {
    // Cut only where a gap of unchanged columns starts: any other cut inside the gap gives the same.
    bool gap = true;
    for (int p = p0; p <= p1 && gap; ++p) gap = !m.at(p, x + 1);
    bool prev_changed = false;
    for (int p = p0; p <= p1; ++p) prev_changed = prev_changed || m.at(p, x);
    if (gap && prev_changed) consider(p0, p1, c0, x, p0, p1, x + 1, c1);
  }
  return best;
}

inline std::vector<Region> plan(Strategy s, const ChangeMask& m) {
  switch (s) {
    case Strategy::BBox: return plan_bbox(m);
    case Strategy::PerPage: return plan_per_page(m);
    case Strategy::Bands: return plan_bands(m, kAssumedTxUs);
    case Strategy::Guillotine2: return guillotine(m, 0, kPages - 1, 0, kDisplayWidth - 1, 2, kAssumedTxUs);
    case Strategy::Guillotine3: return guillotine(m, 0, kPages - 1, 0, kDisplayWidth - 1, 3, kAssumedTxUs);
  }
  return {};
}

}  // namespace xbike::perf
