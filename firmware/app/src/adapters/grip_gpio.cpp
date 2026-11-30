// Adapter `grip` for the board (grip.h): the grip board's O on D6 (P1.11) and E on D7 (P1.12), FW3.14.
//
// Devicetree: the node labelled `xbike_grip` (compatible "xbike,grip"), out-gpios and en-gpios, both
// GPIO_ACTIVE_HIGH: the adapter reads and drives physical levels.
//
// Powered (GripPower{true}, while ACTIVE): E HIGH first, then the internal pull-up on O, then O's both-edge
// interrupt. Unpowered (the default, and GripPower{false}): O's interrupt off first, then its pull-up off, then E
// LOW. E is never left floating: it is an output from init() on.
//
// ISR: take now_ticks(), read O, post GripEdge{low}. Nothing else: no logging, no filtering (GripTouch in the core
// decides what a touch is). An edge that a full queue drops is lost; GripTouch treats it like a contact glitch.
// The edge interrupt is a GPIOTE IN channel (D6 is not in a sense-edge-mask); it is enabled only while the board
// is powered, so it costs nothing while idle. g_powered is set before the interrupt goes on and cleared after it
// goes off, and the ISR posts nothing without it (gpio_emul also calls the callback on a reconfiguration).
#include "grip.h"

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>

#include <xbike/app_events.h>

#include "../event_queue.h"

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app {

namespace {

#define XBIKE_GRIP_NODE DT_NODELABEL(xbike_grip)
static_assert(DT_NODE_HAS_STATUS(XBIKE_GRIP_NODE, okay), "devicetree node xbike_grip is missing");

const gpio_dt_spec kOut = GPIO_DT_SPEC_GET(XBIKE_GRIP_NODE, out_gpios);
const gpio_dt_spec kEn = GPIO_DT_SPEC_GET(XBIKE_GRIP_NODE, en_gpios);

gpio_callback g_callback;
EventQueue *g_events = nullptr;
atomic_t g_powered = ATOMIC_INIT(0);
bool g_ready = false;  // init() succeeded: set_power() may touch the pins

// ISR context.
void on_edge(const device *, gpio_callback *, uint32_t)
{
	const std::uint64_t t = now_ticks();  // first thing: closest to the edge
	if (atomic_get(&g_powered) == 0) {
		return;
	}
	const int level = gpio_pin_get_dt(&kOut);
	if (level < 0) {
		return;  // a GPIO read does not fail on this hardware; nothing sensible to post
	}
	(void)g_events->post_from_isr(Event::of(t, GripEdge{level == 0}));
}

#if defined(CONFIG_XBIKE_GRIP_DEMO)
// The demo variant: a fake hold. A k_timer every 50 ms while powered; in the first 1.5 s of each 15 s cycle it
// alternates low and high, a pulse every 100 ms like the real board, posted as if it came from O.
constexpr std::uint32_t kDemoStepMs = 50;
constexpr std::uint32_t kDemoCycleSteps = 15000 / kDemoStepMs;
constexpr std::uint32_t kDemoHoldSteps = 1500 / kDemoStepMs;
std::uint32_t g_demo_step = 0;

void on_demo(k_timer *)
{
	if (atomic_get(&g_powered) == 0) {
		return;
	}
	const std::uint32_t step = g_demo_step++ % kDemoCycleSteps;
	if (step < kDemoHoldSteps) {
		(void)g_events->post_from_isr(Event::of(now_ticks(), GripEdge{step % 2 == 0}));
	}
}

K_TIMER_DEFINE(g_demo_timer, on_demo, nullptr);
#endif

class GpioGrip final : public Grip {
 public:
	int init(EventQueue &events) override
	{
		if (!gpio_is_ready_dt(&kOut) || !gpio_is_ready_dt(&kEn)) {
			LOG_ERR("grip: gpio port not ready");
			return -ENODEV;
		}
		g_events = &events;
		int err = gpio_pin_configure_dt(&kEn, GPIO_OUTPUT_LOW);
		if (err == 0) {
			err = gpio_pin_configure_dt(&kOut, GPIO_INPUT);
		}
		if (err != 0) {
			LOG_ERR("grip: configure failed (%d)", err);
			return err;
		}
		gpio_init_callback(&g_callback, on_edge, BIT(kOut.pin));
		err = gpio_add_callback_dt(&kOut, &g_callback);
		if (err != 0) {
			LOG_ERR("grip: add callback failed (%d)", err);
			return err;
		}
		g_ready = true;
		LOG_INF("grip: O pin %u, E pin %u, powered while riding", kOut.pin, kEn.pin);
		return 0;
	}

	// App thread only.
	void set_power(bool on) override
	{
		if (!g_ready) {
			return;
		}
		if (on) {
			(void)gpio_pin_set_dt(&kEn, 1);
			(void)gpio_pin_configure_dt(&kOut, GPIO_INPUT | GPIO_PULL_UP);
			atomic_set(&g_powered, 1);
			const int err = gpio_pin_interrupt_configure_dt(&kOut, GPIO_INT_EDGE_BOTH);
			if (err != 0) {
				LOG_ERR("grip: interrupt configure failed (%d)", err);
			}
#if defined(CONFIG_XBIKE_GRIP_DEMO)
			g_demo_step = kDemoCycleSteps - 5000 / kDemoStepMs;  // the first fake hold 5 s after the ride starts
			k_timer_start(&g_demo_timer, K_MSEC(kDemoStepMs), K_MSEC(kDemoStepMs));
#endif
		} else {
#if defined(CONFIG_XBIKE_GRIP_DEMO)
			k_timer_stop(&g_demo_timer);
#endif
			(void)gpio_pin_interrupt_configure_dt(&kOut, GPIO_INT_DISABLE);
			atomic_set(&g_powered, 0);
			(void)gpio_pin_configure_dt(&kOut, GPIO_INPUT);
			(void)gpio_pin_set_dt(&kEn, 0);
		}
		LOG_DBG("grip: board %s", on ? "on" : "off");
	}
};

} // namespace

Grip &grip_adapter()
{
	static GpioGrip adapter;
	return adapter;
}

} // namespace xbike::app
