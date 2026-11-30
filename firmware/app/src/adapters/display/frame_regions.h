#pragma once
// Which part of the panel a new frame has to rewrite (R4, docs/perf-ledger.md section 3):
// the changed columns of each page, and one rectangle over all of them. Zephyr-free; tested on the
// host against a brute-force oracle (firmware/app/tests/host/test_frame_regions.cpp).
//
// DECISION: one bounding rectangle per frame. Measured on the replayed sessions
// (firmware/app/tests/host/perf/region_strategies.h, the same frame sequences), bus-active seconds
// per riding hour at 0 / 150 / 300 us per I2C transaction: one rectangle 6.60 / 7.54 / 8.47; one
// write per changed page 7.72 / 11.96 / 16.21 (two transactions per page); bands of pages 5.91 /
// 7.08 / 8.26; the best of two rectangles split along a page or an empty column gap 5.72 / 6.92 /
// 8.13; of up to three 5.44 / 6.67 / 7.90. Every candidate but per-page is inside the 12 s budget
// at every column; the splitting strategies save 0.2-1.2 s per hour (2-18 %) for a search per
// frame and several times the code.
// The rectangle needs no RAM: its rows are repacked into a buffer the display thread already owns
// (PanelControl::show).
#include <array>
#include <cstddef>
#include <cstdint>

#include "display_device.h"
#include "frame_convert.h"

namespace xbike::app::display {

// The changed columns of one page: first .. last, or empty.
struct ColumnSpan {
	std::int16_t first = kDisplayWidth;
	std::int16_t last = -1;

	constexpr bool empty() const { return last < first; }
};
using PageSpans = std::array<ColumnSpan, kPages>;

// Which of the kDisplayWidth bytes of a page differ between `a` and `b`.
inline ColumnSpan diff_columns(const std::uint8_t *a, const std::uint8_t *b)
{
	ColumnSpan s;
	for (int x = 0; x < kDisplayWidth; ++x) {
		if (a[x] != b[x]) {
			s.first = static_cast<std::int16_t>(x);
			break;
		}
	}
	if (s.first == kDisplayWidth) {
		return s;
	}
	for (int x = kDisplayWidth - 1; x >= s.first; --x) {
		if (a[x] != b[x]) {
			s.last = static_cast<std::int16_t>(x);
			break;
		}
	}
	return s;
}

inline PageSpans diff_pages(const PageFrame &a, const PageFrame &b)
{
	PageSpans spans;
	for (int p = 0; p < kPages; ++p) {
		const std::size_t at = static_cast<std::size_t>(p) * static_cast<std::size_t>(kDisplayWidth);
		spans[static_cast<std::size_t>(p)] = diff_columns(&a.bytes[at], &b.bytes[at]);
	}
	return spans;
}

// One rectangle over every changed byte: from the first to the last changed page, from the
// leftmost to the rightmost changed column. false (and `out` untouched) if nothing changed.
inline bool bounding_region(const PageSpans &spans, Region &out)
{
	int p0 = -1, p1 = -1, c0 = kDisplayWidth, c1 = -1;
	for (int p = 0; p < kPages; ++p) {
		const ColumnSpan &s = spans[static_cast<std::size_t>(p)];
		if (s.empty()) {
			continue;
		}
		if (p0 < 0) {
			p0 = p;
		}
		p1 = p;
		c0 = s.first < c0 ? s.first : c0;
		c1 = s.last > c1 ? s.last : c1;
	}
	if (p0 < 0) {
		return false;
	}
	out = Region{static_cast<std::uint8_t>(p0), static_cast<std::uint8_t>(p1 - p0 + 1),
		     static_cast<std::uint8_t>(c0), static_cast<std::uint8_t>(c1 - c0 + 1)};
	return true;
}

// The writes that carry `r` when one write may hold at most `max_bytes` data bytes (the I2C
// concatenation buffer minus the control byte): bands of whole pages, as many pages per write as
// fit, top to bottom. A band is at least one page row of r.cols bytes, so every part is within
// max_bytes only when max_bytes >= r.cols; PanelControl clamps its cap to kDisplayWidth.
struct RegionWrites {
	int count = 0;
	Region parts[kPages];
};

inline RegionWrites split_rows(const Region &r, std::size_t max_bytes)
{
	RegionWrites w;
	const std::size_t fit = max_bytes / r.cols;
	const int per = fit == 0 ? 1 : fit >= static_cast<std::size_t>(r.pages) ? r.pages : static_cast<int>(fit);
	for (int p = 0; p < r.pages; p += per) {
		const int pages = r.pages - p < per ? r.pages - p : per;
		w.parts[w.count++] = Region{static_cast<std::uint8_t>(r.page0 + p), static_cast<std::uint8_t>(pages),
					    r.col0, r.cols};
	}
	return w;
}

// The bytes of `r` taken from a whole frame in page layout, as a write of `r` needs them (r.pages
// rows of r.cols bytes). A region one page high or the full panel width is already contiguous in
// `frame`: returned in place. Otherwise the rows are copied to `scratch` (r.bytes() bytes) and
// scratch is returned.
inline const std::uint8_t *region_data(const PageFrame &frame, const Region &r, std::uint8_t *scratch)
{
	const std::uint8_t *const first =
		&frame.bytes[static_cast<std::size_t>(r.page0 * kDisplayWidth + r.col0)];
	if (r.pages == 1 || r.cols == kDisplayWidth) {
		return first;
	}
	for (int p = 0; p < r.pages; ++p) {
		for (int c = 0; c < r.cols; ++c) {
			scratch[p * r.cols + c] = first[p * kDisplayWidth + c];
		}
	}
	return scratch;
}

} // namespace xbike::app::display
