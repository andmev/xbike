// The `display` adapter on the board (FW3.6; docs/firmware-architecture.md 3.3, 5.4, family D): the
// 128 x 64 SSD1306 OLED at 0x3C on i2c1, through Zephyr's SSD1306 driver. The logic (mailbox,
// display thread, power order, back-off) is display/display_engine.h; the bus calls are
// display/zephyr_panel.h. display_null.cpp stays for builds without the panel.
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>

#include "display.h"
#include "display/display_engine.h"
#include "display/display_stats.h"
#include "display/zephyr_panel.h"

#define XBIKE_DISPLAY_NODE DT_NODELABEL(xbike_display)
BUILD_ASSERT(DT_NODE_HAS_STATUS_OKAY(XBIKE_DISPLAY_NODE),
	     "the display adapter needs the xbike_display node (boards/xiao_ble.overlay)");
BUILD_ASSERT(DT_PROP(XBIKE_DISPLAY_NODE, width) == xbike::kDisplayWidth &&
		     DT_PROP(XBIKE_DISPLAY_NODE, height) == xbike::kDisplayHeight,
	     "the panel must match the core's 128 x 64 framebuffer");
// The SSD1306 driver sends the control byte and the data as two messages that the TWIM driver joins
// in its concatenation buffer: the adapter's largest write is that buffer minus the control byte.
#define XBIKE_DISPLAY_CONCAT_BUF DT_PROP_OR(DT_BUS(XBIKE_DISPLAY_NODE), zephyr_concat_buf_size, 0)
BUILD_ASSERT(XBIKE_DISPLAY_CONCAT_BUF >= xbike::kDisplayWidth + 1 &&
		     XBIKE_DISPLAY_CONCAT_BUF <= xbike::kFramebufferBytes + 1,
	     "i2c1 needs zephyr,concat-buf-size of 129 (one page + the control byte) to 1025 (a frame)");

namespace xbike::app {

namespace {

K_THREAD_STACK_DEFINE(g_display_stack, CONFIG_XBIKE_DISPLAY_STACK_SIZE);

display::DisplayEngine &engine()
{
	static display::ZephyrPanel panel(DEVICE_DT_GET(XBIKE_DISPLAY_NODE),
					  DEVICE_DT_GET(DT_BUS(XBIKE_DISPLAY_NODE)));
	static display::DisplayEngine adapter(
		panel, g_display_stack, K_THREAD_STACK_SIZEOF(g_display_stack),
		display::EngineConfig{
			static_cast<std::uint8_t>(CONFIG_XBIKE_DISPLAY_CONTRAST_FULL),
			static_cast<std::uint8_t>(CONFIG_XBIKE_DISPLAY_CONTRAST_DIM),
			CONFIG_XBIKE_DISPLAY_BACKOFF_MS,
			CONFIG_XBIKE_DISPLAY_ERRORS_BEFORE_BACKOFF,
			CONFIG_XBIKE_DISPLAY_THREAD_PRIORITY,
			CONFIG_XBIKE_DISPLAY_FULL_REFRESH_S * 1000u,
			CONFIG_XBIKE_DISPLAY_PROMOTE_PERMILLE,
			XBIKE_DISPLAY_CONCAT_BUF - 1,
		});
	return adapter;
}

} // namespace

Display &display_adapter()
{
	return engine();
}

DisplayStats display_stats()
{
	return engine().stats();
}

} // namespace xbike::app
