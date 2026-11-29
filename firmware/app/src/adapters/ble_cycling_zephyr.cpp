// `ble_cycling` adapter on Zephyr's Bluetooth host and the SoftDevice Controller
// (docs/firmware-architecture.md 3.2, 3.3, 5.2; edge cases B1-B4, B7, B11, B13). Package FW2.3.
//
// Threads:
//   app thread         notify_csc/notify_cps/set_battery_level/adv_start/adv_stop/disconnect_all
//   BT RX thread       connected/disconnected callbacks, CCC writes, characteristic reads
//   system workqueue   recycled callback (submits), adv_work: the ONLY place that calls
//                      bt_le_adv_start/bt_le_adv_stop, so advertising changes never race
// One spinlock guards Links, AdvEngine, NotifyStats and the connection references. Callbacks only
// update that state, post an Event and kick adv_work; they never call AppCore or bt_gatt_notify.
//
// Decisions (pure, host-tested): ble/ble_logic.h. Address derivation: ble/ble_address.h.
// GATT tables: ble/gatt_tables.c. Diagnostics layout: ble/diagnostics.h, docs/diagnostics.md.
#include "ble_cycling.h"

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/bluetooth/services/bas.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/spinlock.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>

#include <xbike/cps_codec.h>
#include <xbike/csc_codec.h>

#include "../event_queue.h"
#include "ble/ble_address.h"
#include "ble/ble_logic.h"
#include "ble/diagnostics.h"
#include "ble/gatt_tables.h"

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

#ifndef XBIKE_FW_VERSION
#define XBIKE_FW_VERSION "0.0.0-unknown"
#endif

namespace xbike::app {

namespace {

using namespace ble;

static_assert(CONFIG_BT_MAX_CONN == kMaxLinks, "Links is sized for CONFIG_BT_MAX_CONN");
static_assert(sizeof(BtAddress) == sizeof(bt_addr_t), "address size");

// Appearance 0x0484 "Cycling: Power Sensor" (Bluetooth SIG Assigned Numbers, section 2.6.3
// Appearance Sub-category values: category 0x012 Cycling, sub-category 0x04 Power Sensor;
// value = category << 6 | sub-category). Also CONFIG_BT_DEVICE_APPEARANCE for the GAP service.
// DECISION: Power Sensor rather than 0x0483 Cadence Sensor because the device exposes the
// Cycling Power service and Apple takes cadence from power meters; whether the Watch looks at
// Appearance at all is open (research note gap, experiment X3).
constexpr std::uint16_t kAppearance = 0x0484;
static_assert(CONFIG_BT_DEVICE_APPEARANCE == kAppearance, "GAP appearance = advertised one");

const std::uint8_t kAdFlags[] = {BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR};
const std::uint8_t kAdUuids[] = {BT_UUID_16_ENCODE(BT_UUID_CSC_VAL),
				 BT_UUID_16_ENCODE(BT_UUID_CPS_VAL)};
const std::uint8_t kAdAppearance[] = {static_cast<std::uint8_t>(kAppearance & 0xFF),
				      static_cast<std::uint8_t>(kAppearance >> 8)};
const bt_data kAd[] = {
	{BT_DATA_FLAGS, sizeof(kAdFlags), kAdFlags},
	{BT_DATA_UUID16_ALL, sizeof(kAdUuids), kAdUuids},
	{BT_DATA_GAP_APPEARANCE, sizeof(kAdAppearance), kAdAppearance},
	// The name is in the advertising packet itself, not only in the scan response: a passive scanner
	// (Apple Watch's Health Devices list showed plain "Accessory") never asks for the scan response.
	// Size: flags 3 + UUIDs 6 + appearance 4 + name 2+5 = 20 of 31 bytes.
	{BT_DATA_NAME_COMPLETE, sizeof(CONFIG_BT_DEVICE_NAME) - 1,
	 reinterpret_cast<const std::uint8_t *>(CONFIG_BT_DEVICE_NAME)},
};
static_assert(3 + 6 + 4 + 2 + (sizeof(CONFIG_BT_DEVICE_NAME) - 1) <= 31, "advertising data must fit in 31 bytes");
const bt_data kSd[] = {
	{BT_DATA_NAME_COMPLETE, sizeof(CONFIG_BT_DEVICE_NAME) - 1,
	 reinterpret_cast<const std::uint8_t *>(CONFIG_BT_DEVICE_NAME)},
};

BtResult classify(int err)
{
	switch (err) {
	case 0:
		return BtResult::Ok;
	case -EALREADY:
		return BtResult::Already;
	case -ENOMEM:
		return BtResult::NoMemory;
	case -ENOTCONN:
		return BtResult::NotConnected;
	default:
		return BtResult::Other;
	}
}

std::atomic<DiagnosticsProvider> g_diag_provider{nullptr};
std::atomic<JournalProvider> g_journal_provider{nullptr};

class ZephyrBleCycling final : public BleCycling {
 public:
	int init(EventQueue &events) override;
	void notify_csc(const NotifyCsc &c) override
	{
		notify(Channel::Csc, xbike_ble_csc_measurement_attr(), c.bytes.data(),
		       static_cast<std::uint16_t>(c.bytes.size()));
	}
	void notify_cps(const NotifyCps &c) override
	{
		const std::uint16_t len = c.len <= c.bytes.size() ? c.len : c.bytes.size();
		notify(Channel::Cps, xbike_ble_cps_measurement_attr(), c.bytes.data(), len);
	}
	void set_battery_level(std::uint8_t percent) override;
	void adv_start(std::uint16_t interval_units) override;
	void adv_stop() override;
	void disconnect_all() override;

	// Bluetooth callbacks.
	void on_connected(bt_conn *conn, std::uint8_t err);
	void on_disconnected(bt_conn *conn, std::uint8_t reason);
	void on_recycled() { kick_adv(K_NO_WAIT); }
	void on_ccc(bt_conn *conn, Channel ch, bool enabled);
	void fill_status(DiagnosticsStatus &s);

 private:
	void notify(Channel ch, const bt_gatt_attr *attr, const std::uint8_t *data,
		    std::uint16_t len);
	void post(const Event &e)
	{
		if (events_ != nullptr) {
			events_->post(e);
		}
	}
	void kick_adv(k_timeout_t delay);
	static void adv_work_handler(k_work *work);
	void run_adv();
	// Index of a peripheral-role connection, or -1 for anything else (our own central links,
	// if a later package adds any, are not ours to track).
	static int peripheral_index(bt_conn *conn);

	EventQueue *events_ = nullptr;
	k_spinlock lock_;
	Links links_;
	AdvEngine adv_;
	NotifyStats stats_;
	bt_conn *conns_[kMaxLinks] = {};  // a reference held while the link is in links_
	k_work_delayable adv_work_;
	std::atomic<bool> ready_{false};
	int pending_battery_ = -1;  // SetBatteryLevel before init() (5.6): kept, published at init
};

ZephyrBleCycling g_adapter;

// ---- init ------------------------------------------------------------------------------------

int ZephyrBleCycling::init(EventQueue &events)
{
	events_ = &events;
	k_work_init_delayable(&adv_work_, adv_work_handler);

	// B7: the identity is created from the factory device ID BEFORE bt_enable(), so the host
	// never reads or generates another one. Not stored anywhere (no CONFIG_BT_SETTINGS).
	std::uint8_t id[16];
	const ssize_t id_len = hwinfo_get_device_id(id, sizeof(id));
	if (id_len > 0) {
		const BtAddress a =
			static_address_from_device_id(id, static_cast<std::size_t>(id_len));
		bt_addr_le_t addr{};
		addr.type = BT_ADDR_LE_RANDOM;
		std::memcpy(addr.a.val, a.data(), a.size());
		const int rc = bt_id_create(&addr, nullptr);
		if (rc < 0) {
			LOG_ERR("ble: bt_id_create failed (%d), controller address used", rc);
		}
	} else {
		// DECISION: run with the controller's default (FICR-derived) address rather than not
		// at all; the Watch would need pairing again only on this unexpected path.
		LOG_ERR("ble: no device ID (%d), controller address used", static_cast<int>(id_len));
	}

	const int err = bt_enable(nullptr);
	if (err != 0) {
		LOG_ERR("ble: bt_enable failed (%d)", err);
		return err;
	}

	bt_addr_le_t ids[CONFIG_BT_ID_MAX];
	size_t count = ARRAY_SIZE(ids);
	bt_id_get(ids, &count);
	if (count > 0) {
		char str[BT_ADDR_LE_STR_LEN];
		bt_addr_le_to_str(&ids[0], str, sizeof(str));
		LOG_INF("ble: ready, address %s, firmware %s", str, XBIKE_FW_VERSION);
	}

	k_spinlock_key_t key = k_spin_lock(&lock_);
	ready_ = true;
	const int pending = pending_battery_;
	k_spin_unlock(&lock_, key);
	if (pending >= 0) {
		set_battery_level(static_cast<std::uint8_t>(pending));
	}
	// An AdvStart that arrived before init (none does today) is executed now.
	kick_adv(K_NO_WAIT);
	return 0;
}

// ---- commands (app thread) -------------------------------------------------------------------

void ZephyrBleCycling::notify(Channel ch, const bt_gatt_attr *attr, const std::uint8_t *data,
			      std::uint16_t len)
{
	bt_conn *targets[kMaxLinks] = {};
	k_spinlock_key_t key = k_spin_lock(&lock_);
	const std::uint8_t mask = links_.targets(ch);
	for (std::size_t i = 0; i < kMaxLinks; ++i) {
		if ((mask & (1u << i)) != 0 && conns_[i] != nullptr) {
			targets[i] = bt_conn_ref(conns_[i]);
		}
	}
	k_spin_unlock(&lock_, key);

	for (bt_conn *conn : targets) {
		if (conn == nullptr) {
			continue;
		}
		// B1: -ENOTCONN (link just went away) / -ENOMEM (no buffer): skip this sample and
		// count it; the next one carries the cumulative counters.
		const int rc = bt_gatt_notify(conn, attr, data, len);
		bt_conn_unref(conn);
		key = k_spin_lock(&lock_);
		stats_.record(classify(rc));
		k_spin_unlock(&lock_, key);
		if (rc != 0) {
			LOG_DBG("ble: notify skipped (%d)", rc);
		}
	}
}

void ZephyrBleCycling::set_battery_level(std::uint8_t percent)
{
	k_spinlock_key_t key = k_spin_lock(&lock_);
	const bool ready = ready_;
	if (!ready) {
		pending_battery_ = percent;
	}
	k_spin_unlock(&lock_, key);
	if (!ready) {
		return;
	}
	const int rc = bt_bas_set_battery_level(percent > 100 ? 100 : percent);
	if (rc != 0 && rc != -ENOTCONN) {
		LOG_DBG("ble: battery level not notified (%d)", rc);
	}
}

void ZephyrBleCycling::adv_start(std::uint16_t interval_units)
{
	k_spinlock_key_t key = k_spin_lock(&lock_);
	adv_.command_start(interval_units);
	k_spin_unlock(&lock_, key);
	kick_adv(K_NO_WAIT);
}

void ZephyrBleCycling::adv_stop()
{
	k_spinlock_key_t key = k_spin_lock(&lock_);
	adv_.command_stop();
	k_spin_unlock(&lock_, key);
	kick_adv(K_NO_WAIT);
}

void ZephyrBleCycling::disconnect_all()
{
	bt_conn *targets[kMaxLinks] = {};
	k_spinlock_key_t key = k_spin_lock(&lock_);
	for (std::size_t i = 0; i < kMaxLinks; ++i) {
		if (conns_[i] != nullptr) {
			targets[i] = bt_conn_ref(conns_[i]);
		}
	}
	k_spin_unlock(&lock_, key);
	for (bt_conn *conn : targets) {
		if (conn != nullptr) {
			const int rc = bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
			if (rc != 0) {
				LOG_WRN("ble: disconnect failed (%d)", rc);
			}
			bt_conn_unref(conn);
		}
	}
}

// ---- advertising (system workqueue) ----------------------------------------------------------

void ZephyrBleCycling::kick_adv(k_timeout_t delay)
{
	if (!ready_) {
		return;  // init() kicks once Bluetooth is up
	}
	// K_NO_WAIT replaces a pending retry: a command or a connection change is acted on now.
	k_work_reschedule(&adv_work_, delay);
}

void ZephyrBleCycling::adv_work_handler(k_work *)
{
	g_adapter.run_adv();
}

void ZephyrBleCycling::run_adv()
{
	// At most Stop + Start per run (a changed interval); the guard only bounds a surprise.
	for (int step = 0; step < 4; ++step) {
		k_spinlock_key_t key = k_spin_lock(&lock_);
		const AdvAction action = adv_.next(links_.count());
		k_spin_unlock(&lock_, key);
		if (action.kind == AdvAction::Kind::None) {
			return;
		}

		int rc;
		if (action.kind == AdvAction::Kind::Start) {
			bt_le_adv_param param{};
			param.id = BT_ID_DEFAULT;
			param.options = BT_LE_ADV_OPT_CONN;
			param.interval_min = action.interval_units;
			param.interval_max = action.interval_units;
			param.peer = nullptr;
			rc = bt_le_adv_start(&param, kAd, ARRAY_SIZE(kAd), kSd, ARRAY_SIZE(kSd));
		} else {
			rc = bt_le_adv_stop();
		}

		key = k_spin_lock(&lock_);
		const std::uint32_t retry_ms = adv_.on_result(action, classify(rc));
		k_spin_unlock(&lock_, key);
		if (rc != 0) {
			LOG_WRN("ble: advertising %s failed (%d)",
				action.kind == AdvAction::Kind::Start ? "start" : "stop", rc);
		} else {
			LOG_DBG("ble: advertising %s %u", action.kind == AdvAction::Kind::Start ? "on" : "off",
				action.interval_units);
		}
		if (retry_ms != 0) {
			// B4: retry after a pause. DECISION: the failure is counted in the Diagnostics
			// Status (advertising start failures); a journal record would need a core event
			// that does not exist yet.
			k_work_reschedule(&adv_work_, K_MSEC(retry_ms));
			return;
		}
	}
}

// ---- callbacks (Bluetooth RX thread / system workqueue) --------------------------------------

int ZephyrBleCycling::peripheral_index(bt_conn *conn)
{
	bt_conn_info info;
	if (bt_conn_get_info(conn, &info) != 0 || info.role != BT_CONN_ROLE_PERIPHERAL) {
		return -1;
	}
	return bt_conn_index(conn);
}

void ZephyrBleCycling::on_connected(bt_conn *conn, std::uint8_t err)
{
	if (err != 0) {
		return;
	}
	const int idx = peripheral_index(conn);
	if (idx < 0) {
		return;
	}
	k_spinlock_key_t key = k_spin_lock(&lock_);
	// Our legacy connectable advertiser ended the moment this central connected.
	adv_.on_connected();
	if (links_.connect(static_cast<std::size_t>(idx))) {
		conns_[idx] = bt_conn_ref(conn);
	}
	k_spin_unlock(&lock_, key);
	post(Event::of(now_ticks(), BleConnected{static_cast<std::uint16_t>(idx)}));
	// Connection parameters (90-105 ms, latency 0, 6 s) are requested by the host itself
	// CONFIG_BT_CONN_PARAM_UPDATE_TIMEOUT after connecting (CONFIG_BT_GAP_AUTO_UPDATE_CONN_PARAMS
	// with CONFIG_BT_PERIPHERAL_PREF_*). A refusal is fine: we work with the central's (B13).
	kick_adv(K_NO_WAIT);  // B3/B11: advertise again while slots remain
}

void ZephyrBleCycling::on_disconnected(bt_conn *conn, std::uint8_t reason)
{
	const int idx = peripheral_index(conn);
	if (idx < 0) {
		return;
	}
	bt_conn *ref = nullptr;
	k_spinlock_key_t key = k_spin_lock(&lock_);
	if (links_.disconnect(static_cast<std::size_t>(idx))) {
		ref = conns_[idx];
		conns_[idx] = nullptr;
	}
	k_spin_unlock(&lock_, key);
	if (ref != nullptr) {
		bt_conn_unref(ref);
	}
	LOG_DBG("ble: link %d gone (reason 0x%02x)", idx, reason);
	post(Event::of(now_ticks(), BleDisconnected{static_cast<std::uint16_t>(idx)}));
	// Advertising comes back from `recycled`, once the connection object is free.
}

void ZephyrBleCycling::on_ccc(bt_conn *conn, Channel ch, bool enabled)
{
	const int idx = peripheral_index(conn);
	if (idx < 0) {
		return;
	}
	k_spinlock_key_t key = k_spin_lock(&lock_);
	const bool known = links_.subscribe(static_cast<std::size_t>(idx), ch, enabled);
	k_spin_unlock(&lock_, key);
	if (!known) {
		return;
	}
	const BleCharacteristic which =
		ch == Channel::Csc ? BleCharacteristic::Csc : BleCharacteristic::Cps;
	post(Event::of(now_ticks(),
		       BleSubscribed{static_cast<std::uint16_t>(idx), which, enabled}));
}

void ZephyrBleCycling::fill_status(DiagnosticsStatus &s)
{
	const DiagnosticsProvider provider = g_diag_provider.load();
	if (provider != nullptr) {
		s.info = provider();
	}
	s.uptime_s = static_cast<std::uint32_t>(k_uptime_seconds());
	s.events_lost = events_ != nullptr ? events_->lost() : 0;
	k_spinlock_key_t key = k_spin_lock(&lock_);
	s.notify_skipped = stats_.skipped();
	s.notify_sent = stats_.sent();
	s.adv_start_failures = adv_.start_failures();
	k_spin_unlock(&lock_, key);
}

void connected_cb(bt_conn *conn, std::uint8_t err)
{
	g_adapter.on_connected(conn, err);
}

void disconnected_cb(bt_conn *conn, std::uint8_t reason)
{
	g_adapter.on_disconnected(conn, reason);
}

void recycled_cb()
{
	g_adapter.on_recycled();
}

#if defined(CONFIG_LOG)
void le_param_updated_cb(bt_conn *conn, std::uint16_t interval, std::uint16_t latency,
			 std::uint16_t timeout)
{
	LOG_INF("ble: link %u params %u x 1.25 ms, latency %u, timeout %u0 ms",
		bt_conn_index(conn), interval, latency, timeout);
}
#endif

BT_CONN_CB_DEFINE(xbike_conn_callbacks) = {
	.connected = connected_cb,
	.disconnected = disconnected_cb,
	.recycled = recycled_cb,
#if defined(CONFIG_LOG)
	.le_param_updated = le_param_updated_cb,
#endif
};

} // namespace

BleCycling &ble_cycling_adapter()
{
	return g_adapter;
}

namespace ble {

void set_diagnostics_provider(DiagnosticsProvider provider)
{
	g_diag_provider.store(provider);
}

void set_journal_provider(JournalProvider provider)
{
	g_journal_provider.store(provider);
}

} // namespace ble

} // namespace xbike::app

// ---- values for the GATT tables (C) ----------------------------------------------------------

using namespace xbike;
using namespace xbike::app;

namespace {
template <std::size_t N>
std::size_t copy_out(const std::array<std::uint8_t, N> &v, std::uint8_t *out, std::size_t max)
{
	const std::size_t n = N < max ? N : max;
	std::memcpy(out, v.data(), n);
	return n;
}
} // namespace

extern "C" size_t xbike_ble_value(enum xbike_ble_value which, uint8_t *out, size_t max)
{
	switch (which) {
	case XBIKE_BLE_CSC_FEATURE:
		return copy_out(encode_csc_feature(), out, max);
	case XBIKE_BLE_CPS_FEATURE:
		return copy_out(encode_cps_feature(), out, max);
	case XBIKE_BLE_CSC_LOCATION:
		if (max < 1) {
			return 0;
		}
		out[0] = kCscSensorLocation;
		return 1;
	case XBIKE_BLE_CPS_LOCATION:
		if (max < 1) {
			return 0;
		}
		out[0] = kCpsSensorLocation;
		return 1;
	case XBIKE_BLE_FIRMWARE_VERSION: {
		const std::size_t n = std::min(sizeof(XBIKE_FW_VERSION) - 1, max);
		std::memcpy(out, XBIKE_FW_VERSION, n);
		return n;
	}
	case XBIKE_BLE_DIAG_STATUS: {
		if (max < ble::kStatusSize) {
			return 0;
		}
		ble::DiagnosticsStatus s;
		g_adapter.fill_status(s);
		ble::encode_status(s, out);
		return ble::kStatusSize;
	}
	case XBIKE_BLE_DIAG_JOURNAL: {
		const ble::JournalProvider provider = g_journal_provider.load();
		// No provider yet (the store package installs it): an empty value.
		return provider != nullptr ? provider(out, max) : 0;
	}
	}
	return 0;
}

extern "C" void xbike_ble_ccc_written(struct bt_conn *conn, uint8_t channel, uint16_t value)
{
	g_adapter.on_ccc(conn, channel == 0 ? ble::Channel::Csc : ble::Channel::Cps,
			 (value & BT_GATT_CCC_NOTIFY) != 0);
}
