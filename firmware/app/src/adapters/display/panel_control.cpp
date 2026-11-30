#include "panel_control.h"

namespace xbike::app::display {

PanelControl::PanelControl(DisplayDevice &device, const ControlConfig &config)
    : device_(device), config_(config)
{
}

void PanelControl::bring_up()
{
	(void)apply_power(UiBrightness::Off);
	shadow_ = PageFrame{};
	traffic_ = Traffic{};
	(void)write(kWholePanel, shadow_.bytes);
}

bool PanelControl::apply_power(UiBrightness target)
{
	const Power want = target == UiBrightness::Off   ? Power::Off
			   : target == UiBrightness::Dim ? Power::Dim
							 : Power::Full;
	if (power_ == want) {
		return true;
	}
	bool ok;
	if (want == Power::Off) {
		ok = check(device_.blanking_on(), "blank");
	} else {
		const std::uint8_t contrast =
			want == Power::Full ? config_.contrast_full : config_.contrast_dim;
		ok = check(device_.set_contrast(contrast), "contrast");
		if (ok && (power_ == Power::Off || power_ == Power::Unknown)) {
			ok = check(device_.blanking_off(), "unblank");
		}
	}
	power_ = ok ? want : Power::Unknown;
	return ok;
}

Shown PanelControl::show(Framebuffer &frame, std::int64_t)
{
	traffic_ = Traffic{};
	to_pages(frame, shadow_);
	return write(kWholePanel, shadow_.bytes) ? Shown::Full : Shown::Failed;
}

bool PanelControl::write(const Region &r, const std::uint8_t *data)
{
	++traffic_.writes;
	traffic_.bus_bytes += write_bus_bytes(r.bytes());
	return check(device_.write(r, data), "write");
}

bool PanelControl::check(int rc, const char *what)
{
	if (rc == 0) {
		consecutive_errors_ = 0;
		return true;
	}
	++errors_;
	++consecutive_errors_;
	last_failure_ = what;
	last_rc_ = rc;
	return false;
}

} // namespace xbike::app::display
