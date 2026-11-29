// Null stub of the `home` adapter (full build only): logs and does nothing, until the Matter
// package replaces this file (swap it in firmware/app/CMakeLists.txt).
#include "home.h"

#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app {

namespace {

class NullHome final : public Home {
 public:
	int init(EventQueue &) override { return 0; }
	void start_matter() override { LOG_INF("StartMatter (null stub)"); }
	void report_setpoint(std::int16_t c) override { LOG_DBG("ReportHomeSetpoint %d", c); }
	void report_mode(std::uint8_t mode) override { LOG_DBG("ReportHomeMode %u", mode); }
	void report_local_temperature(std::int16_t c) override
	{
		LOG_DBG("ReportHomeLocalTemperature %d", c);
	}
};

} // namespace

Home &home_adapter()
{
	static NullHome adapter;
	return adapter;
}

} // namespace xbike::app
