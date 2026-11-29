// Adapter `buttons` for the board: UP on D1 (P0.03), DOWN on D2 (P0.28), each between the pin and
// GND, internal pull-up, both-edge interrupt (docs/firmware-architecture.md 3.2, 3.3, 5.4;
// catalogue 7.4 U13, U15, U16, U30, U35). Package FW3.5. D3 (P0.29) is reserved and not touched.
//
// Devicetree: the node labelled `xbike_buttons` (compatible "xbike,buttons") holds both pins with
// GPIO_ACTIVE_LOW | GPIO_PULL_UP: the logical level is "pressed" (pin LOW).
//
// ISR: take now_ticks(), read the level of the pin, post ButtonEdge{id, pressed}. Nothing else:
// no logging, no locks, no filtering (only a failed post arms the resync work item below). Debounce, chords and repeats live in the core (button.h).
// A line that chatters at 1 kHz fills the event queue; the queue drops the overflow and counts it
// in lost() (U30). The app thread drains at its own pace and reed events still get through
// (tests/buttons). The 5 ms interrupt mask the architecture once planned is deliberately not
// added here (FW3.5 brief: no software filtering in the adapter).
//
// ---- Low power: the same SENSE + PORT-event path as the reed ----------------------------------
// The board overlay lists P0.03 and P0.28 in the one `sense-edge-mask` of &gpio0, next to the
// reed's P0.02 (gpio sense mask block). A released button parks the line HIGH: SENSE is armed for LOW and the detector is idle.
// A held button parks it LOW: SENSE is armed for HIGH. No GPIOTE IN channel, no extra current
// while nothing happens (reed_gpio.cpp describes the mechanism). The handler is called for PORT
// events and reads the level, never assuming alternation.
//
// CURRENT: a pressed button connects the pin to GND through the internal pull-up, about 13 kOhm:
// roughly 3 V / 13 kOhm = 230 uA, but only while it is held. A button stuck pressed (U13, an
// object resting on the caps) keeps drawing that current: the core stops repeating after 60 s
// (max_hold_ticks) and, with both held, enters the bootloader after 10 s, but nothing here can
// stop the current of a single stuck button; the pull-up must stay on for the release to be seen.
//
// ---- Boot level and the race ------------------------------------------------------------------
// initial_state() configures both pins as inputs with pull-up and reads them once, with no
// interrupt yet. main() hands that to the core in the Boot event; the core silences a held button
// (U15, U16). init() runs later. A change between the two reads would be lost (interrupt off), and
// always posting the level at enable time would double an edge. So init() per pin:
//   1. enables the interrupt;
//   2. under irq_lock() reads the pin again and compares it with g_reported[id], the level the
//      core was last told (initial_state() sets it, the ISR updates it before posting);
//      a difference is posted as one correcting ButtonEdge stamped now.
// The ISR cannot run between the read and the post (irq_lock), so the correction is never stale;
// an edge the ISR posted between 1 and 2 already updated g_reported, so it is not posted again.
// A same-level repeat could still reach the core (PORT event pending over irq_unlock): the core
// ignores a level it already has (Buttons::on_edge).
#include "buttons.h"

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>

#include <xbike/app_events.h>

#include "../event_queue.h"
#include "sense_mask.h"

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app {

namespace {

#define XBIKE_BUTTONS_NODE DT_NODELABEL(xbike_buttons)
static_assert(DT_NODE_HAS_STATUS(XBIKE_BUTTONS_NODE, okay), "devicetree node xbike_buttons is missing");

XBIKE_ASSERT_IN_SENSE_MASK(XBIKE_BUTTONS_NODE, up_gpios);
XBIKE_ASSERT_IN_SENSE_MASK(XBIKE_BUTTONS_NODE, down_gpios);

const gpio_dt_spec kPins[2] = {
	GPIO_DT_SPEC_GET(XBIKE_BUTTONS_NODE, up_gpios),
	GPIO_DT_SPEC_GET(XBIKE_BUTTONS_NODE, down_gpios),
};
constexpr ButtonId kIds[2] = {ButtonId::Up, ButtonId::Down};

gpio_callback g_callbacks[2];
EventQueue *g_events = nullptr;
// The level (1 = pressed) the core was last told, per button.
atomic_t g_reported[2];
bool g_configured[2];

// ---- Resync after a dropped edge ----------------------------------------------------------------
// A full queue drops the edge (and counts it). If that was the release, the core would believe the
// button held until the next real edge. So a failed post sets the button's resync flag and
// schedules ONE delayable work item (k_work_schedule keeps an already pending one); about 50 ms
// later it posts the pin's CURRENT level for every flagged button, and reschedules itself while
// posting keeps failing. A redundant post is harmless: the core ignores a level it already has.
constexpr int kResyncMs = 50;
atomic_t g_resync[2];
k_work_delayable g_resync_work;

void resync_handler(k_work *)
{
	bool again = false;
	for (int i = 0; i < 2; ++i) {
		if (atomic_set(&g_resync[i], 0) == 0) {
			continue;
		}
		// irq_lock: the ISR cannot slip a newer edge between the read and the post.
		const unsigned int key = irq_lock();
		const int level = gpio_pin_get_dt(&kPins[i]);
		if (level >= 0) {
			atomic_set(&g_reported[i], level);
			if (!g_events->post(Event::of(now_ticks(), ButtonEdge{kIds[i], level > 0}))) {
				atomic_set(&g_resync[i], 1);
				again = true;
			}
		}
		irq_unlock(key);
	}
	if (again) {
		k_work_reschedule(&g_resync_work, K_MSEC(kResyncMs));
	}
}

// ISR context, one instantiation per pin.
template <int N>
void on_edge(const device *, gpio_callback *, uint32_t)
{
	const std::uint64_t t = now_ticks();  // first thing: closest to the edge
	const int level = gpio_pin_get_dt(&kPins[N]);  // logical: 1 = pressed
	if (level < 0) {
		return;
	}
	atomic_set(&g_reported[N], level);
	if (!g_events->post_from_isr(Event::of(t, ButtonEdge{kIds[N], level > 0}))) {
		atomic_set(&g_resync[N], 1);
		k_work_schedule(&g_resync_work, K_MSEC(kResyncMs));
	}
}

class GpioButtons final : public ButtonInput {
 public:
	ButtonsState initial_state() override
	{
		ButtonsState s;
		for (int i = 0; i < 2; ++i) {
			if (!gpio_is_ready_dt(&kPins[i])) {
				LOG_ERR("buttons: gpio port not ready");
				continue;  // reads as released
			}
			if (!g_configured[i]) {  // once: a second call only reads
				const int err = gpio_pin_configure_dt(&kPins[i], GPIO_INPUT);  // pull-up: devicetree
				if (err != 0) {
					LOG_ERR("buttons: configure %d failed (%d)", i, err);
					continue;
				}
				g_configured[i] = true;
			}
			const int level = gpio_pin_get_dt(&kPins[i]);
			atomic_set(&g_reported[i], level > 0 ? 1 : 0);
			(i == 0 ? s.up_pressed : s.down_pressed) = level > 0;
		}
		return s;
	}

	int init(EventQueue &events) override
	{
		g_events = &events;
		k_work_init_delayable(&g_resync_work, resync_handler);
		static const gpio_callback_handler_t kHandlers[2] = {on_edge<0>, on_edge<1>};
		int result = 0;
		for (int i = 0; i < 2; ++i) {
			if (!gpio_is_ready_dt(&kPins[i])) {
				result = -ENODEV;
				continue;
			}
			gpio_init_callback(&g_callbacks[i], kHandlers[i], BIT(kPins[i].pin));
			int err = gpio_add_callback_dt(&kPins[i], &g_callbacks[i]);
			if (err == 0) {
				err = gpio_pin_interrupt_configure_dt(&kPins[i], GPIO_INT_EDGE_BOTH);
			}
			if (err != 0) {
				LOG_ERR("buttons: interrupt %d failed (%d)", i, err);
				result = err;
				continue;
			}
			// Close the window between initial_state() and the interrupt being live.
			const unsigned int key = irq_lock();
			const int level = gpio_pin_get_dt(&kPins[i]);
			if (level >= 0 && level != atomic_get(&g_reported[i])) {
				atomic_set(&g_reported[i], level);
				events.post(Event::of(now_ticks(), ButtonEdge{kIds[i], level > 0}));
			}
			irq_unlock(key);
		}
		LOG_INF("buttons: up pin %u, down pin %u, both edges, internal pull-ups", kPins[0].pin,
			kPins[1].pin);
		return result;
	}
};

} // namespace

ButtonInput &buttons_adapter()
{
	static GpioButtons adapter;
	return adapter;
}

} // namespace xbike::app
