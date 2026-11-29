#pragma once
// Compile-time check that an adapter's devicetree pin is in `sense-edge-mask` of its GPIO port, the
// one property set in the overlay's "gpio sense mask" block (boards/xiao_ble.overlay). A pin that is
// missing would silently get a GPIOTE IN channel (about 17 uA idle) instead of the SENSE/PORT path.
// Ports without the property (the emulated GPIO of the simulator tests) are not checked.
//
//   XBIKE_ASSERT_IN_SENSE_MASK(node_id, prop)   e.g. (XBIKE_REED_NODE, gpios)
#include <zephyr/devicetree.h>
#include <zephyr/sys/util.h>

#define XBIKE_ASSERT_IN_SENSE_MASK(node_id, prop)                                                  \
	COND_CODE_1(DT_NODE_HAS_PROP(DT_GPIO_CTLR(node_id, prop), sense_edge_mask),                \
		    (static_assert((DT_PROP(DT_GPIO_CTLR(node_id, prop), sense_edge_mask) &         \
				    BIT(DT_GPIO_PIN(node_id, prop))) != 0,                         \
				   #node_id "." #prop ": pin missing from sense-edge-mask");),         \
		    ())
