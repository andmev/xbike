// Null stub of the `display` adapter: no panel; frames and power states are dropped (debug log
// only), until FW3.6 replaces this file (swap it in firmware/app/CMakeLists.txt).
#include "display.h"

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
};

} // namespace

Display &display_adapter()
{
	static NullDisplay adapter;
	return adapter;
}

} // namespace xbike::app
