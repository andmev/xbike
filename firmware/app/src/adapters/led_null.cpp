// Null stub of the `led` adapter: logs and does nothing, until FW2.5 replaces this file (swap it in
// firmware/app/CMakeLists.txt).
#include "led.h"

#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app {

namespace {

class NullLed final : public Leds {
 public:
	int init() override { return 0; }
	void set(LedPattern pattern) override { LOG_DBG("Led %u", static_cast<unsigned>(pattern)); }
};

} // namespace

Leds &led_adapter()
{
	static NullLed adapter;
	return adapter;
}

} // namespace xbike::app
