#pragma once
// Adapter `ble_cycling`: Cycling Speed and Cadence, Cycling Power, Battery and Device Information
// services, advertising, connections (docs/firmware-architecture.md 3.2, 5.2). Package FW2.3.
//
// Posts (from Bluetooth host callbacks, thread context: EventQueue::post):
//   BleConnected{conn}, BleDisconnected{conn}, BleSubscribed{conn, Csc|Cps|Battery, enabled}
// Executes (always called on the app thread, never concurrently):
//   NotifyCsc -> notify_csc, NotifyCps -> notify_cps, SetBatteryLevel -> set_battery_level,
//   SetBatteryStatus -> set_battery_status, AdvStart -> adv_start, AdvStop -> adv_stop,
//   DisconnectAll -> disconnect_all
// Threading: command methods run on the app thread and must not block for long (bt_gatt_notify
//   may wait for a buffer; that is acceptable). Callbacks only build an Event and post it; they
//   never call AppCore and never take locks shared with the app thread.
// Order: set_battery_level() and set_battery_status() may arrive BEFORE init() (the Boot event is
//   handled before the radio starts, 5.6): keep the values and publish them once the services exist.
// Battery (Apple ADG ch. 33): a level change is notified on Battery Level only, a power-state
//   change (set_battery_status) on Battery Level Status only.
#include <cstdint>

#include <xbike/app_events.h>

namespace xbike::app {

class EventQueue;

class BleCycling {
 public:
	// Enables Bluetooth and registers the services. Does not advertise (AdvStart does). 0 or -errno.
	virtual int init(EventQueue &events) = 0;

	virtual void notify_csc(const NotifyCsc &c) = 0;
	virtual void notify_cps(const NotifyCps &c) = 0;
	virtual void set_battery_level(std::uint8_t percent) = 0;
	virtual void set_battery_status(const SetBatteryStatus &s) = 0;
	virtual void adv_start(std::uint16_t interval_units) = 0;  // 0.625 ms units
	virtual void adv_stop() = 0;
	virtual void disconnect_all() = 0;

 protected:
	~BleCycling() = default;
};

// The implementation linked into this build (null stub until FW2.3).
BleCycling &ble_cycling_adapter();

// Facts for the repeated boot summary (main.cpp, debug-class builds only; unreferenced, so
// discarded by the linker, in release): the Device Information serial number and the TX power
// the controller reported for the latest connection (read only in builds with logging; the
// advertising TX power itself is not readable in this controller build, see configure_link).
struct BleFacts {
	const char *serial = "unknown";
	bool controller_tx_read = false;  // false until the first connection
	std::int8_t controller_tx_dbm = 0;  // valid if controller_tx_read
	std::int8_t advertised_tx_dbm = 0;  // CONFIG_BT_CTLR_TX_PWR_DBM, the TX Power Level in the ads
};
BleFacts ble_facts();

} // namespace xbike::app
