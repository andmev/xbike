/*
 * SoftDevice Controller vendor commands the adapter uses. C, because NCS's sdc_hci_vs.h does not
 * compile as C++ (a flexible array member inside an unnamed struct).
 */
#include <stdint.h>

#include <bluetooth/hci_vs_sdc.h>

#include "gatt_tables.h"

int xbike_ble_latency_mode_enable(uint16_t conn_handle)
{
	/* "In enable mode, the peripheral will wake up every time it has data to send, and/or every
	 * peripheral latency number of connection events" (sdc_hci_vs.h). */
	const sdc_hci_cmd_vs_peripheral_latency_mode_set_t p = {
		.conn_handle = conn_handle,
		.mode = SDC_HCI_VS_PERIPHERAL_LATENCY_MODE_ENABLE,
	};

	return hci_vs_sdc_peripheral_latency_mode_set(&p);
}
