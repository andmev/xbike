// Null stub of the `power` adapter, until FW2.5 replaces this file (swap it in
// firmware/app/CMakeLists.txt).
//
// STUB VALUES: a healthy battery without USB, so the core boots into IDLE. The real adapter drives
// P0.14 LOW in init_early() and measures AIN7 in measure_boot() (5.6). Until then P0.14 keeps its
// reset state (input, floating) exactly as in the FW0 skeleton.
#include "power.h"

#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app {

namespace {

class NullPower final : public Power {
 public:
	void init_early() override {}
	BootPower measure_boot() override { return BootPower{3900, false, false}; }
	int init(EventQueue &) override { return 0; }
	void sample_battery() override { LOG_DBG("SampleBattery (null stub: no reply)"); }
	void enter_low_battery() override { LOG_WRN("EnterLowBattery (null stub: stays on)"); }
};

} // namespace

Power &power_adapter()
{
	static NullPower adapter;
	return adapter;
}

} // namespace xbike::app
