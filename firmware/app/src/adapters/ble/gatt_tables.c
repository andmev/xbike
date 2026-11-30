/*
 * GATT tables of the bridge (docs/firmware-architecture.md 5.2, 5.7; docs/diagnostics.md).
 *
 *   Cycling Speed and Cadence 0x1816: Measurement 0x2A5B (notify), Feature 0x2A5C (read),
 *                                     Sensor Location 0x2A5D (read)
 *   Cycling Power 0x1818:             Measurement 0x2A63 (notify), Feature 0x2A65 (read),
 *                                     Sensor Location 0x2A5D (read)
 *   Device Information 0x180A:        Manufacturer 0x2A29, Model 0x2A24, Serial Number 0x2A25,
 *                                     Hardware 0x2A27, Firmware 0x2A26, Software Revision 0x2A28
 *   Diagnostics (custom 128-bit):     Status, Firmware version, Journal (all read-only)
 *   Battery 0x180F is Zephyr's BAS (CONFIG_BT_BAS): Battery Level 0x2A19 and Battery Level
 *                                     Status 0x2BED (CONFIG_BT_BAS_BLS; battery_status.h).
 *
 * Every attribute is plain read (or plain CCC write): no encryption, so a central never gets an
 * Insufficient Authentication error that would start pairing (5.2). No SC/CP Control Point:
 * optional with crank-only data and a single sensor location (research note, section 5).
 * Values come from the C++ side (xbike_ble_value), so the core codecs stay the one source.
 */
#include <string.h>

#include <ncs_version.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/sys/util.h>

#include "gatt_tables.h"

/* ---- Device Information: our own table instead of CONFIG_BT_DIS, because the firmware
 * revision is the build's version string (DIS takes it from a Kconfig string).
 *
 * Apple ADG R32u1 57.12.3 (docs/apple-ble-compliance.md G3, G4): Manufacturer and Model (each at
 * most 26 characters), Serial Number, Hardware, Firmware and Software Revision. Not advertised.
 *   Manufacturer       "xbike"
 *   Model              "XIAO nRF52840 bridge"
 *   Serial Number      16 hex digits from the chip's device ID, one-way (serial_number.h)
 *   Hardware Revision  the board target the image is built for, CONFIG_BOARD_TARGET
 *                      ("xiao_ble/nrf52840"): a board change needs a different image
 *   Firmware Revision  the build's version (git describe / release tag), as before
 *   Software Revision  the Bluetooth stack and platform: "NCS " + the nRF Connect SDK version.
 * DECISION: firmware = what this project builds; software = the SDK it runs on (SoftDevice
 * Controller, Zephyr host). They change independently (an SDK bump without our code, or the
 * reverse), and HealthKit's HKDevice keeps firmwareVersion and softwareVersion apart. */

static const char manufacturer[] = "xbike";
static const char model[] = "XIAO nRF52840 bridge";
static const char hardware_revision[] = CONFIG_BOARD_TARGET;
static const char software_revision[] = "NCS " NCS_VERSION_STRING;

BUILD_ASSERT(sizeof(manufacturer) - 1 <= 26, "ADG 57.12.3: Manufacturer Name at most 26 characters");
BUILD_ASSERT(sizeof(model) - 1 <= 26, "ADG 57.12.3: Model Number at most 26 characters");
BUILD_ASSERT(sizeof(hardware_revision) > 1 && sizeof(software_revision) > 5, "DIS strings not empty");
/* G3: DIS is never advertised; only CSC and CPS are (ble_cycling_zephyr.cpp kAd). */

static ssize_t read_const_str(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
			      uint16_t len, uint16_t offset)
{
	const char *s = attr->user_data;

	return bt_gatt_attr_read(conn, attr, buf, len, offset, s, strlen(s));
}

/* Small values (<= 20 bytes): produced fresh on every read. */
static ssize_t read_value(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
			  uint16_t len, uint16_t offset)
{
	uint8_t value[40];
	const size_t n = xbike_ble_value((enum xbike_ble_value)(uintptr_t)attr->user_data, value,
					 sizeof(value));

	return bt_gatt_attr_read(conn, attr, buf, len, offset, value, n);
}

/* Long values: a central reads them in pieces (Read Blob) when they exceed one ATT packet. The
 * snapshot is taken at offset 0 and served for the following pieces, so one read sees one
 * consistent record. Reads run on the Bluetooth RX thread, one at a time; two centrals reading
 * the same characteristic at the same moment may see each other's snapshot (harmless for
 * diagnostics). */
struct snapshot {
	enum xbike_ble_value which;
	size_t len;
	uint8_t *bytes;
	size_t cap;
};

static uint8_t status_bytes[32];
static uint8_t journal_bytes[512]; /* BT_ATT_MAX_ATTRIBUTE_LEN */
static struct snapshot status_snap = {XBIKE_BLE_DIAG_STATUS, 0, status_bytes,
				      sizeof(status_bytes)};
static struct snapshot journal_snap = {XBIKE_BLE_DIAG_JOURNAL, 0, journal_bytes,
				       sizeof(journal_bytes)};

static ssize_t read_snapshot(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
			     uint16_t len, uint16_t offset)
{
	struct snapshot *s = attr->user_data;

	if (offset == 0U) {
		s->len = xbike_ble_value(s->which, s->bytes, s->cap);
	}
	return bt_gatt_attr_read(conn, attr, buf, len, offset, s->bytes, s->len);
}

static ssize_t csc_ccc_write(struct bt_conn *conn, const struct bt_gatt_attr *attr,
			     uint16_t value)
{
	ARG_UNUSED(attr);
	xbike_ble_ccc_written(conn, 0, value);
	return sizeof(value);
}

static ssize_t cps_ccc_write(struct bt_conn *conn, const struct bt_gatt_attr *attr,
			     uint16_t value)
{
	ARG_UNUSED(attr);
	xbike_ble_ccc_written(conn, 1, value);
	return sizeof(value);
}

#define VALUE(which) ((void *)(uintptr_t)(which))
#define RD BT_GATT_CHRC_READ
#define PERM_RD BT_GATT_PERM_READ
#define PERM_CCC (BT_GATT_PERM_READ | BT_GATT_PERM_WRITE)

BT_GATT_SERVICE_DEFINE(xbike_csc_svc,
	BT_GATT_PRIMARY_SERVICE(BT_UUID_CSC),
	BT_GATT_CHARACTERISTIC(BT_UUID_CSC_MEASUREMENT, BT_GATT_CHRC_NOTIFY, BT_GATT_PERM_NONE,
			       NULL, NULL, NULL),
	BT_GATT_CCC_WITH_WRITE_CB(NULL, csc_ccc_write, PERM_CCC),
	BT_GATT_CHARACTERISTIC(BT_UUID_CSC_FEATURE, RD, PERM_RD, read_value, NULL,
			       VALUE(XBIKE_BLE_CSC_FEATURE)),
	BT_GATT_CHARACTERISTIC(BT_UUID_SENSOR_LOCATION, RD, PERM_RD, read_value, NULL,
			       VALUE(XBIKE_BLE_CSC_LOCATION)),
);

BT_GATT_SERVICE_DEFINE(xbike_cps_svc,
	BT_GATT_PRIMARY_SERVICE(BT_UUID_CPS),
	BT_GATT_CHARACTERISTIC(BT_UUID_GATT_CPS_CPM, BT_GATT_CHRC_NOTIFY, BT_GATT_PERM_NONE,
			       NULL, NULL, NULL),
	BT_GATT_CCC_WITH_WRITE_CB(NULL, cps_ccc_write, PERM_CCC),
	BT_GATT_CHARACTERISTIC(BT_UUID_GATT_CPS_CPF, RD, PERM_RD, read_value, NULL,
			       VALUE(XBIKE_BLE_CPS_FEATURE)),
	BT_GATT_CHARACTERISTIC(BT_UUID_SENSOR_LOCATION, RD, PERM_RD, read_value, NULL,
			       VALUE(XBIKE_BLE_CPS_LOCATION)),
);

BT_GATT_SERVICE_DEFINE(xbike_dis_svc,
	BT_GATT_PRIMARY_SERVICE(BT_UUID_DIS),
	BT_GATT_CHARACTERISTIC(BT_UUID_DIS_MANUFACTURER_NAME, RD, PERM_RD, read_const_str, NULL,
			       (void *)manufacturer),
	BT_GATT_CHARACTERISTIC(BT_UUID_DIS_MODEL_NUMBER, RD, PERM_RD, read_const_str, NULL,
			       (void *)model),
	BT_GATT_CHARACTERISTIC(BT_UUID_DIS_SERIAL_NUMBER, RD, PERM_RD, read_value, NULL,
			       VALUE(XBIKE_BLE_SERIAL_NUMBER)),
	BT_GATT_CHARACTERISTIC(BT_UUID_DIS_HARDWARE_REVISION, RD, PERM_RD, read_const_str, NULL,
			       (void *)hardware_revision),
	BT_GATT_CHARACTERISTIC(BT_UUID_DIS_FIRMWARE_REVISION, RD, PERM_RD, read_value, NULL,
			       VALUE(XBIKE_BLE_FIRMWARE_VERSION)),
	BT_GATT_CHARACTERISTIC(BT_UUID_DIS_SOFTWARE_REVISION, RD, PERM_RD, read_const_str, NULL,
			       (void *)software_revision),
);

/* Diagnostics: random base d74dXXXX-454d-4ffa-975d-351f2bcbeb86, generated once (docs/diagnostics.md). */
#define XBIKE_DIAG_UUID(n) BT_UUID_128_ENCODE(0xd74d0000 + (n), 0x454d, 0x4ffa, 0x975d, 0x351f2bcbeb86)
static const struct bt_uuid_128 diag_svc_uuid = BT_UUID_INIT_128(XBIKE_DIAG_UUID(1));
static const struct bt_uuid_128 diag_status_uuid = BT_UUID_INIT_128(XBIKE_DIAG_UUID(2));
static const struct bt_uuid_128 diag_fw_uuid = BT_UUID_INIT_128(XBIKE_DIAG_UUID(3));
static const struct bt_uuid_128 diag_journal_uuid = BT_UUID_INIT_128(XBIKE_DIAG_UUID(4));

BT_GATT_SERVICE_DEFINE(xbike_diag_svc,
	BT_GATT_PRIMARY_SERVICE(&diag_svc_uuid.uuid),
	BT_GATT_CHARACTERISTIC(&diag_status_uuid.uuid, RD, PERM_RD, read_snapshot, NULL,
			       &status_snap),
	BT_GATT_CHARACTERISTIC(&diag_fw_uuid.uuid, RD, PERM_RD, read_value, NULL,
			       VALUE(XBIKE_BLE_FIRMWARE_VERSION)),
	BT_GATT_CHARACTERISTIC(&diag_journal_uuid.uuid, RD, PERM_RD, read_snapshot, NULL,
			       &journal_snap),
);

/* attrs: [0] service, [1] characteristic declaration, [2] value, [3] CCC, ... */
const struct bt_gatt_attr *xbike_ble_csc_measurement_attr(void)
{
	return &xbike_csc_svc.attrs[2];
}

const struct bt_gatt_attr *xbike_ble_cps_measurement_attr(void)
{
	return &xbike_cps_svc.attrs[2];
}
