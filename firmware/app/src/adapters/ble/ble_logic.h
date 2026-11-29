#pragma once
// Decision logic of the `ble_cycling` adapter, kept free of Zephyr so it runs in host unit tests
// (firmware/app/tests/host). The Zephyr glue (ble_cycling_zephyr.cpp) owns the locking and the
// Bluetooth calls; these classes only decide.
//
//   Links      which connection gets which notification (edge case B2)
//   AdvEngine  the advertising state machine: what the core last commanded, whether our
//              advertiser runs, and the restart after a connection or a recycled connection
//              object (5.2; B3, B4, B11)
//   NotifyStats skipped notifications (B1: cumulative counters make a lost one harmless)
//
// Not thread-safe: the adapter serialises every call (one spinlock).
#include <cstddef>
#include <cstdint>

namespace xbike::app::ble {

// Connection slots: two Watches + one spare (Matter commissioning later). = CONFIG_BT_MAX_CONN,
// checked by a static_assert in the adapter.
inline constexpr std::size_t kMaxLinks = 3;

enum class Channel : std::uint8_t { Csc = 0, Cps = 1 };

// Connections by stack index (bt_conn_index(): 0 .. kMaxLinks-1) and their subscriptions.
class Links {
 public:
	// false (and no change) for an out-of-range index or a slot already in use.
	bool connect(std::size_t index);
	// false for an out-of-range or unused index. Subscriptions die with the link.
	bool disconnect(std::size_t index);
	// false for an out-of-range or unused index.
	bool subscribe(std::size_t index, Channel ch, bool enabled);

	bool connected(std::size_t index) const;
	bool wants(std::size_t index, Channel ch) const;
	// Bit i set = link i is connected and subscribed to `ch`: exactly the links to notify.
	std::uint8_t targets(Channel ch) const;
	std::size_t count() const;

 private:
	struct Slot {
		bool used = false;
		bool csc = false;
		bool cps = false;
	};
	Slot slots_[kMaxLinks] = {};
};

// Outcome of a Bluetooth call, classified by the adapter (errno values differ between libcs).
enum class BtResult : std::uint8_t {
	Ok,
	Already,      // -EALREADY: the advertiser already runs
	NoMemory,     // -ENOMEM: no free connection object (all slots taken or not yet recycled)
	NotConnected, // -ENOTCONN: the link went away (notifications)
	Other,
};

struct AdvAction {
	enum class Kind : std::uint8_t { None, Start, Stop };
	Kind kind = Kind::None;
	std::uint16_t interval_units = 0;  // Start only, 0.625 ms units
	std::uint32_t epoch = 0;           // pass back to on_result()
};

class AdvEngine {
 public:
	static constexpr std::uint32_t kRetryMs = 1000;  // B4: retry a failed start after a pause

	explicit AdvEngine(std::size_t max_links = kMaxLinks) : max_links_(max_links) {}

	// Commands from the core (AdvStart / AdvStop), app thread.
	void command_start(std::uint16_t interval_units);
	void command_stop();
	// A central connected to us: a legacy connectable advertiser stops by itself at that moment.
	void on_connected();

	// What to do now, given the current number of links. Execute it, then call on_result();
	// repeat until None (a changed interval takes Stop then Start).
	AdvAction next(std::size_t links) const;
	// Records the outcome. Returns a delay in ms after which next() must be tried again
	// (0 = no timed retry needed; a connection change or a command will kick it).
	std::uint32_t on_result(const AdvAction &action, BtResult result);

	bool wanted() const { return want_; }
	bool running() const { return running_; }
	std::uint16_t running_interval() const { return running_interval_; }
	std::uint32_t start_failures() const { return start_failures_; }

 private:
	std::size_t max_links_;
	bool want_ = false;
	std::uint16_t want_interval_ = 0;
	bool running_ = false;
	std::uint16_t running_interval_ = 0;  // 0 = running with unknown parameters
	std::uint32_t epoch_ = 0;             // + 1 on every connection: a Start in flight is stale
	std::uint32_t start_failures_ = 0;
};

// Per-notification outcomes. Skips are counted, never retried (B1).
class NotifyStats {
 public:
	void record(BtResult r);
	std::uint32_t sent() const { return sent_; }
	std::uint32_t skipped() const { return not_connected_ + no_memory_ + other_; }
	std::uint32_t not_connected() const { return not_connected_; }
	std::uint32_t no_memory() const { return no_memory_; }
	std::uint32_t other() const { return other_; }

 private:
	std::uint32_t sent_ = 0;
	std::uint32_t not_connected_ = 0;
	std::uint32_t no_memory_ = 0;
	std::uint32_t other_ = 0;
};

} // namespace xbike::app::ble
