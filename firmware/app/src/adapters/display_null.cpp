// Null stub of the `display` adapter: no panel; frames and power states are dropped (debug log
// only), until FW3.6 replaces this file (swap it in firmware/app/CMakeLists.txt).
#include "display.h"
#include "display/display_stats.h"

#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app {

namespace {

class NullDisplay final : public Display {
 public:
	int init() override
	{
		LOG_INF("display: null stub, no panel");
		return 0;
	}
	void write_frame(const Framebuffer &) override { LOG_DBG("DisplayFrame (null stub)"); }
	void set_power(UiBrightness level) override
	{
		LOG_DBG("DisplayPower %u (null stub)", static_cast<unsigned>(level));
	}
	bool wait_idle(std::int32_t) override { return true; }
};

} // namespace

Display &display_adapter()
{
	static NullDisplay adapter;
	return adapter;
}

DisplayStats display_stats()
{
	DisplayStats s;
	s.disabled = true;  // no panel in this build (and none searched for)
	return s;
}

} // namespace xbike::app
