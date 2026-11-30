// `ble_cycling` adapter on Zephyr's Bluetooth host and the SoftDevice Controller
// (docs/firmware-architecture.md 3.2, 3.3, 5.2; edge cases B1-B4, B7, B11, B13). Package FW2.3.
//
// Threads:
//   app thread         notify_csc/notify_cps/set_battery_level/set_battery_status/adv_start/
//                      adv_stop/disconnect_all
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

#include <xbike/adv_policy.h>
#include <xbike/cps_codec.h>
#include <xbike/csc_codec.h>
#include <xbike/ticks.h>

#include "../event_queue.h"
#include "ble/adv_data.h"
#include "ble/battery_status.h"
#include "ble/ble_address.h"
#include "ble/ble_logic.h"
#include "ble/conn_params.h"
#include "ble/diagnostics.h"
#include "ble/gatt_tables.h"
#include "ble/serial_number.h"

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
constexpr std::uint16_t kAppearance = ble::kAppearance;  // 0x0484
static_assert(CONFIG_BT_DEVICE_APPEARANCE == kAppearance, "GAP appearance = advertised one");

// ---- Apple Accessory Design Guidelines R32u1, chapter 57 (docs/apple-ble-compliance.md) ---------
// The layout and the rules live in ble/adv_data.h and ble/conn_params.h (host-tested); these
// asserts tie them to the configuration, so an edit that breaks a rule fails the build.

// A5 TX Power Level. The controller programs RADIO_TXP_DEFAULT
// (nrf/subsys/bluetooth/controller/radio_nrf5_txp.h): the CONFIG_BT_CTLR_TX_PWR_* choice, which is
// also what CONFIG_BT_CTLR_TX_PWR_DBM holds, except that with the 0 dBm choice a non-zero
// CONFIG_BT_CTLR_TX_PWR_ANTENNA is used instead. With the antenna option at 0 the advertised value
// is the programmed one; change the power with the choice (prj.conf CONFIG_BT_CTLR_TX_PWR_*).
static_assert(CONFIG_BT_CTLR_TX_PWR_ANTENNA == 0,
	      "the advertised TX Power Level follows CONFIG_BT_CTLR_TX_PWR_DBM: set the power with the "
	      "CONFIG_BT_CTLR_TX_PWR_* choice, not with CONFIG_BT_CTLR_TX_PWR_ANTENNA");
constexpr std::int8_t kTxPowerDbm = CONFIG_BT_CTLR_TX_PWR_DBM;

static_assert(ble::kAdTypeFlags == BT_DATA_FLAGS && ble::kAdTypeUuid16All == BT_DATA_UUID16_ALL &&
		      ble::kAdTypeAppearance == BT_DATA_GAP_APPEARANCE &&
		      ble::kAdTypeTxPower == BT_DATA_TX_POWER &&
		      ble::kAdTypeNameComplete == BT_DATA_NAME_COMPLETE,
	      "AD type codes");
static_assert(ble::kAdFlagsValue == (BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR), "flags value");
static_assert(ble::kUuidCsc == BT_UUID_CSC_VAL && ble::kUuidCps == BT_UUID_CPS_VAL, "service UUIDs");
// A6/A9: the name is not empty, has no ':' or ';', and the whole packet fits (23 of 31 bytes).
static_assert(ble::valid_local_name(CONFIG_BT_DEVICE_NAME, sizeof(CONFIG_BT_DEVICE_NAME) - 1),
	      "CONFIG_BT_DEVICE_NAME: not empty, no ':' or ';', advertising data within 31 bytes");
// A10: the core's schedule (the adv_policy.h defaults, which AppConfig uses) is on Apple's list.
static_assert(ble::is_apple_fast_adv_interval(xbike::AdvConfig{}.fast_interval_units), "20 ms first");
static_assert(ble::is_apple_slow_adv_interval(xbike::AdvConfig{}.slow_interval_units),
	      "then one of Apple's intervals");
static_assert(xbike::AdvConfig{}.fast_duration_ticks >=
		      ble::kAppleFastAdvMinSeconds * xbike::kTicksPerSecond,
	      "20 ms for at least 30 s");
// A3/A4: connectable and undirected (peer = nullptr in run_adv), legacy ADV_IND, all three channels.
constexpr std::uint32_t kAdvOptions = BT_LE_ADV_OPT_CONN;
static_assert((kAdvOptions & (BT_LE_ADV_OPT_DISABLE_CHAN_37 | BT_LE_ADV_OPT_DISABLE_CHAN_38 |
			      BT_LE_ADV_OPT_DISABLE_CHAN_39)) == 0,
	      "advertise on channels 37, 38 and 39");
static_assert((kAdvOptions & (BT_LE_ADV_OPT_DIR_MODE_LOW_DUTY | BT_LE_ADV_OPT_EXT_ADV)) == 0,
	      "no directed and no extended advertising");

// C1, C3-C12: the parameters the host requests after connecting obey the general and the Apple
// Watch rules. The latency is 0 by default; CONFIG_XBIKE_BLE_PERIPHERAL_LATENCY_4 (R6) makes it
// ble::kRecommendedLatency, to be measured on the bench (H9).
static_assert(IS_ENABLED(CONFIG_BT_GAP_AUTO_UPDATE_CONN_PARAMS),
	      "C1: the peripheral requests its parameters itself");
constexpr ble::ConnParams kConfiguredConnParams{
	CONFIG_BT_PERIPHERAL_PREF_MIN_INT, CONFIG_BT_PERIPHERAL_PREF_MAX_INT,
	CONFIG_BT_PERIPHERAL_PREF_LATENCY, CONFIG_BT_PERIPHERAL_PREF_TIMEOUT};
static_assert(ble::general_violations(kConfiguredConnParams) == 0,
	      "CONFIG_BT_PERIPHERAL_PREF_*: breaks a rule of Apple ADG 57.6 (bits: ble/conn_params.h)");
static_assert(ble::watch_violations(kConfiguredConnParams) == 0,
	      "CONFIG_BT_PERIPHERAL_PREF_*: breaks an Apple Watch rule of ADG 57.6");

// The requested parameters are the ones host-tested in conn_params.h (no second copy can drift);
// only the latency may differ from ble::kRequested, and only to the recommended value (R6).
static_assert(kConfiguredConnParams.min_interval == ble::kRequested.min_interval &&
		      kConfiguredConnParams.max_interval == ble::kRequested.max_interval &&
		      kConfiguredConnParams.timeout == ble::kRequested.timeout,
	      "CONFIG_BT_PERIPHERAL_PREF_MIN_INT/MAX_INT/TIMEOUT must equal ble::kRequested");
static_assert(CONFIG_BT_PERIPHERAL_PREF_LATENCY != 0 || kConfiguredConnParams == ble::kRequested,
	      "with latency 0 the request is exactly ble::kRequested");
// Raising the latency relies on the controller's peripheral latency mode "enable" (wake for every
// packet to send), which init() sets per link (configure_link); see apple-ble-compliance.md H9.
static_assert(CONFIG_BT_PERIPHERAL_PREF_LATENCY == 0 ||
		      CONFIG_BT_PERIPHERAL_PREF_LATENCY == ble::kRecommendedLatency,
	      "a latency other than 0 or ble::kRecommendedLatency has not been reviewed (H9)");
// R6: the latency follows CONFIG_XBIKE_BLE_PERIPHERAL_LATENCY_4 (default n) and nothing else.
static_assert(IS_ENABLED(CONFIG_XBIKE_BLE_PERIPHERAL_LATENCY_4) ==
		      (CONFIG_BT_PERIPHERAL_PREF_LATENCY == ble::kRecommendedLatency),
	      "set CONFIG_XBIKE_BLE_PERIPHERAL_LATENCY_4, not CONFIG_BT_PERIPHERAL_PREF_LATENCY");

// The advertising data IS the encoded payload of adv_data.h: the bt_data array below points into
// these bytes, so the order, the lengths and the TX power value cannot differ from the host-tested
// encoder. The name is in the advertising packet itself, not only in the scan response: a passive
// scanner (Apple Watch's Health Devices list showed plain "Accessory") never asks for the scan
// response.
constexpr ble::AdvPayload kAdvBytes = ble::encode_adv_payload(
	CONFIG_BT_DEVICE_NAME, sizeof(CONFIG_BT_DEVICE_NAME) - 1, kTxPowerDbm);
static_assert(kAdvBytes.len == ble::adv_payload_size(sizeof(CONFIG_BT_DEVICE_NAME) - 1) &&
		      kAdvBytes.len <= ble::kLegacyAdvMax,
	      "advertising data must fit in 31 bytes");
static_assert(ble::ad_count(kAdvBytes) == ble::kAdvStructures, "five AD structures");
static_assert(ble::ad_type(kAdvBytes, 0) == BT_DATA_FLAGS &&
		      ble::ad_type(kAdvBytes, 1) == BT_DATA_UUID16_ALL &&
		      ble::ad_type(kAdvBytes, 2) == BT_DATA_GAP_APPEARANCE &&
		      ble::ad_type(kAdvBytes, 3) == BT_DATA_TX_POWER &&
		      ble::ad_type(kAdvBytes, 4) == BT_DATA_NAME_COMPLETE,
	      "AD structure order");
static_assert(kAdvBytes.bytes[ble::ad_offset(kAdvBytes, 0) + 2] == (BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR),
	      "flags byte");
static_assert(kAdvBytes.bytes[ble::ad_offset(kAdvBytes, 1) + 2] == (BT_UUID_CSC_VAL & 0xFF) &&
		      kAdvBytes.bytes[ble::ad_offset(kAdvBytes, 1) + 3] == (BT_UUID_CSC_VAL >> 8) &&
		      kAdvBytes.bytes[ble::ad_offset(kAdvBytes, 1) + 4] == (BT_UUID_CPS_VAL & 0xFF) &&
		      kAdvBytes.bytes[ble::ad_offset(kAdvBytes, 1) + 5] == (BT_UUID_CPS_VAL >> 8),
	      "service UUID bytes");
static_assert(kAdvBytes.bytes[ble::ad_offset(kAdvBytes, 2) + 2] == (CONFIG_BT_DEVICE_APPEARANCE & 0xFF) &&
		      kAdvBytes.bytes[ble::ad_offset(kAdvBytes, 2) + 3] == (CONFIG_BT_DEVICE_APPEARANCE >> 8),
	      "appearance bytes");
static_assert(kAdvBytes.bytes[ble::ad_offset(kAdvBytes, 3) + 2] ==
		      static_cast<std::uint8_t>(static_cast<std::int8_t>(CONFIG_BT_CTLR_TX_PWR_DBM)),
	      "TX Power Level byte = CONFIG_BT_CTLR_TX_PWR_DBM");

constexpr bt_data ad_entry(std::size_t i)
{
	return bt_data{ble::ad_type(kAdvBytes, i), ble::ad_data_len(kAdvBytes, i),
		       kAdvBytes.bytes.data() + ble::ad_offset(kAdvBytes, i) + 2};
}
const bt_data kAd[] = {ad_entry(0), ad_entry(1), ad_entry(2), ad_entry(3), ad_entry(4)};
static_assert(ARRAY_SIZE(kAd) == ble::kAdvStructures, "one bt_data per AD structure");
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
	void set_battery_status(const SetBatteryStatus &s) override;
	void adv_start(std::uint16_t interval_units) override;
	void adv_stop() override;
	void disconnect_all() override;

	// Bluetooth callbacks.
	void on_connected(bt_conn *conn, std::uint8_t err);
	void on_disconnected(bt_conn *conn, std::uint8_t reason);
	void on_recycled() { kick_adv(K_NO_WAIT); }
	void on_ccc(bt_conn *conn, Channel ch, bool enabled);
	void fill_status(DiagnosticsStatus &s);
	const char *serial() const { return serial_.data(); }

 private:
	void apply_battery_status(const ble::BlsPowerState &next);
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
	static void link_work_handler(k_work *work);
	void run_link_setup();
	static void configure_link(bt_conn *conn, int idx);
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
	// Per-link setup after a connection (D2 data length request, latency mode), on the system
	// workqueue: synchronous HCI commands, never on the BT RX thread or the notification path.
	k_work link_work_;
	std::uint8_t setup_pending_ = 0;  // bit i: link i still needs configure_link (under lock_)
	std::atomic<bool> ready_{false};
	int pending_battery_ = -1;  // SetBatteryLevel before init() (5.6): kept, published at init
	// SetBatteryStatus before init(): kept, published at init. Both only on the app thread.
	bool status_pending_ = false;
	SetBatteryStatus pending_status_{};
	ble::BlsPowerState bls_ = ble::kBlsInitial;  // what Zephyr's BAS holds now
	// DIS Serial Number (serial_number.h), set in init() before bt_enable(); read on the BT RX
	// thread only after that. "UNKNOWN" if the chip gave no device ID.
	ble::SerialString serial_ = {'U', 'N', 'K', 'N', 'O', 'W', 'N', '\0'};
};

ZephyrBleCycling g_adapter;
#if defined(CONFIG_LOG)
// The link TX power the controller reported at the latest connection (builds with logging).
// Written by configure_link() and read by the boot summary, both on the system workqueue.
bool g_tx_read = false;
std::int8_t g_tx_dbm = 0;
#endif

// ---- data length and MTU, logged on the debug builds (D1-D3) ---------------------------------

#if defined(CONFIG_LOG) && defined(CONFIG_BT_USER_DATA_LEN_UPDATE)
// D2 on the bench: the order of this line and the "ATT MTU" line shows whether the data length
// update finished before the central's MTU exchange (docs/apple-ble-compliance.md, tools/hil).
void le_data_len_updated_cb(bt_conn *conn, bt_conn_le_data_len_info *info)
{
	LOG_INF("ble: link %u data length tx %u rx %u octets", bt_conn_index(conn), info->tx_max_len,
		info->rx_max_len);
}
#endif

#if defined(CONFIG_LOG)
void att_mtu_updated_cb(bt_conn *conn, std::uint16_t tx, std::uint16_t rx)
{
	LOG_INF("ble: link %u ATT MTU tx %u rx %u", bt_conn_index(conn), tx, rx);
}

bt_gatt_cb g_gatt_callbacks = {
	.att_mtu_updated = att_mtu_updated_cb,
};
#endif

// ---- init ------------------------------------------------------------------------------------

int ZephyrBleCycling::init(EventQueue &events)
{
	events_ = &events;
	k_work_init_delayable(&adv_work_, adv_work_handler);
	k_work_init(&link_work_, link_work_handler);

	// B7: the identity is created from the factory device ID BEFORE bt_enable(), so the host
	// never reads or generates another one. Not stored anywhere (no CONFIG_BT_SETTINGS).
	std::uint8_t id[16];
	const ssize_t id_len = hwinfo_get_device_id(id, sizeof(id));
	if (id_len > 0) {
		// G4: the DIS serial number, a one-way function of the same ID (serial_number.h).
		serial_ = serial_from_device_id(id, static_cast<std::size_t>(id_len));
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
#if defined(CONFIG_LOG)
	bt_gatt_cb_register(&g_gatt_callbacks);
#endif

	bt_addr_le_t ids[CONFIG_BT_ID_MAX];
	size_t count = ARRAY_SIZE(ids);
	bt_id_get(ids, &count);
	if (count > 0) {
		char str[BT_ADDR_LE_STR_LEN];
		bt_addr_le_to_str(&ids[0], str, sizeof(str));
		LOG_INF("ble: ready, address %s, firmware %s, serial %s, tx power %d dBm", str,
			XBIKE_FW_VERSION, serial_.data(), kTxPowerDbm);
	}
	// A5/H1: the advertising TX power cannot be read from this controller build. NCS's
	// hci_internal.c compiles HCI LE Read Advertising Physical Channel Tx Power only
	// "#if !defined(CONFIG_BT_HCI_HOST)" (a combined host + controller build like ours answers it
	// "Unknown HCI Command", -EIO), and the vendor Zephyr Read Tx Power command only with
	// CONFIG_BT_CTLR_TX_PWR_DYNAMIC_CONTROL. The debug builds read the link's TX power instead, per
	// connection (configure_link): the SDC applies one default power to all radio activity
	// (sdc_default_tx_power_set() in sdc.h), so that is also the advertising power.

	k_spinlock_key_t key = k_spin_lock(&lock_);
	ready_ = true;
	const int pending = pending_battery_;
	const bool status_pending = status_pending_;
	const SetBatteryStatus status = pending_status_;
	k_spin_unlock(&lock_, key);
	if (pending >= 0) {
		set_battery_level(static_cast<std::uint8_t>(pending));
	}
	if (status_pending) {
		set_battery_status(status);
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
	// B3: notifies Battery Level only. Battery Level Status is built without its optional level
	// field (prj.conf), so Zephyr's BAS does not notify it for a level change.
	const int rc = bt_bas_set_battery_level(percent > 100 ? 100 : percent);
	if (rc != 0 && rc != -ENOTCONN) {
		LOG_DBG("ble: battery level not notified (%d)", rc);
	}
}

// Zephyr's BAS enums are the BAS 1.1 values that battery_status.h encodes.
static_assert(static_cast<int>(ble::BlsWired::Yes) == BT_BAS_BLS_WIRED_POWER_CONNECTED &&
		      static_cast<int>(ble::BlsWired::No) == BT_BAS_BLS_WIRED_POWER_NOT_CONNECTED &&
		      static_cast<int>(ble::BlsWired::Unknown) == BT_BAS_BLS_WIRED_POWER_UNKNOWN,
	      "wired power values");
static_assert(static_cast<int>(ble::BlsChargeState::Unknown) == BT_BAS_BLS_CHARGE_STATE_UNKNOWN &&
		      static_cast<int>(ble::BlsChargeState::Charging) == BT_BAS_BLS_CHARGE_STATE_CHARGING &&
		      static_cast<int>(ble::BlsChargeState::DischargingActive) ==
			      BT_BAS_BLS_CHARGE_STATE_DISCHARGING_ACTIVE &&
		      static_cast<int>(ble::BlsChargeState::DischargingInactive) ==
			      BT_BAS_BLS_CHARGE_STATE_DISCHARGING_INACTIVE,
	      "charge state values");
static_assert(static_cast<int>(ble::BlsChargeLevel::Unknown) == BT_BAS_BLS_CHARGE_LEVEL_UNKNOWN &&
		      static_cast<int>(ble::BlsChargeLevel::Good) == BT_BAS_BLS_CHARGE_LEVEL_GOOD &&
		      static_cast<int>(ble::BlsChargeLevel::Low) == BT_BAS_BLS_CHARGE_LEVEL_LOW &&
		      static_cast<int>(ble::BlsChargeLevel::Critical) == BT_BAS_BLS_CHARGE_LEVEL_CRITICAL,
	      "charge level values");
// B2/B3: no optional fields, so a level change never touches Battery Level Status.
static_assert(IS_ENABLED(CONFIG_BT_BAS_BLS) && !IS_ENABLED(CONFIG_BT_BAS_BLS_BATTERY_LEVEL_PRESENT),
	      "Battery Level Status on, without its Battery Level field (battery_status.h)");

void ZephyrBleCycling::set_battery_status(const SetBatteryStatus &s)
{
	k_spinlock_key_t key = k_spin_lock(&lock_);
	const bool ready = ready_;
	if (!ready) {
		status_pending_ = true;
		pending_status_ = s;
	}
	k_spin_unlock(&lock_, key);
	if (!ready) {
		return;
	}
	apply_battery_status(ble::bls_power_state(s.external_power, s.charging, s.state));
}

// Zephyr's BAS sends one notification (and one indication) of Battery Level Status per
// bt_bas_bls_set_*() call, so only the fields that changed are set: one update per changed field
// (a battery state change: one; plugging in USB: three, the last one carrying the final value).
// DECISION: accepted rather than replacing Zephyr's BAS with an own table. Runs on the app thread
// (and once in init(), before the app thread exists), a cooperative thread: the BT RX thread, which
// serves reads, cannot run between two setters unless a setter blocks, and it can (each notifies
// and indicates and may wait for a buffer). So a read may see an intermediate value; the order of
// ble::bls_set_order() (host-tested) keeps every intermediate value a plausible state.
void ZephyrBleCycling::apply_battery_status(const ble::BlsPowerState &next)
{
	const ble::BlsSetOrder order = ble::bls_set_order(bls_, next);
	for (std::size_t i = 0; i < order.count; ++i) {
		switch (order.fields[i]) {
		case ble::kBlsPresent:
			bt_bas_bls_set_battery_present(next.battery_present
							       ? BT_BAS_BLS_BATTERY_PRESENT
							       : BT_BAS_BLS_BATTERY_NOT_PRESENT);
			break;
		case ble::kBlsWired:
			bt_bas_bls_set_wired_external_power_source(
				static_cast<bt_bas_bls_wired_power_source>(next.wired));
			break;
		case ble::kBlsChargeState:
			bt_bas_bls_set_battery_charge_state(
				static_cast<bt_bas_bls_battery_charge_state>(next.charge_state));
			break;
		case ble::kBlsChargeLevel:
			bt_bas_bls_set_battery_charge_level(
				static_cast<bt_bas_bls_battery_charge_level>(next.charge_level));
			break;
		}
	}
	bls_ = next;
	if (order.count != 0) {
		LOG_DBG("ble: battery level status power state 0x%04x",
			ble::encode_power_state(next));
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
			param.options = kAdvOptions;  // A3/A4: connectable, all channels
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

// ---- per-link setup (system workqueue) ---------------------------------------------------------

void ZephyrBleCycling::link_work_handler(k_work *)
{
	g_adapter.run_link_setup();
}

void ZephyrBleCycling::run_link_setup()
{
	bt_conn *targets[kMaxLinks] = {};
	k_spinlock_key_t key = k_spin_lock(&lock_);
	for (std::size_t i = 0; i < kMaxLinks; ++i) {
		if ((setup_pending_ & (1u << i)) != 0 && conns_[i] != nullptr) {
			targets[i] = bt_conn_ref(conns_[i]);
		}
	}
	setup_pending_ = 0;
	k_spin_unlock(&lock_, key);
	for (std::size_t i = 0; i < kMaxLinks; ++i) {
		if (targets[i] != nullptr) {
			configure_link(targets[i], static_cast<int>(i));
			bt_conn_unref(targets[i]);
		}
	}
}

// Both commands are synchronous HCI commands; a failure is logged and otherwise ignored (the
// link works with the defaults). A link that went away meanwhile only makes them fail.
void ZephyrBleCycling::configure_link(bt_conn *conn, int idx)
{
	// Peripheral latency mode "enable": with a latency above 0 the controller still wakes for every
	// packet it has to send, so notifications are never held back by latency. The SDK does not
	// state the SDC's default mode, hence set explicitly; with latency 0 it changes nothing.
	std::uint16_t handle = 0;
	int rc = bt_hci_get_conn_handle(conn, &handle);
	if (rc == 0) {
		rc = xbike_ble_latency_mode_enable(handle);
	}
	if (rc != 0) {
		LOG_WRN("ble: link %d latency mode not set (%d)", idx, rc);
	}

	// D2: ask for the data length update ourselves, right after the connection, so it normally
	// completes before the central's ATT MTU exchange (the peripheral cannot hold that exchange
	// back; the order is checked on hardware, H5). -EALREADY: the length is already this one
	// (e.g. the central was quicker); an HCI error (another length procedure running): harmless,
	// the central's procedure gives the same result.
	const bt_conn_le_data_len_param dl = BT_CONN_LE_DATA_LEN_PARAM_INIT(
		CONFIG_BT_CTLR_DATA_LENGTH_MAX, ble::data_len_time_us(CONFIG_BT_CTLR_DATA_LENGTH_MAX));
	rc = bt_conn_le_data_len_update(conn, &dl);
	if (rc == 0 || rc == -EALREADY) {
		LOG_INF("ble: link %d data length request %u octets (%d)", idx,
			CONFIG_BT_CTLR_DATA_LENGTH_MAX, rc);
	} else {
		LOG_INF("ble: link %d data length request not taken (%d)", idx, rc);
	}

#if defined(CONFIG_LOG)
	// A5/H1: HCI Read Transmit Power Level (current) for this link, the read this controller
	// build supports (see init()). Without dynamic TX power control nothing changes the power per
	// role or link, so it is the controller's default, which advertising uses too.
	bt_conn_le_tx_power txp = {};
	rc = bt_conn_le_get_tx_power_level(conn, &txp);
	if (rc == 0) {
		g_tx_dbm = txp.current_level;
		g_tx_read = true;
		if (txp.current_level == kTxPowerDbm) {
			LOG_INF("ble: link %d controller TX power %d dBm (as advertised)", idx,
				txp.current_level);
		} else {
			LOG_WRN("ble: link %d controller TX power %d dBm, advertised %d dBm", idx,
				txp.current_level, kTxPowerDbm);
		}
	} else {
		LOG_WRN("ble: link %d TX power not readable (%d)", idx, rc);
	}
#endif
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
		setup_pending_ = static_cast<std::uint8_t>(setup_pending_ | (1u << idx));
	}
	k_spin_unlock(&lock_, key);
	post(Event::of(now_ticks(), BleConnected{static_cast<std::uint16_t>(idx)}));
	k_work_submit(&link_work_);  // D2: data length request and latency mode, off this thread
	// Connection parameters (90-120 ms, latency 0, 6 s; Apple's rules are checked at compile
	// time above) are requested by the host itself CONFIG_BT_CONN_PARAM_UPDATE_TIMEOUT after
	// connecting (CONFIG_BT_GAP_AUTO_UPDATE_CONN_PARAMS with CONFIG_BT_PERIPHERAL_PREF_*). A
	// refusal is fine: we work with the central's parameters (B13).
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
		setup_pending_ = static_cast<std::uint8_t>(setup_pending_ & ~(1u << idx));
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
#if defined(CONFIG_LOG) && defined(CONFIG_BT_USER_DATA_LEN_UPDATE)
	.le_data_len_updated = le_data_len_updated_cb,
#endif
};

} // namespace

BleCycling &ble_cycling_adapter()
{
	return g_adapter;
}

BleFacts ble_facts()
{
	BleFacts f;
	f.serial = g_adapter.serial();
#if defined(CONFIG_LOG)
	f.controller_tx_read = g_tx_read;
	f.controller_tx_dbm = g_tx_dbm;
#endif
	f.advertised_tx_dbm = kTxPowerDbm;
	return f;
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
	case XBIKE_BLE_SERIAL_NUMBER: {
		const char *s = g_adapter.serial();
		const std::size_t n = std::min(std::strlen(s), max);
		std::memcpy(out, s, n);
		return n;
	}
	}
	return 0;
}

extern "C" void xbike_ble_ccc_written(struct bt_conn *conn, uint8_t channel, uint16_t value)
{
	g_adapter.on_ccc(conn, channel == 0 ? ble::Channel::Csc : ble::Channel::Cps,
			 (value & BT_GATT_CCC_NOTIFY) != 0);
}
