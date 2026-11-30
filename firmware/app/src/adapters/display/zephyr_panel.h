#pragma once
// DisplayDevice on a Zephyr display device (the SSD1306 driver on the board; the dummy display in a
// simulator test) and, optionally, the I2C bus it sits on.
#include <zephyr/device.h>

#include "display_device.h"

namespace xbike::app::display {

class ZephyrPanel final : public DisplayDevice {
 public:
	// `bus` may be null (a panel without an I2C bus of its own, e.g. the dummy display).
	ZephyrPanel(const device *panel, const device *bus) : panel_(panel), bus_(bus) {}

	int start() override;
	int write(const Region &r, const std::uint8_t *data) override;
	int blanking_on() override;
	int blanking_off() override;
	int set_contrast(std::uint8_t contrast) override;
	void recover() override;
	void idle() override;

 private:
	void wake_bus();

	const device *panel_;
	const device *bus_;
	bool bus_suspended_ = false;
};

} // namespace xbike::app::display
