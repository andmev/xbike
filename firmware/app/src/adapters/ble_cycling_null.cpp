// Null stub of the `ble_cycling` adapter: logs and does nothing, so the spine links and runs until
// FW2.3 replaces this file (swap it in firmware/app/CMakeLists.txt).
#include "ble_cycling.h"

#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app {

namespace {

class NullBleCycling final : public BleCycling {
 public:
	int init(EventQueue &) override
	{
		LOG_INF("ble_cycling: null stub, no radio");
		return 0;
	}
	void notify_csc(const NotifyCsc &) override { LOG_DBG("NotifyCsc"); }
	void notify_cps(const NotifyCps &c) override { LOG_DBG("NotifyCps len %u", c.len); }
	void set_battery_level(std::uint8_t percent) override { LOG_DBG("SetBatteryLevel %u", percent); }
	void set_battery_status(const SetBatteryStatus &s) override
	{
		LOG_DBG("SetBatteryStatus usb %u charging %u state %u", s.external_power, s.charging,
			static_cast<unsigned>(s.state));
	}
	void adv_start(std::uint16_t interval_units) override { LOG_DBG("AdvStart %u", interval_units); }
	void adv_stop() override { LOG_DBG("AdvStop"); }
	void disconnect_all() override { LOG_DBG("DisconnectAll"); }
};

} // namespace

BleCycling &ble_cycling_adapter()
{
	static NullBleCycling adapter;
	return adapter;
}

BleFacts ble_facts()
{
	return BleFacts{};
}

} // namespace xbike::app
