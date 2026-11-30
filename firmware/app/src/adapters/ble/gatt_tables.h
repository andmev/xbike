/*
 * Internal interface between the GATT tables (gatt_tables.c) and the adapter
 * (ble_cycling_zephyr.cpp). C-compatible: the tables are C because Zephyr's GATT definition
 * macros rely on C compound literals.
 *
 * Service UUIDs and byte layouts: docs/diagnostics.md (Diagnostics), the SIG specifications for
 * CSC 0x1816, CPS 0x1818, BAS 0x180F (Zephyr's BAS) and DIS 0x180A.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct bt_conn;
struct bt_gatt_attr;

/* Read-only values the C++ side produces (feature words and locations from the core codecs,
 * diagnostics from the adapter and the providers). */
enum xbike_ble_value {
	XBIKE_BLE_CSC_FEATURE,
	XBIKE_BLE_CSC_LOCATION,
	XBIKE_BLE_CPS_FEATURE,
	XBIKE_BLE_CPS_LOCATION,
	XBIKE_BLE_FIRMWARE_VERSION, /* DIS 0x2A26 and the Diagnostics firmware characteristic */
	XBIKE_BLE_DIAG_STATUS,
	XBIKE_BLE_DIAG_JOURNAL,
	XBIKE_BLE_SERIAL_NUMBER, /* DIS 0x2A25 (serial_number.h) */
};

/* Writes the value into `out` (at most `max` bytes) and returns its length. Bluetooth RX thread. */
size_t xbike_ble_value(enum xbike_ble_value which, uint8_t *out, size_t max);

/* A central wrote the CCC of a measurement. channel: 0 = CSC, 1 = CPS (ble::Channel). */
void xbike_ble_ccc_written(struct bt_conn *conn, uint8_t channel, uint16_t value);

/* Sets the SoftDevice Controller's peripheral latency mode "enable" on a link (sdc_vs.c). A
 * synchronous HCI command: not on the BT RX thread. 0 or -errno. */
int xbike_ble_latency_mode_enable(uint16_t conn_handle);

/* Value attributes of the measurement characteristics, for bt_gatt_notify(). */
const struct bt_gatt_attr *xbike_ble_csc_measurement_attr(void);
const struct bt_gatt_attr *xbike_ble_cps_measurement_attr(void);

#ifdef __cplusplus
}
#endif
