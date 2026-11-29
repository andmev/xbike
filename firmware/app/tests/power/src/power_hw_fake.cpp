// Fake SoC half of the power adapter for native_sim (see adapters/power_hw.h).
#include "adapters/power_hw.h"

#include <zephyr/kernel.h>

#include <cerrno>

namespace xbike::app::power_hw {

bool g_fake_vbus = false;
int g_fake_flash_dpd_calls = 0;

int flash_deep_power_down()
{
	++g_fake_flash_dpd_calls;
	return 0;
}

bool vbus_present()
{
	return g_fake_vbus;
}

void system_off()
{
	for (;;) {
		k_sleep(K_FOREVER);  // never called by these tests
	}
}

} // namespace xbike::app::power_hw
