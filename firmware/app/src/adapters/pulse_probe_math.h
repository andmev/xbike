// Pulse probe (bench diagnostics): the pure summary math, Zephyr-free so it has host tests.
// Collects the edges of one probe phase and reduces them to counts, pulse widths and the beats per
// minute the board would give if the rising (or the falling) edge were the heartbeat.
// Used only by pulse_probe.cpp, which is compiled in debug-class builds.
#pragma once

#include <cstddef>
#include <cstdint>

namespace xbike::app::probe {

constexpr std::size_t kMaxSamples = 128;  // per list; further values are counted but not stored

struct Stats {
	std::uint32_t count = 0;  // number of values (0 = no data, the rest is 0)
	std::uint32_t min = 0;
	std::uint32_t median = 0;  // even count: the mean of the two middle values (rounded down)
	std::uint32_t max = 0;
};

// Sorts v in place (insertion sort, n is small) and reduces it.
inline Stats stats_of(std::uint32_t *v, std::size_t n)
{
	Stats s;
	if (n == 0) {
		return s;
	}
	for (std::size_t i = 1; i < n; i++) {
		const std::uint32_t x = v[i];
		std::size_t j = i;
		while (j > 0 && v[j - 1] > x) {
			v[j] = v[j - 1];
			j--;
		}
		v[j] = x;
	}
	s.count = static_cast<std::uint32_t>(n);
	s.min = v[0];
	s.max = v[n - 1];
	if (n % 2 == 1) {
		s.median = v[n / 2];
	} else {
		s.median = static_cast<std::uint32_t>(
			(static_cast<std::uint64_t>(v[n / 2 - 1]) + v[n / 2]) / 2);
	}
	return s;
}

// Beats per minute for a beat interval in ms, rounded to nearest. 0 for an interval of 0.
inline std::uint32_t bpm_from_interval_ms(std::uint32_t interval_ms)
{
	if (interval_ms == 0) {
		return 0;
	}
	return (60000u + interval_ms / 2) / interval_ms;
}

struct Summary {
	std::uint32_t rises = 0;
	std::uint32_t falls = 0;
	Stats high;     // durations of the high level (rise to the next fall)
	Stats low;      // durations of the low level (fall to the next rise)
	Stats rise_dt;  // intervals between consecutive rising edges
	Stats fall_dt;  // intervals between consecutive falling edges
	std::uint32_t bpm_rise = 0;  // from the median rising-edge interval; 0 = fewer than 2 edges
	std::uint32_t bpm_fall = 0;
};

class PhaseAccumulator {
public:
	// Clears in place. Not `*this = PhaseAccumulator()`: that builds a 2 kB temporary on the caller's stack,
	// which overflowed the system work queue's 2 kB stack on the board and reset it at every phase end.
	void reset()
	{
		rises_ = falls_ = 0;
		last_rise_ = last_fall_ = 0;
		have_rise_ = have_fall_ = false;
		n_high_ = n_low_ = n_rise_dt_ = n_fall_dt_ = 0;
	}

	// One edge: time in ms (any epoch, wrap-safe through unsigned subtraction) and the new level.
	// Returns the interval since the previous edge of the same kind, or -1 if there is none.
	std::int64_t on_edge(std::uint32_t t_ms, bool level)
	{
		std::int64_t dt = -1;
		if (level) {
			rises_++;
			if (have_rise_) {
				dt = static_cast<std::int64_t>(static_cast<std::uint32_t>(t_ms - last_rise_));
				push(rise_dt_, n_rise_dt_, static_cast<std::uint32_t>(dt));
			}
			if (have_fall_) {
				push(low_, n_low_, t_ms - last_fall_);
			}
			last_rise_ = t_ms;
			have_rise_ = true;
		} else {
			falls_++;
			if (have_fall_) {
				dt = static_cast<std::int64_t>(static_cast<std::uint32_t>(t_ms - last_fall_));
				push(fall_dt_, n_fall_dt_, static_cast<std::uint32_t>(dt));
			}
			if (have_rise_) {
				push(high_, n_high_, t_ms - last_rise_);
			}
			last_fall_ = t_ms;
			have_fall_ = true;
		}
		return dt;
	}

	// Sorts the stored lists; call once at the end of a phase.
	Summary summary()
	{
		Summary s;
		s.rises = rises_;
		s.falls = falls_;
		s.high = stats_of(high_, n_high_);
		s.low = stats_of(low_, n_low_);
		s.rise_dt = stats_of(rise_dt_, n_rise_dt_);
		s.fall_dt = stats_of(fall_dt_, n_fall_dt_);
		s.bpm_rise = bpm_from_interval_ms(s.rise_dt.median);
		s.bpm_fall = bpm_from_interval_ms(s.fall_dt.median);
		return s;
	}

private:
	static void push(std::uint32_t *list, std::size_t &n, std::uint32_t v)
	{
		if (n < kMaxSamples) {
			list[n++] = v;
		}
	}

	std::uint32_t rises_ = 0;
	std::uint32_t falls_ = 0;
	std::uint32_t last_rise_ = 0;
	std::uint32_t last_fall_ = 0;
	bool have_rise_ = false;
	bool have_fall_ = false;
	std::uint32_t high_[kMaxSamples] = {};
	std::uint32_t low_[kMaxSamples] = {};
	std::uint32_t rise_dt_[kMaxSamples] = {};
	std::uint32_t fall_dt_[kMaxSamples] = {};
	std::size_t n_high_ = 0, n_low_ = 0, n_rise_dt_ = 0, n_fall_dt_ = 0;
};

}  // namespace xbike::app::probe
