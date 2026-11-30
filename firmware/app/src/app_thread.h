#pragma once
// The app thread: the single owner of AppCore (docs/firmware-architecture.md 3.1 rule 2, 3.3).
//
// Loop: take an event -> AppCore::handle -> execute every command through the adapters -> feed
// the watchdog. Every adapter command method therefore runs on this thread. ArmTick and ArmTimer
// are executed here by two k_timers whose expiry functions (ISR context) post Tick events.
#include <zephyr/kernel.h>

#include <cstdint>

#include <xbike/app_core.h>
#include <xbike/app_events.h>

#include "adapters/ble_cycling.h"
#include "adapters/buttons.h"
#include "adapters/display.h"
#include "adapters/grip.h"
#include "adapters/home.h"
#include "adapters/led.h"
#include "adapters/power.h"
#include "adapters/store.h"
#include "adapters/watchdog.h"
#include "event_queue.h"

namespace xbike::app {

// The command executors. `home` is used only when CONFIG_XBIKE_MATTER=y (may be null otherwise).
// `display`, `grip` and `enter_bootloader` may be null (a test without them): those commands are
// then dropped, as an absent display would drop them (D1). main() sets enter_uf2_bootloader
// (adapters/bootloader.h).
struct Adapters {
	BleCycling *ble = nullptr;
	Store *store = nullptr;
	Leds *led = nullptr;
	Power *power = nullptr;
	Watchdog *watchdog = nullptr;
	Home *home = nullptr;
	Display *display = nullptr;
	Grip *grip = nullptr;
	void (*enter_bootloader)() = nullptr;
};

// The rest of what the Boot event carries: the buttons as read at boot (U15, U16) and the
// information screen's fields.
struct BootInfo {
	ButtonsState buttons;
	const char *fw_version = nullptr;  // must stay valid while the Boot event is handled
	std::uint16_t address_tail = 0;    // last two bytes of the Bluetooth address
};

// Builds the Boot event payload from what main() gathered before any radio started.
Boot make_boot(const ResetInfo &reset, const BootPower &power, const StoredState &stored,
	       const BootInfo &info = BootInfo{});

class AppThread {
 public:
	using Observer = void (*)(const Event &e);

	AppThread(AppCore &core, EventQueue &events, const Adapters &adapters);

	// Prepares the timers. Call once, before handle() or start().
	void init();
	// Handles one event on the CALLING thread. main() uses it for Boot before start(); after
	// start() only the app thread itself may call it.
	void handle(const Event &e);
	// Spawns the app thread (CONFIG_XBIKE_APP_THREAD_PRIORITY, CONFIG_XBIKE_APP_STACK_SIZE).
	// Only one AppThread may be started per image (the stack is static).
	void start();

	// Test hook: called on the app thread with each event before AppCore sees it.
	void set_observer(Observer observer) { observer_ = observer; }
	// --- store/diagnostics wiring (FW2.7) ---
	// Called on the thread that handled the event, after its commands were executed. The diagnostics
	// snapshot uses it to publish the journal and the command-overflow count.
	using PostHandler = void (*)(const AppCore &core, std::uint32_t command_overflows);
	void set_post_handler(PostHandler handler) { post_handler_ = handler; }
	// --- end store/diagnostics wiring ---
	std::uint32_t command_overflows() const { return out_.overflows(); }
	k_tid_t tid() { return &thread_; }

 private:
	static void run(void *self, void *, void *);
	static void on_timer(k_timer *timer);
	void execute(const Command &c);
	void wait_for_display();

	// D14: two I2C transactions at the 100 ms TWIM timeout (a frame on the bus, then the blank)
	// plus margin.
	static constexpr std::int32_t kDisplayShutdownWaitMs = 300;

	AppCore &core_;
	EventQueue &events_;
	Adapters adapters_;
	CommandQueue out_;
	Observer observer_ = nullptr;
	PostHandler post_handler_ = nullptr;  // FW2.7
	k_timer tick_timer_;      // ArmTick: 1 Hz Tick
	k_timer deadline_timer_;  // ArmTimer: one Tick after a delay
	bool tick_on_ = false;
	std::uint32_t lost_seen_ = 0;
	k_thread thread_;
};

} // namespace xbike::app
