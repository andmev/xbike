// Portable part of System OFF (power_hw.h): pins that must not draw current while the chip is off.
// Plain devicetree + Zephyr GPIO, so tests/power runs it on gpio_emul.
#include "power_hw.h"

#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>

namespace xbike::app::power_hw {

void reed_pin_off()
{
#if DT_NODE_HAS_STATUS(DT_NODELABEL(xbike_reed), okay)
	// The GPIO configuration survives System OFF. With the device's own pull-up
	// (CONFIG_XBIKE_REED_PULLUP=y) and the magnet resting on the reed, the pull-up would draw
	// about 230 uA from a cell that is already flat. The reed does not wake the chip from System
	// OFF anyway (no SENSE), so the pin is disconnected: no pull, input buffer off. Interrupt first,
	// so nothing fires while the pull goes away.
	const gpio_dt_spec reed = GPIO_DT_SPEC_GET(DT_NODELABEL(xbike_reed), gpios);
	(void)gpio_pin_interrupt_configure_dt(&reed, GPIO_INT_DISABLE);
	(void)gpio_pin_configure_dt(&reed, GPIO_DISCONNECTED);
#endif
}

} // namespace xbike::app::power_hw
