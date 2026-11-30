#include "panel_control.h"

#include <cstring>

namespace xbike::app::display {

PanelControl::PanelControl(DisplayDevice &device, const ControlConfig &config)
    : device_(device), config_(config)
{
	// split_rows() keeps a write within the cap only if the cap holds one page row.
	if (config_.max_write_bytes < kDisplayWidth) {
		config_.max_write_bytes = kDisplayWidth;
	} else if (config_.max_write_bytes > kFramebufferBytes) {
		config_.max_write_bytes = kFramebufferBytes;
	}
}

void PanelControl::bring_up()
{
	(void)apply_power(UiBrightness::Off);
	shadow_ = PageFrame{};
	traffic_ = Traffic{};
	(void)send(kWholePanel, nullptr);
}

bool PanelControl::apply_power(UiBrightness target)
{
	const Power want = target == UiBrightness::Off   ? Power::Off
			   : target == UiBrightness::Dim ? Power::Dim
							 : Power::Full;
	if (power_ == want) {
		return true;
	}
	bool ok = false;
	if (want == Power::Off) {
		ok = check(device_.blanking_on(), "blank");
	} else {
		const std::uint8_t contrast =
			want == Power::Full ? config_.contrast_full : config_.contrast_dim;
		ok = check(device_.set_contrast(contrast), "contrast");
		if (ok && (power_ == Power::Off || power_ == Power::Unknown)) {
			// DECISION: the first frame after a wake rewrites the whole panel. The SSD1306
			// keeps its RAM while blanked (0xAE is sleep, VDD stays on: no supply switch on
			// this board), so the shadow is very likely still right and the wake itself
			// shows the old picture as before; but the panel has no reset pin and a
			// brown-out or ESD event while dark would go unnoticed, and a wake is rare (one
			// per press after the timeout) while a full frame costs 23 ms. Safe choice.
			rewrite_on_wake_ = true;
			ok = check(device_.blanking_off(), "unblank");
		}
	}
	power_ = ok ? want : Power::Unknown;
	return ok;
}

Shown PanelControl::show(Framebuffer &frame, std::int64_t now_ms)
{
	traffic_ = Traffic{};
	now_ms_ = now_ms;
	// Convert page by page into the shadow, noting the changed columns of each page.
	PageSpans spans;
	for (int page = 0; page < kPages; ++page) {
		std::uint8_t row[kDisplayWidth];
		to_page(frame, page, row);
		std::uint8_t *const dst = &shadow_.bytes[static_cast<std::size_t>(page * kDisplayWidth)];
		const ColumnSpan s = diff_columns(dst, row);
		if (!s.empty()) {
			std::memcpy(dst, row, sizeof(row));
		}
		spans[static_cast<std::size_t>(page)] = s;
	}
	const bool refresh_due =
		config_.full_refresh_ms != 0 && now_ms - last_full_ms_ >= config_.full_refresh_ms;
	Region r;
	const bool changed = bounding_region(spans, r);
	if (whole_next() || refresh_due ||
	    (changed && config_.promote_permille != 0 &&
	     r.bytes() * 1000 >= kFramebufferBytes * config_.promote_permille)) {
		return send(kWholePanel, nullptr) ? Shown::Full : Shown::Failed;
	}
	if (!changed) {
		return Shown::Skipped;
	}
	// `frame` is converted: its bytes are scratch now.
	const bool ok = send(r, frame.data());
	return !ok ? Shown::Failed : r == kWholePanel ? Shown::Full : Shown::Partial;
}

Shown PanelControl::repair(std::int64_t now_ms)
{
	traffic_ = Traffic{};
	now_ms_ = now_ms;
	if (content_known_) {
		return Shown::Skipped;
	}
	return send(kWholePanel, nullptr) ? Shown::Full : Shown::Failed;
}

// Writes `r` of the shadow, in as many writes as max_write_bytes needs; stops at the first failure.
// Parts of the whole panel are full width, so contiguous in the shadow: `scratch` (r.bytes() bytes)
// is needed only for a narrower rectangle and may be null for the whole panel.
bool PanelControl::send(const Region &r, std::uint8_t *scratch)
{
	const RegionWrites w = split_rows(r, config_.max_write_bytes);
	bool ok = true;
	for (int i = 0; i < w.count && ok; ++i) {
		const Region &part = w.parts[i];
		++traffic_.writes;
		traffic_.bus_bytes += write_bus_bytes(part.bytes());
		ok = check(device_.write(part, region_data(shadow_, part, scratch)), "write");
	}
	if (ok && r == kWholePanel) {
		content_known_ = true;
		rewrite_on_wake_ = false;
		last_full_ms_ = now_ms_;
	}
	return ok;
}

bool PanelControl::check(int rc, const char *what)
{
	if (rc == 0) {
		consecutive_errors_ = 0;
		return true;
	}
	// The panel may have taken part of the transfer, or a command byte as data: whatever it
	// shows now is unknown.
	invalidate();
	++errors_;
	++consecutive_errors_;
	last_failure_ = what;
	last_rc_ = rc;
	return false;
}

} // namespace xbike::app::display
