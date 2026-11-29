// Adapter `reed` for the board: the reed switch on D0 (P0.02) as a GPIO input with a both-edge
// interrupt (docs/firmware-architecture.md 3.3, 5.1; catalogue 7.1 R2, R9, R10, R12). Package FW2.2.
//
// Devicetree: the node labelled `xbike_reed` (compatible "xbike,reed") holds the pin with
// GPIO_ACTIVE_LOW: the reed pulls the line LOW when it closes, so the logical level is "closed".
// Pull-up: none unless CONFIG_XBIKE_REED_PULLUP (variant B); variant A relies on the console.
//
// ISR: read the level, take now_ticks(), post ReedEdge. Nothing else: no logging, no locks, no
// debounce (the core debounces). The queue never blocks; a full queue counts the loss (R9).
//
// ---- Low power: the pin uses SENSE + the PORT event, not a GPIOTE IN channel ----------------
// The board overlay lists P0.02 in the one `sense-edge-mask` of &gpio0 (gpio sense mask block). For such a pin the nRF GPIO driver
// does not allocate a GPIOTE channel for GPIO_INT_EDGE_BOTH (an IN channel keeps the GPIOTE block
// running, about 17 uA in System ON, against about 2.4 uA with the PORT event). Edges are then
// emulated with the level-sensitive SENSE detector (nrfx_gpiote.c, next_sense_cond_call_handler):
//   * the driver arms SENSE for the OPPOSITE of the present level (line high -> sense low);
//   * when the line reaches that level DETECT asserts, the PORT interrupt runs the handler (ours,
//     called for every PORT event because the trigger is TOGGLE) and re-arms SENSE for the other
//     level, so the next opposite transition is caught.
// Consequences:
//   * A line parked LOW for hours (R2: magnet resting on the reed): SENSE is armed for HIGH, the
//     detector is idle, there is no interrupt and no extra current. Same for parked HIGH.
//   * The level is sampled when the PORT ISR runs, not at the edge. A contact bounce faster than
//     the ISR latency (tens of microseconds, longer while the CPU wakes) can show the same level
//     twice or give extra events; the core's debounce (100 ms dead zone, line must return high)
//     absorbs both. Posting the sampled level, never an assumed alternation, keeps the core's
//     picture of the line right whatever was missed.
//   * Minimum pulse width: the closure must outlast the ISR latency, roughly 50-100 us even from
//     sleep. The worst real case, 250 rpm (240 ms per revolution), has a reed closure of a few
//     milliseconds, 30-100 times longer. A closure shorter than the latency would be seen as
//     "open, open": that revolution is lost (the only failure mode, and not seen with this reed).
// Pull-up cost: with CONFIG_XBIKE_REED_PULLUP=y a line parked LOW draws about 3 V / 13 kOhm =
// 230 uA for as long as the magnet rests on the reed (R2). Prefer the external 1 MOhm of the
// build guide (3 uA) unless the internal one is needed for a bench test.
#include "reed.h"

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/logging/log.h>

#include <xbike/app_events.h>

#include "../event_queue.h"
#include "sense_mask.h"

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app {

namespace {

#define XBIKE_REED_NODE DT_NODELABEL(xbike_reed)
static_assert(DT_NODE_HAS_STATUS(XBIKE_REED_NODE, okay), "devicetree node xbike_reed is missing");
XBIKE_ASSERT_IN_SENSE_MASK(XBIKE_REED_NODE, gpios);

const gpio_dt_spec kReedPin = GPIO_DT_SPEC_GET(XBIKE_REED_NODE, gpios);

gpio_callback g_callback;
EventQueue *g_events = nullptr;

// ISR context.
void on_edge(const device *, gpio_callback *, uint32_t)
{
	const std::uint64_t t = now_ticks();  // first thing: closest to the edge
	const int level = gpio_pin_get_dt(&kReedPin);  // logical: 1 = reed closed
	if (level < 0) {
		return;  // a GPIO read does not fail on this hardware; nothing sensible to post
	}
	g_events->post_from_isr(Event::of(t, ReedEdge{level > 0}));
}

class GpioReed final : public Reed {
 public:
	int init(EventQueue &events) override
	{
		if (!gpio_is_ready_dt(&kReedPin)) {
			LOG_ERR("reed: gpio port not ready");
			return -ENODEV;
		}
		g_events = &events;
		constexpr gpio_flags_t pull = IS_ENABLED(CONFIG_XBIKE_REED_PULLUP) ? GPIO_PULL_UP : 0;
		int err = gpio_pin_configure_dt(&kReedPin, GPIO_INPUT | pull);
		if (err != 0) {
			LOG_ERR("reed: configure failed (%d)", err);
			return err;
		}
		gpio_init_callback(&g_callback, on_edge, BIT(kReedPin.pin));
		err = gpio_add_callback_dt(&kReedPin, &g_callback);
		if (err != 0) {
			LOG_ERR("reed: add callback failed (%d)", err);
			return err;
		}
		err = gpio_pin_interrupt_configure_dt(&kReedPin, GPIO_INT_EDGE_BOTH);
		if (err != 0) {
			LOG_ERR("reed: interrupt configure failed (%d)", err);
			return err;
		}
		LOG_INF("reed: pin %u, both edges, pull-up %s", kReedPin.pin,
			IS_ENABLED(CONFIG_XBIKE_REED_PULLUP) ? "on" : "off");
		return 0;
	}
};

} // namespace

Reed &reed_adapter()
{
	static GpioReed adapter;
	return adapter;
}

} // namespace xbike::app
