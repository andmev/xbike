// Null stub of the `reed` adapter: no input, no events, until FW2.2 replaces this file (swap it in
// firmware/app/CMakeLists.txt).
#include "reed.h"

#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app {

namespace {

class NullReed final : public Reed {
 public:
	int init(EventQueue &) override
	{
		LOG_INF("reed: null stub, no input");
		return 0;
	}
};

} // namespace

Reed &reed_adapter()
{
	static NullReed adapter;
	return adapter;
}

} // namespace xbike::app
