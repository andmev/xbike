// Adapter `buttons` for the board: UP on D1 (P0.03), DOWN on D2 (P0.28), each between the pin and
// GND, internal pull-up, both-edge interrupt (docs/firmware-architecture.md 3.2, 3.3, 5.4;
// catalogue 7.4 U13, U15, U16, U30, U35). Package FW3.5. D3 (P0.29) is reserved and not touched.
//
// Devicetree: the node labelled `xbike_buttons` (compatible "xbike,buttons") holds both pins with
// GPIO_ACTIVE_LOW | GPIO_PULL_UP: the logical level is "pressed" (pin LOW).
//
// ISR (PORT event of one pin): take now_ticks() and (re)start that pin's settle timer. It does NOT
// read the level (below, "Contact bounce"). Settle timer: read the settled level; if it differs from
// the last level posted, post ButtonEdge{id, pressed} stamped with the burst's first edge. Nothing
// else: no logging, no filtering (only a failed post arms the resync work item below). Debounce,
// chords and repeats live in the core (button.h). A line that chatters faster than the settle time
// is read once per burst cap (CONFIG_XBIKE_EDGE_SETTLE_MAX_BURST_US, 30 ms; edge_settle.h) and
// posts only a change of the level read there (U30): the ISR only restarts a timer, the queue does
// not fill and reed events still get through (tests/buttons). What the core makes of those reads
// is its 20 ms debounce's business, as with raw edges.
//
// ---- Low power: the same SENSE + PORT-event path as the reed ----------------------------------
// The board overlay lists P0.03 and P0.28 in the one `sense-edge-mask` of &gpio0, next to the
// reed's P0.02 (gpio sense mask block). A released button parks the line HIGH: SENSE is armed for LOW and the detector is idle.
// A held button parks it LOW: SENSE is armed for HIGH. No GPIOTE IN channel, no extra current
// while nothing happens (reed_gpio.cpp describes the mechanism). The handler is called for PORT
// events; the level is read only by the settle timer, never assuming alternation.
//
// ---- Contact bounce ---------------------------------------------------------------------------
// The nRF driver (nrfx_gpiote.c, port_event_handle with LATCH; reed_gpio.cpp, "Low power") flips
// SENSE, calls the handler, then clears the pin's LATCH bit, which wipes a bounce seen during the
// handler. A level read in the handler can therefore be wrong, and the line then settles with no
// further event. On the bike that lost 36 of 38 reed closures. On a button a release read as
// "pressed" would leave the core believing the button held: it would repeat. So, per pin, with one
// EdgeSettle (edge_settle.h, host-tested) and one one-shot timer each (two pins never share a
// burst):
//   * every PORT event: remember the first edge's time (if no burst is open) and restart the pin's
//     settle timer at now + CONFIG_XBIKE_BUTTON_EDGE_SETTLE_US, never later than the burst cap
//     (CONFIG_XBIKE_EDGE_SETTLE_MAX_BURST_US after the first edge);
//   * the timer: read the level; post it if it differs from the last level posted, stamped with
//     the burst's FIRST edge.
// DECISION: 5 ms settle (Kconfig default). Tactile switches are specified to bounce for up to
// about 5 ms; the timer restarts at every edge it sees, so it reads after 5 ms of quiet, and a
// bounce the driver hid is covered by those 5 ms too. Latency: the post carries the first edge's
// time and the core times its 20 ms debounce from that stamp, so while bounce plus settle stays
// under 20 ms the press shows when it did before (held: 20 + 150 = 170 ms; tap: release + 20 ms):
// 0 ms added. Only when the core handles another event between the first edge and the post (a reed
// edge, a timer) does it take the edge as of that moment (button.h: an older stamp counts as the
// newest), which adds at most bounce + 5 ms. A press or release shorter than 5 ms is not seen; the
// core's 20 ms debounce would drop it anyway.
// Cost: one k_timer start per edge and one expiry per burst, a few per press.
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
//   2. under irq_lock() reads the pin again and compares it with the level the core was last told
//      (the pin's EdgeSettle: initial_state() starts it, every post goes through it); a difference
//      is posted as one correcting ButtonEdge stamped now.
// Neither the ISR nor the settle timer can run between the read and the post (irq_lock), so the
// correction is never stale; a burst the ISR opened in between settles against the corrected
// level, so it is not posted again. A same-level repeat could still reach the core (the resync
// below): the core ignores a level it already has (Buttons::on_edge).
// Every access to the EdgeSettle state is under irq_lock(): the GPIO ISR, the settle timers and the
// resync work item must not interleave.
#include "buttons.h"

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>

#include <xbike/app_events.h>

#include "../event_queue.h"
#include "edge_settle.h"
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
bool g_configured[2];

// CONFIG_XBIKE_BUTTON_EDGE_SETTLE_US in ticks, rounded up (5000 us = 164 ticks).
constexpr std::uint64_t kEdgeSettleTicks =
	(static_cast<std::uint64_t>(CONFIG_XBIKE_BUTTON_EDGE_SETTLE_US) * kTicksPerSecond + 999999U) /
	1000000U;
static_assert(kEdgeSettleTicks >= 1U);
// CONFIG_XBIKE_EDGE_SETTLE_MAX_BURST_US in ticks, rounded up (30000 us = 984 ticks).
constexpr std::uint64_t kMaxBurstTicks =
	(static_cast<std::uint64_t>(CONFIG_XBIKE_EDGE_SETTLE_MAX_BURST_US) * kTicksPerSecond + 999999U) /
	1000000U;
static_assert(kMaxBurstTicks > kEdgeSettleTicks);
// Per button: the level (pressed) the core was last told, and the open burst. Under irq_lock().
EdgeSettle g_settle[2] = {EdgeSettle{kEdgeSettleTicks, kMaxBurstTicks},
			  EdgeSettle{kEdgeSettleTicks, kMaxBurstTicks}};

template <int N>
void on_settle_timer(k_timer *timer);
K_TIMER_DEFINE(g_settle_timer_up, on_settle_timer<0>, nullptr);
K_TIMER_DEFINE(g_settle_timer_down, on_settle_timer<1>, nullptr);
k_timer *const kSettleTimers[2] = {&g_settle_timer_up, &g_settle_timer_down};

// ---- Resync after a dropped edge ----------------------------------------------------------------
// A full queue drops the edge (and counts it). If that was the release, the core would believe the
// button held until the next real edge. So a failed post (or a failed read in the settle timer)
// sets the button's resync flag and schedules ONE delayable work item (k_work_schedule keeps an
// already pending one); about 50 ms later it posts the pin's CURRENT level for every flagged
// button, and reschedules itself while posting keeps failing. A redundant post is harmless: the
// core ignores a level it already has.
constexpr int kResyncMs = 50;
atomic_t g_resync[2];
k_work_delayable g_resync_work;

// Any context.
void request_resync(int i)
{
	atomic_set(&g_resync[i], 1);
	k_work_schedule(&g_resync_work, K_MSEC(kResyncMs));
}

void resync_handler(k_work *)
{
	bool again = false;
	for (int i = 0; i < 2; ++i) {
		if (atomic_set(&g_resync[i], 0) == 0) {
			continue;
		}
		// irq_lock: neither the ISR nor a settle timer can slip in between the read and the post.
		const unsigned int key = irq_lock();
		const int level = gpio_pin_get_dt(&kPins[i]);
		if (level >= 0) {
			const std::uint64_t t = now_ticks();
			g_settle[i].posted(level > 0, t);
			if (!g_events->post(Event::of(t, ButtonEdge{kIds[i], level > 0}))) {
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

// ISR context (PORT event), one instantiation per pin. The level is NOT read here (header
// comment, "Contact bounce").
template <int N>
void on_edge(const device *, gpio_callback *, uint32_t)
{
	const std::uint64_t t = now_ticks();  // first thing: closest to the edge
	const unsigned int key = irq_lock();
	const std::uint64_t at = g_settle[N].on_interrupt(t);
	k_timer_start(kSettleTimers[N], K_TIMEOUT_ABS_TICKS(static_cast<k_ticks_t>(at)), K_NO_WAIT);
	irq_unlock(key);
}

// ISR context (k_timer expiry): pin N has been quiet for the settle time.
template <int N>
void on_settle_timer(k_timer *)
{
	const unsigned int key = irq_lock();
	if (!g_settle[N].burst_open()) {
		irq_unlock(key);
		return;  // a stale expiry: nothing to settle
	}
	const int level = gpio_pin_get_dt(&kPins[N]);  // logical: 1 = pressed
	if (level < 0) {
		// Never seen on this hardware. Drop the burst; the resync reads the pin again.
		g_settle[N].cancel();
		request_resync(N);
		irq_unlock(key);
		return;
	}
	const SettledLevel s = g_settle[N].on_settled(level > 0);
	if (s.post && !g_events->post_from_isr(Event::of(s.ticks, ButtonEdge{kIds[N], s.active}))) {
		request_resync(N);
	}
	irq_unlock(key);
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
			const unsigned int key = irq_lock();
			const int level = gpio_pin_get_dt(&kPins[i]);
			// What the core is told in Boot. main() calls this before init(): no burst is open.
			g_settle[i].start(level > 0);
			irq_unlock(key);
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
			if (level >= 0 && (level > 0) != g_settle[i].last_active()) {
				const std::uint64_t t = now_ticks();
				g_settle[i].posted(level > 0, t);
				events.post(Event::of(t, ButtonEdge{kIds[i], level > 0}));
			}
			irq_unlock(key);
		}
		LOG_INF("buttons: up pin %u, down pin %u, both edges, internal pull-ups, settle %u us",
			kPins[0].pin, kPins[1].pin,
			static_cast<unsigned>(CONFIG_XBIKE_BUTTON_EDGE_SETTLE_US));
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
