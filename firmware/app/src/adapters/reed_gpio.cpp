// Adapter `reed` for the board: the reed switch on D0 (P0.02) as a GPIO input with a both-edge
// interrupt (docs/firmware-architecture.md 3.3, 5.1; catalogue 7.1 R2, R9, R10, R12, R14-R16).
// Packages FW2.2, FW3.15.
//
// Devicetree: the node labelled `xbike_reed` (compatible "xbike,reed") holds the pin with
// GPIO_ACTIVE_LOW: the reed pulls the line LOW when it closes, so the logical level is "closed".
// Pull-up: CONFIG_XBIKE_REED_PULLUP=y (the default: the stock console is gone) means the device
// holds the line high itself with the internal pull-up, and parks it while the magnet rests on the
// reed (below). =n: no pull of our own, for a bike that still has its console (variant A).
//
// ISR (PORT event): take now_ticks() and (re)start the settle timer. It does NOT read the level
// (below, "Contact bounce"). Settle timer: read the settled level; if it differs from the last
// level posted, post ReedEdge stamped with the burst's first edge. Nothing else: no logging, no
// debounce of revolutions (the core debounces). The queue never blocks; a full queue counts the
// loss (R9). With the pull-up the settle timer also gives the settled level to the pull-up policy
// (a few instructions under irq_lock).
//
// ---- Low power: the pin uses SENSE + the PORT event, not a GPIOTE IN channel ----------------
// The board overlay lists P0.02 in the one `sense-edge-mask` of &gpio0 (gpio sense mask block). For
// such a pin the nRF GPIO driver does not allocate a GPIOTE channel for GPIO_INT_EDGE_BOTH (an IN
// channel keeps the GPIOTE block running, about 17 uA in System ON, against about 2.4 uA with the
// PORT event). Edges are emulated with the level-sensitive SENSE detector and the LATCH register
// (nRF Connect SDK v3.4.2, modules/hal/nordic/nrfx/drivers/src/nrfx_gpiote.c, port_event_handle
// and next_sense_cond_call_handler; the nRF52840 has NRF_GPIO_LATCH_PRESENT):
//   * at arming the driver reads the pin and arms SENSE for the OPPOSITE level (get_initial_sense);
//   * when the line reaches that level its LATCH bit sets and the PORT event fires. The ISR reads
//     and clears LATCH, then for each latched pin FLIPS the SENSE it finds (LOW -> HIGH, without
//     reading the pin), calls our handler (always: the trigger is TOGGLE), and only THEN clears the
//     pin's LATCH bit once more. That clear fails only if the line matches the new SENSE at that
//     moment; then the loop runs again.
// Consequences:
//   * A line parked LOW for hours (R2: magnet resting on the reed): SENSE is armed for HIGH, the
//     detector is idle, there is no interrupt and no extra current. Same for parked HIGH.
//   * SENSE always ends opposite to the line (else LATCH stays set and the loop runs again), so the
//     driver never loses its own place and the settle timer need not re-arm the interrupt.
//   * The level our handler reads is NOT reliable. A bounce that makes the line HIGH while the
//     handler runs, and LOW again before the second LATCH clear, sets the LATCH bit (SENSE is
//     already HIGH) and that clear wipes it: the driver now waits, correctly, for HIGH, the line
//     settles LOW without another event, and the handler's only read said "open".
//
// ---- Contact bounce (measured: tools/hil/data/reed-trace-2026-12-02-breadboard.log) -------------
// On the bike (reed through 1 kOhm to D0 and GND, internal pull-up) every magnet pass gave two
// events 90-120 ms apart and both read "open": over about 38 revolutions only 2 closures were read
// as closed, the core counted 2 pulses, the display woke at about revolution 21 and the cadence
// stayed 0. That is the consequence above, every time. (The earlier claim here, that a closure
// shorter than the ISR latency was the only failure mode and not seen with this reed, is wrong.)
// So the handler only notes that the line moved, and the level is read once the line is quiet:
//   * every PORT event: remember the first edge's time (if no burst is open) and restart the
//     one-shot g_settle_timer at now + CONFIG_XBIKE_REED_EDGE_SETTLE_US;
//   * the timer: read the level; post it if it differs from the last level posted (ReedEdgeSettle,
//     reed/edge_settle.h, host-tested), stamped with the burst's first edge, so cadence timing
//     keeps the true moment of the closure; with the pull-up, give it to the policy.
// DECISION: 3 ms settle (Kconfig default). Reed switch bounce lasts well under 1 ms; the timer
// restarts at every bounce edge, so 3 ms is 3 ms of quiet after the last one. The shortest real
// closure is at 250 rpm: 240 ms per revolution and, on this bike, the reed closed for 90-120 ms
// of a 1.1-1.5 s revolution (about 8 %), so about 18 ms: six times the settle time.
// Minimum pulse width: a closure (or an opening) shorter than the settle time is not seen; the
// burst settles at the level already posted and nothing is posted. At 250 rpm that cannot happen.
// Cost: one k_timer start per edge and one expiry per burst: a few per revolution.
//
// ---- The device's own pull-up and the parked magnet (CONFIG_XBIKE_REED_PULLUP=y, FW3.15) -----
// A line held LOW through the internal pull-up draws 3 V / 13 kOhm = about 230 uA. WHEN to stop
// paying that is decided by ReedPullupPolicy (reed/pullup_policy.h, host-tested); this file only
// applies its decisions:
//   * Normal: pull-up on, interrupt on both edges, the ISR and settle path above. Each settled
//     burst also goes to the policy (its level, its first edge's time, even when the level did not
//     change: a burst that settles closed restarts the clock), and the policy arms g_pull_timer
//     kReedParkAfterTicks (5 s) after a closing.
//   * Timer in Normal: read the line (pull-up on). Closed for 5 s or more -> Parked: FIRST the edge
//     interrupt off (the driver sets the pin to NOSENSE, so the PORT event fires neither on the low
//     line nor on a line that drifts once the pull is gone), THEN the pull-up off; an open burst
//     is dropped and its settle timer stopped.
//   * Timer in Parked (once per second): pull-up on, k_busy_wait(kReedSettleMicros), read.
//     Closed: pull-up off again. Open: post ReedEdge{closed = false} stamped with the sample's
//     time, keep the pull-up on, re-enable the edge interrupt (the driver arms SENSE for the
//     opposite of the present level, i.e. LOW), then read once more: a closure that fell between
//     the sample and arming SENSE would otherwise be missed, so it is posted too (a duplicate is
//     harmless: the core's debounce ignores a second "closed" without an "open" between). If the
//     re-arm fails (never seen) it is logged once and retried at every sample period until it works.
//   * init: the same catch-up re-read after the first arming, so a change in that window is posted
//     and a closure starts the park timer.
//   Glitch-free: the pin is never an output. Every reconfiguration is GPIO_INPUT with or without
//   GPIO_PULL_UP: DIR stays input, only PULL changes. System OFF (power_hw::system_off) clears SENSE
//   on every pin and disconnects this pin (power_hw::reed_pin_off: no pull, no input buffer), since
//   the GPIO configuration survives System OFF and the pull-up would drain a flat cell.
//   Every post goes through ReedEdgeSettle (posted()), so its "last level posted" is what the
//   core was last told, whichever path posted it.
//   Policy calls and pin changes run under irq_lock(): the GPIO ISR and the timer expiries are all
//   interrupts and must not interleave. In Parked the ISR and the settle timer drop whatever reaches
//   them (a PORT event latched just before the interrupt was disabled; in the simulator gpio_emul
//   also calls the callbacks on every pin reconfiguration): the line is then known only from the
//   samples. Outside Parked such a stray callback only starts a burst that settles at the level
//   already posted: nothing is posted.
//   Cost while parked: about 0.4 uA on average, an estimate (docs/firmware-architecture.md 5.1).
#include "reed.h"

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <xbike/app_events.h>

#include "../event_queue.h"
#include "reed/edge_settle.h"
#include "reed/pullup_policy.h"
#include "sense_mask.h"

LOG_MODULE_DECLARE(xbike_app, CONFIG_XBIKE_LOG_LEVEL);

namespace xbike::app {

#if defined(CONFIG_ZTEST)
// Test seam (reed.h): empty unless a simulator test defines its own.
__weak void reed_test_before_rearm() {}
#define XBIKE_REED_TEST_BEFORE_REARM() reed_test_before_rearm()
#else
#define XBIKE_REED_TEST_BEFORE_REARM() do { } while (false)
#endif

namespace {

#define XBIKE_REED_NODE DT_NODELABEL(xbike_reed)
static_assert(DT_NODE_HAS_STATUS(XBIKE_REED_NODE, okay), "devicetree node xbike_reed is missing");
XBIKE_ASSERT_IN_SENSE_MASK(XBIKE_REED_NODE, gpios);

const gpio_dt_spec kReedPin = GPIO_DT_SPEC_GET(XBIKE_REED_NODE, gpios);

gpio_callback g_callback;
EventQueue *g_events = nullptr;

constexpr bool kDevicePullup = IS_ENABLED(CONFIG_XBIKE_REED_PULLUP);
ReedPullupPolicy g_policy;

// CONFIG_XBIKE_REED_EDGE_SETTLE_US in ticks, rounded up (3000 us = 99 ticks).
constexpr std::uint64_t kEdgeSettleTicks =
	(static_cast<std::uint64_t>(CONFIG_XBIKE_REED_EDGE_SETTLE_US) * kTicksPerSecond + 999999U) /
	1000000U;
static_assert(kEdgeSettleTicks >= 1U);
// The core starts with the line open; nothing has been posted yet.
ReedEdgeSettle g_settle{kEdgeSettleTicks};

void on_pull_timer(k_timer *timer);
K_TIMER_DEFINE(g_pull_timer, on_pull_timer, nullptr);
void on_settle_timer(k_timer *timer);
K_TIMER_DEFINE(g_settle_timer, on_settle_timer, nullptr);

// Under irq_lock().
void arm_pull_timer(std::uint64_t at)
{
	if (at == kNoDeadline) {
		k_timer_stop(&g_pull_timer);
		return;
	}
	k_timer_start(&g_pull_timer, K_TIMEOUT_ABS_TICKS(static_cast<k_ticks_t>(at)), K_NO_WAIT);
}

// Only the pull changes: the pin stays an input. Under irq_lock().
void set_pull_up(bool on)
{
	(void)gpio_pin_configure_dt(&kReedPin, on ? (GPIO_INPUT | GPIO_PULL_UP) : GPIO_INPUT);
}

bool parked()
{
	return kDevicePullup && g_policy.mode() == ReedPullMode::Parked;
}

// Under irq_lock(). Posts a level read by a path other than the settle timer (ISR context).
void post_level(bool closed, std::uint64_t t)
{
	g_settle.posted(closed, t);
	g_events->post_from_isr(Event::of(t, ReedEdge{closed}));
}

// ISR context (PORT event). The level is NOT read here (header comment, "Contact bounce").
void on_edge(const device *, gpio_callback *, uint32_t)
{
	const std::uint64_t t = now_ticks();  // first thing: closest to the edge
	const unsigned int key = irq_lock();
	if (parked()) {
		irq_unlock(key);
		return;  // the interrupt is off in Parked: a stale event; the samples decide
	}
	const std::uint64_t at = g_settle.on_interrupt(t);
	k_timer_start(&g_settle_timer, K_TIMEOUT_ABS_TICKS(static_cast<k_ticks_t>(at)), K_NO_WAIT);
	irq_unlock(key);
}

// ISR context (k_timer expiry): the line has been quiet for the settle time.
void on_settle_timer(k_timer *)
{
	const unsigned int key = irq_lock();
	if (parked() || !g_settle.burst_open()) {
		g_settle.cancel();
		irq_unlock(key);
		return;  // parked since the burst began, or a stale expiry: nothing to settle
	}
	// A failed read (never seen on this hardware) counts as "open", as in on_pull_timer.
	const bool closed = gpio_pin_get_dt(&kReedPin) > 0;
	const ReedSettled s = g_settle.on_settled(closed);
	if (s.post) {
		g_events->post_from_isr(Event::of(s.ticks, ReedEdge{s.closed}));
	}
	if constexpr (kDevicePullup) {
		arm_pull_timer(g_policy.on_edge(s.closed, s.ticks).next_timer);
	}
	irq_unlock(key);
}

// The edge interrupt is back on (Normal) after a failed re-arm: set when leaving Parked could not
// re-enable it, cleared by the retry at the next timer. ISR context only, under irq_lock().
bool g_rearm_pending = false;

// Under irq_lock(). Re-enables the edge interrupt after Parked, then reads the line once more: a
// closure between the open sample and arming SENSE (the driver arms it for the opposite of the
// level it finds, so a line already LOW gives no event) would otherwise be missed. Returns the
// next timer: the policy's (from `next`, or after the catch-up closing), or a retry in one sample
// period when the re-arm failed.
std::uint64_t rearm_edges(std::uint64_t next, std::uint64_t now)
{
	XBIKE_REED_TEST_BEFORE_REARM();
	const int err = gpio_pin_interrupt_configure_dt(&kReedPin, GPIO_INT_EDGE_BOTH);
	if (err != 0) {
		// Never seen on this hardware. The pull-up is on, so the line itself is right; edges
		// are missed until a retry succeeds. Logged once per failure run, not per retry.
		if (!g_rearm_pending) {
			LOG_ERR("reed: re-arming the edge interrupt failed (%d), retrying every %u ms", err,
				static_cast<unsigned>(kReedSamplePeriodTicks * 1000U / kTicksPerSecond));
		}
		g_rearm_pending = true;
		return add_sat(now, kReedSamplePeriodTicks);
	}
	g_rearm_pending = false;
	if (gpio_pin_get_dt(&kReedPin) > 0) {
		const std::uint64_t t2 = now_ticks();
		next = g_policy.on_edge(true, t2).next_timer;
		post_level(true, t2);
	}
	return next;
}

// ISR context (k_timer expiry). Armed only with CONFIG_XBIKE_REED_PULLUP=y.
void on_pull_timer(k_timer *)
{
	const unsigned int key = irq_lock();
	if (g_rearm_pending) {
		// Normal, pull-up on, interrupt still off: only the retry (the policy is not involved).
		arm_pull_timer(rearm_edges(kNoDeadline, now_ticks()));
		irq_unlock(key);
		return;
	}
	const bool was_parked = g_policy.mode() == ReedPullMode::Parked;
	if (was_parked) {
		set_pull_up(true);
		k_busy_wait(kReedSettleMicros);
	}
	const std::uint64_t t = now_ticks();
	// DECISION: a failed read (never seen on this hardware) counts as "open": the safe side is the
	// pull-up on and the edge interrupt on, which costs current but never a revolution.
	const bool closed = gpio_pin_get_dt(&kReedPin) > 0;
	const ReedPullDecision d = g_policy.on_timer(closed, t);
	std::uint64_t next = d.next_timer;
	if (d.mode == ReedPullMode::Parked) {
		if (!was_parked) {
			(void)gpio_pin_interrupt_configure_dt(&kReedPin, GPIO_INT_DISABLE);
			k_timer_stop(&g_settle_timer);
			g_settle.cancel();
		}
		set_pull_up(false);
	} else if (was_parked) {
		if (d.report_open) {
			post_level(false, t);
		}
		next = rearm_edges(next, t);
	}
	arm_pull_timer(next);
	irq_unlock(key);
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
		constexpr gpio_flags_t pull = kDevicePullup ? GPIO_PULL_UP : 0;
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
		bool closed_at_start = false;
		if constexpr (kDevicePullup) {
			const unsigned int key = irq_lock();
			closed_at_start = gpio_pin_get_dt(&kReedPin) > 0;
			arm_pull_timer(g_policy.start(closed_at_start, now_ticks()).next_timer);
			irq_unlock(key);
		}
		err = gpio_pin_interrupt_configure_dt(&kReedPin, GPIO_INT_EDGE_BOTH);
		if (err != 0) {
			LOG_ERR("reed: interrupt configure failed (%d)", err);
			return err;
		}
		if constexpr (kDevicePullup) {
			// A change between the read above and arming SENSE gives no interrupt (SENSE is
			// armed for the opposite of the level the driver finds). Read again; if it differs,
			// tell the policy (so a closure starts the park timer) and the core. A duplicate,
			// when the ISR did see it, is harmless (the debounce ignores a second "closed"; a
			// second closing only restarts the park clock later).
			// Not covered by the simulator: gpio_emul offers no hook inside init without
			// disturbing the suite's first test, which counts from the first pulse.
			const unsigned int key = irq_lock();
			const bool closed = gpio_pin_get_dt(&kReedPin) > 0;
			if (closed != closed_at_start) {
				const std::uint64_t t = now_ticks();
				arm_pull_timer(g_policy.on_edge(closed, t).next_timer);
				g_settle.posted(closed, t);
				(void)g_events->post(Event::of(t, ReedEdge{closed}));
			}
			irq_unlock(key);
		}
		LOG_INF("reed: pin %u, both edges, pull-up %s", kReedPin.pin,
			kDevicePullup ? "on, off while parked" : "off");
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
