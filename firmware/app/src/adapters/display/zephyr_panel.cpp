#include "zephyr_panel.h"

#include <zephyr/drivers/display.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/pm/device.h>

#include <cerrno>

namespace xbike::app::display {

// The panel node carries `zephyr,deferred-init`: its driver init (the SSD1306 init sequence over
// I2C) runs here, on the display thread, not during boot, so an absent display or a stuck bus
// cannot delay main() (D1, D4). -EALREADY: the device was initialised at boot (no deferred init).
//
// Called again (every back-off time) while it fails (display_engine.cpp search()).
// DECISION: a failed driver init is retried by clearing the kernel's record of it and calling
// device_init() again. Evidence (Zephyr of NCS v3.4.2): kernel/device.c z_impl_device_init()
// returns -EALREADY whenever dev->state->initialized is set, and do_device_init() sets it even when
// the init function failed (storing the error in dev->state->init_res); device_is_ready() is
// `initialized && init_res == 0`. The documented way back, device_deinit(), needs
// CONFIG_DEVICE_DEINIT_SUPPORT and a driver deinit function, which drivers/display/
// display_ssd1306.c does not have (DEVICE_DT_DEFINE(node_id, ssd1306_init, NULL, ...)). Running
// ssd1306_init() again is safe: it only waits for ready-time-ms (an absolute uptime, long past),
// checks the bus, and sends the whole init sequence (ssd1306_init_device: display off, timing,
// hardware config, orientation, charge pump, inversion, contrast, display on); its only state is
// data->pf and data->orientation, which it sets again. struct device_state is public (device.h)
// and reached through the non-const dev->state pointer. Only a device whose init FAILED is reset:
// a working one is never initialised twice. Proven on native_sim with a deferred device whose init
// fails twice (firmware/app/tests/display, test_zephyr_panel_retries_a_failed_driver_init).
int ZephyrPanel::start()
{
	wake_bus();
	if (panel_->state->initialized && panel_->state->init_res != 0U) {
		panel_->state->init_res = 0U;
		panel_->state->initialized = false;
	}
	int rc = device_init(panel_);
	if (rc != 0 && rc != -EALREADY) {
		return rc;
	}
	if (!device_is_ready(panel_)) {
		return -ENODEV;
	}
	// 1 = lit (frame_convert.h). The SSD1306 driver starts in MONO01 unless the node has
	// `inversion-on`; set it anyway so the conversion and the panel cannot disagree.
	return display_set_pixel_format(panel_, PIXEL_FORMAT_MONO01);
}

// One display_write = two I2C transactions on the SSD1306 (ssd1306_write_default): the addressing
// commands (0x20 0x00 0x21 c0 c1 0x22 p0 p1, 9 bytes with the control byte) and the data plus the
// control byte, which the TWIM driver joins in its concatenation buffer (i2c1's
// zephyr,concat-buf-size must hold 1 + the largest write). The driver takes any column window and
// rows in whole pages, but checks neither against the panel size: Region::valid() does.
int ZephyrPanel::write(const Region &r, const std::uint8_t *data)
{
	if (!r.valid() || data == nullptr) {
		return -EINVAL;
	}
	wake_bus();
	display_buffer_descriptor desc{};
	desc.buf_size = static_cast<std::uint32_t>(r.bytes());
	desc.width = r.cols;
	desc.height = static_cast<std::uint16_t>(r.pages * 8);
	desc.pitch = r.cols;
	return display_write(panel_, r.col0, static_cast<std::uint16_t>(r.page0 * 8), &desc, data);
}

// SSD1306 driver: blanking_on sends 0xAE (display off = sleep; the charge pump runs only while the
// display is on), blanking_off sends 0xAF. No supply GPIO on this board.
int ZephyrPanel::blanking_on()
{
	wake_bus();
	return display_blanking_on(panel_);
}

int ZephyrPanel::blanking_off()
{
	wake_bus();
	return display_blanking_off(panel_);
}

int ZephyrPanel::set_contrast(std::uint8_t contrast)
{
	wake_bus();
	return display_set_contrast(panel_, contrast);
}

void ZephyrPanel::recover()
{
#if defined(CONFIG_I2C)
	if (bus_ != nullptr) {
		wake_bus();
		(void)i2c_recover_bus(bus_);  // nrfx TWIM: up to 9 SCL pulses, then a STOP
	}
#endif
}

// TWIM disabled and its pins in the "sleep" pinctrl state (input buffers disconnected) between
// requests. The next call resumes it. Needs CONFIG_PM_DEVICE (set by the power adapter block).
void ZephyrPanel::idle()
{
#if defined(CONFIG_PM_DEVICE)
	if (bus_ != nullptr && !bus_suspended_) {
		bus_suspended_ = pm_device_action_run(bus_, PM_DEVICE_ACTION_SUSPEND) == 0;
	}
#endif
}

void ZephyrPanel::wake_bus()
{
#if defined(CONFIG_PM_DEVICE)
	if (bus_suspended_) {
		const int rc = pm_device_action_run(bus_, PM_DEVICE_ACTION_RESUME);
		bus_suspended_ = rc != 0 && rc != -EALREADY;  // on failure the next call tries again
	}
#endif
}

} // namespace xbike::app::display
