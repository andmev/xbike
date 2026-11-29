#pragma once
// Helpers shared by the store tests: raw access to the flash simulator, a "reboot" of settings, and
// the simulator's erase counter.
#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/drivers/flash/flash_simulator.h>
#include <zephyr/settings/settings.h>
#include <zephyr/stats/stats.h>
#include <zephyr/storage/flash_map.h>

#include <cstdint>
#include <cstring>

#include <xbike/journal.h>

#include "adapters/store/settings_store.h"
#include "adapters/ble/diagnostics.h"

extern "C" bool settings_subsys_initialized;  // zephyr/subsys/settings/src/settings_init.c

namespace fixture {

inline std::uint8_t *partition()
{
	const struct device *sim = DEVICE_DT_GET(DT_NODELABEL(flashcontroller0));
	size_t size = 0;
	std::uint8_t *base = static_cast<std::uint8_t *>(flash_simulator_get_memory(sim, &size));
	return base + FIXED_PARTITION_OFFSET(storage_partition);
}

constexpr std::size_t kPartitionSize = FIXED_PARTITION_SIZE(storage_partition);

// Blank flash, as after a mass erase.
inline void wipe()
{
	std::memset(partition(), 0xFF, kPartitionSize);
}

// A reboot as far as settings are concerned: the next SettingsStore::load() mounts NVS again from
// the flash content and rebuilds every RAM structure.
inline void reboot_settings()
{
	settings_subsys_initialized = false;
}

// Position of `pattern` inside the partition, or -1.
inline long find(const std::uint8_t *pattern, std::size_t len)
{
	const std::uint8_t *p = partition();
	for (std::size_t i = 0; i + len <= kPartitionSize; ++i) {
		if (std::memcmp(p + i, pattern, len) == 0) {
			return static_cast<long>(i);
		}
	}
	return -1;
}

struct SimCounters {
	std::uint32_t erase_calls = 0;
	std::uint32_t bytes_written = 0;
};

inline int pick(struct stats_hdr *hdr, void *arg, const char *name, uint16_t off)
{
	auto *c = static_cast<SimCounters *>(arg);
	const std::uint32_t v = *reinterpret_cast<std::uint32_t *>(reinterpret_cast<std::uint8_t *>(hdr) + off);
	if (std::strcmp(name, "flash_erase_calls") == 0) {
		c->erase_calls = v;
	} else if (std::strcmp(name, "bytes_written") == 0) {
		c->bytes_written = v;
	}
	return 0;
}

inline SimCounters counters()
{
	SimCounters c;
	struct stats_hdr *hdr = stats_group_find("flash_sim_stats");
	if (hdr != nullptr) {
		stats_walk(hdr, pick, &c);
	}
	return c;
}

inline xbike::JournalRecord record(std::uint32_t i)
{
	xbike::JournalRecord r{};
	r.uptime_s = 1000 + i;
	r.type = static_cast<std::uint8_t>(1 + i % xbike::kJournalLastKnownType);
	r.arg8 = static_cast<std::uint8_t>(i);
	r.arg16 = static_cast<std::uint16_t>(i * 7);
	return r;
}

} // namespace fixture
