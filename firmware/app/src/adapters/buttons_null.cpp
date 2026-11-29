// Null stub of the `buttons` adapter: no pins, both buttons released, no events, until FW3.5
// replaces this file (swap it in firmware/app/CMakeLists.txt).
#include "buttons.h"

#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app {

namespace {

class NullButtons final : public ButtonInput {
 public:
	ButtonsState initial_state() override { return ButtonsState{}; }
	int init(EventQueue &) override
	{
		LOG_INF("buttons: null stub, no input");
		return 0;
	}
};

} // namespace

ButtonInput &buttons_adapter()
{
	static NullButtons adapter;
	return adapter;
}

} // namespace xbike::app
