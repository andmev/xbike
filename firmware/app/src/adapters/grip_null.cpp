// Null `grip` adapter (grip.h): builds without the grips (CONFIG_XBIKE_GRIP=n, e.g. the pulse probe build, which
// uses the same pins). No input, no events; GripPower does nothing.
#include "grip.h"

#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app {

namespace {

class NullGrip final : public Grip {
 public:
	int init(EventQueue &) override
	{
		LOG_INF("grip: not in this build");
		return 0;
	}
	void set_power(bool) override {}
};

} // namespace

Grip &grip_adapter()
{
	static NullGrip adapter;
	return adapter;
}

} // namespace xbike::app
