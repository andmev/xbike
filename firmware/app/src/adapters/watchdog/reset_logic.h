#pragma once
// Zephyr-free logic of the `watchdog` adapter (FW2.8): reset-cause mapping, the retained-RAM
// record (magic + checksum), and the slow-RESET counter. Tested on the host
// (tests/host/test_watchdog_logic.cpp). watchdog_nrf.cpp is the only user on the target.
#include <cstddef>
#include <cstdint>

#include <xbike/app_events.h>

namespace xbike::app::wdt {

// ---- Reset cause -------------------------------------------------------------------------
// Bit values of Zephyr's hwinfo reset-cause flags (zephyr/drivers/hwinfo.h). hwinfo_nrf.c
// translates the nRF52 RESETREAS bits into these. watchdog_nrf.cpp static_asserts the values.
constexpr std::uint32_t kCausePin = 1u << 0;            // RESET_PIN       RESETREAS.RESETPIN
constexpr std::uint32_t kCauseWatchdog = 1u << 1;       // RESET_WATCHDOG  RESETREAS.DOG
constexpr std::uint32_t kCauseDebug = 1u << 2;          // RESET_DEBUG     RESETREAS.DIF
constexpr std::uint32_t kCauseSoftware = 1u << 3;       // RESET_SOFTWARE  RESETREAS.SREQ
constexpr std::uint32_t kCausePor = 1u << 4;            // RESET_POR
constexpr std::uint32_t kCauseBrownout = 1u << 5;       // RESET_BROWNOUT
constexpr std::uint32_t kCauseLowPowerWake = 1u << 10;  // RESET_LOW_POWER_WAKE: OFF / LPCOMP / NFC
constexpr std::uint32_t kCauseCpuLockup = 1u << 11;     // RESET_CPU_LOCKUP RESETREAS.LOCKUP
constexpr std::uint32_t kCauseUsb = 1u << 14;           // RESET_USB: wake by VBUS

// Maps the hwinfo cause to the core's reset reason. `fault_recorded` = the retained record holds
// a fingerprint the fatal-error handler stored just before its own reboot (a software reset).
// Priority: a watchdog or lockup is abnormal whatever else is set; then a recorded fault; then
// the benign reasons. Several bits can be set at once because RESETREAS accumulates until cleared.
constexpr ResetReason map_reset_cause(std::uint32_t cause, bool fault_recorded)
{
	if ((cause & kCauseWatchdog) != 0) return ResetReason::Watchdog;
	if ((cause & kCauseCpuLockup) != 0) return ResetReason::Fault;
	if (fault_recorded && (cause & kCauseSoftware) != 0) return ResetReason::Fault;
	if ((cause & kCausePin) != 0) return ResetReason::Pin;
	if ((cause & kCauseSoftware) != 0) return ResetReason::Software;
	if ((cause & (kCauseLowPowerWake | kCauseUsb)) != 0) return ResetReason::WakeUp;
	if ((cause & (kCausePor | kCauseBrownout)) != 0) return ResetReason::PowerOn;
	if (cause == 0) return ResetReason::PowerOn;  // nRF52: RESETREAS == 0 is power-on
	return ResetReason::Unknown;                  // e.g. a debugger reset only
}

// ---- Retained record ---------------------------------------------------------------------
// Lives in a RAM region that no reset except power loss clears. 28 bytes, word aligned.
struct Retained {
	std::uint32_t magic;
	std::uint32_t uptime_s;  // refreshed on every feed; the previous boot's lifetime
	std::uint32_t fault_pc;  // fingerprint (valid when fault_valid != 0)
	std::uint32_t fault_lr;
	std::uint32_t fault_reason;  // Zephyr K_ERR_* value
	std::uint8_t fault_valid;
	std::uint8_t short_resets;  // consecutive slow-RESET presses (update_short_resets)
	std::uint16_t reserved;
	std::uint32_t checksum;  // FNV-1a over every byte before this field
};
static_assert(sizeof(Retained) == 28, "Retained layout");

constexpr std::uint32_t kRetainedMagic = 0x58425744u;  // "XBWD"
constexpr std::uint32_t kFnvOffset = 2166136261u;
constexpr std::uint32_t kFnvPrime = 16777619u;

inline std::uint32_t retained_checksum(const Retained &r)
{
	const auto *p = reinterpret_cast<const std::uint8_t *>(&r);
	std::uint32_t h = kFnvOffset;
	for (std::size_t i = 0; i < offsetof(Retained, checksum); ++i) {
		h = (h ^ p[i]) * kFnvPrime;
	}
	return h;
}

inline void retained_seal(Retained &r)
{
	r.magic = kRetainedMagic;
	r.checksum = retained_checksum(r);
}

inline bool retained_valid(const Retained &r)
{
	return r.magic == kRetainedMagic && r.checksum == retained_checksum(r);
}

inline void retained_reset(Retained &r)
{
	r = Retained{};
	retained_seal(r);
}

// Records a fingerprint; everything else stays as it was (an invalid record is reset first).
inline void retained_store_fault(Retained &r, std::uint32_t pc, std::uint32_t lr,
				 std::uint32_t reason)
{
	if (!retained_valid(r)) retained_reset(r);
	r.fault_pc = pc;
	r.fault_lr = lr;
	r.fault_reason = reason;
	r.fault_valid = 1;
	retained_seal(r);
}

// ---- Slow RESET counter (5.5) ------------------------------------------------------------
constexpr std::uint32_t kSlowResetMinS = 2;
constexpr std::uint32_t kSlowResetMaxS = 10;
constexpr std::uint8_t kSlowResetCap = 250;  // saturates; the consumer compares with 5

// Next count: a RESET-pin reset after a boot that lived kSlowResetMinS..kSlowResetMaxS seconds
// adds one; anything else (quick press, a boot that lived longer, any other reset) clears it.
constexpr std::uint8_t update_short_resets(std::uint8_t count, ResetReason reason,
					   std::uint32_t previous_uptime_s)
{
	if (reason == ResetReason::Pin && previous_uptime_s >= kSlowResetMinS &&
	    previous_uptime_s <= kSlowResetMaxS) {
		return count < kSlowResetCap ? static_cast<std::uint8_t>(count + 1) : count;
	}
	return 0;
}

// ---- Boot-time decision ------------------------------------------------------------------
struct BootDecision {
	ResetReason reason = ResetReason::Unknown;
	std::uint32_t previous_uptime_s = 0;
	bool fault_valid = false;
	std::uint32_t fault_pc = 0;
	std::uint32_t fault_lr = 0;
	std::uint32_t fault_reason = 0;
	std::uint8_t short_resets = 0;
};

// Reads `r` (RAM at boot, possibly garbage) and the hardware cause, and rewrites `r` for this
// boot: uptime 0, fingerprint consumed, counter updated. A cold boot (power-on, brown-out, wake
// from System OFF) or an invalid record yields zeros: nothing survives power loss.
inline BootDecision retained_on_boot(Retained &r, std::uint32_t cause)
{
	const bool valid = retained_valid(r);
	const bool fault = valid && r.fault_valid != 0;
	BootDecision d;
	d.reason = map_reset_cause(cause, fault);
	const bool cold = d.reason == ResetReason::PowerOn || d.reason == ResetReason::WakeUp;
	if (!valid || cold) {
		retained_reset(r);
		return d;
	}
	d.previous_uptime_s = r.uptime_s;
	d.fault_valid = fault;
	if (fault) {
		d.fault_pc = r.fault_pc;
		d.fault_lr = r.fault_lr;
		d.fault_reason = r.fault_reason;
	}
	d.short_resets = update_short_resets(r.short_resets, d.reason, d.previous_uptime_s);
	Retained next{};
	next.short_resets = d.short_resets;
	retained_seal(next);
	r = next;
	return d;
}

} // namespace xbike::app::wdt
