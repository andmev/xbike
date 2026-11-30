#pragma once
// The connection parameters the bridge asks a central for, checked against Apple's Accessory Design
// Guidelines R32 Update 1, section 57.6 (docs/apple-ble-compliance.md rows C3-C12). The adapter
// static_asserts the configured CONFIG_BT_PERIPHERAL_PREF_* values with these functions, so an edit
// of prj.conf that breaks a rule fails the build instead of being rejected by a Watch.
//
// Pure, no Zephyr includes: unit-tested on the host (firmware/app/tests/host/test_conn_params.cpp).
//
// Units are the ones the Kconfig options and the HCI use: intervals in 1.25 ms, the supervision
// timeout in 10 ms, the peripheral latency in connection events. All arithmetic is done in
// microseconds in 64 bits, so no rule depends on rounding.
#include <cstdint>

namespace xbike::app::ble {

struct ConnParams {
    std::uint16_t min_interval;  // 1.25 ms units
    std::uint16_t max_interval;  // 1.25 ms units
    std::uint16_t latency;       // connection events the peripheral may skip
    std::uint16_t timeout;       // 10 ms units
};

// One bit per rule; a result of 0 means every rule holds. Row names as in the audit table.
enum ConnRule : std::uint32_t {
    kRuleLatencyAtMost30 = 1u << 0,          // C3  latency <= 30
    kRuleTimeout6To18s = 1u << 1,            // C4  6 s <= timeout <= 18 s
    kRuleMinAtLeast15ms = 1u << 2,           // C5  min >= 15 ms
    kRuleMinAtMost2s = 1u << 3,              // C6  min <= 2 s
    kRuleMinMultipleOf15ms = 1u << 4,        // C7  min a multiple of 15 ms
    kRuleMaxAtLeastMinPlus15ms = 1u << 5,    // C8  max >= min + 15 ms, or max == min == 15 ms
    kRuleMaxTimesLatencyAtMost6s = 1u << 6,  // C9  max x (latency + 1) <= 6 s
    kRuleTimeoutAbove3Events = 1u << 7,      // C10 timeout > max x (latency + 1) x 3
    kRuleWatchMinMultipleOf30ms = 1u << 8,   // C11 Watch: min >= 30 ms and a multiple of 30 ms
    kRuleWatchMaxAtLeastMinPlus30ms = 1u << 9,  // C12 Watch: max >= min + 30 ms, or max == min == 30 ms
    // Not in the ADG text, which states the "multiple of" rules for the minimum only: the
    // project also holds the maximum to them (an interval the central may pick is then always on
    // the 15 / 30 ms grid). DECISION: stricter than required, costs nothing.
    kRuleMaxMultipleOf15ms = 1u << 10,       // P1
    kRuleWatchMaxMultipleOf30ms = 1u << 11,  // P2
    kRuleMaxNotBelowMin = 1u << 12,          // Core spec: Interval_Max >= Interval_Min
};

constexpr std::uint64_t interval_us(std::uint16_t units) { return std::uint64_t{units} * 1250u; }
constexpr std::uint64_t timeout_us(std::uint16_t units) { return std::uint64_t{units} * 10000u; }

constexpr std::uint64_t kMs = 1000;
constexpr std::uint64_t kS = 1000 * kMs;

// The rules every Apple device applies (57.6 "general").
constexpr std::uint32_t general_violations(const ConnParams &p)
{
    const std::uint64_t min = interval_us(p.min_interval);
    const std::uint64_t max = interval_us(p.max_interval);
    const std::uint64_t to = timeout_us(p.timeout);
    const std::uint64_t span = max * (std::uint64_t{p.latency} + 1);  // max x (latency + 1)
    std::uint32_t v = 0;
    if (p.latency > 30) {
        v |= kRuleLatencyAtMost30;
    }
    if (to < 6 * kS || to > 18 * kS) {
        v |= kRuleTimeout6To18s;
    }
    if (min < 15 * kMs) {
        v |= kRuleMinAtLeast15ms;
    }
    if (min > 2 * kS) {
        v |= kRuleMinAtMost2s;
    }
    if (min % (15 * kMs) != 0) {
        v |= kRuleMinMultipleOf15ms;
    }
    if (!(max >= min + 15 * kMs || (max == 15 * kMs && min == 15 * kMs))) {
        v |= kRuleMaxAtLeastMinPlus15ms;
    }
    if (span > 6 * kS) {
        v |= kRuleMaxTimesLatencyAtMost6s;
    }
    if (!(to > span * 3)) {
        v |= kRuleTimeoutAbove3Events;
    }
    if (max % (15 * kMs) != 0) {
        v |= kRuleMaxMultipleOf15ms;
    }
    if (max < min) {
        v |= kRuleMaxNotBelowMin;
    }
    return v;
}

// The additional Apple Watch rules (57.6 "Apple Watch").
constexpr std::uint32_t watch_violations(const ConnParams &p)
{
    const std::uint64_t min = interval_us(p.min_interval);
    const std::uint64_t max = interval_us(p.max_interval);
    std::uint32_t v = 0;
    if (min < 30 * kMs || min % (30 * kMs) != 0) {
        v |= kRuleWatchMinMultipleOf30ms;
    }
    if (!(max >= min + 30 * kMs || (max == 30 * kMs && min == 30 * kMs))) {
        v |= kRuleWatchMaxAtLeastMinPlus30ms;
    }
    if (max % (30 * kMs) != 0) {
        v |= kRuleWatchMaxMultipleOf30ms;
    }
    return v;
}

constexpr std::uint32_t apple_violations(const ConnParams &p)
{
    return general_violations(p) | watch_violations(p);
}

// The request (prj.conf CONFIG_BT_PERIPHERAL_PREF_*): 90-120 ms, latency 0, 6 s. 90-120 ms keeps
// ~100 ms (Nordic's advice for coexistence with Thread) and is the narrowest Watch-legal window
// around it; a 1 Hz notification stream needs nothing faster.
constexpr ConnParams kRequested{72, 96, 0, 600};
constexpr bool operator==(const ConnParams &a, const ConnParams &b)
{
    return a.min_interval == b.min_interval && a.max_interval == b.max_interval &&
           a.latency == b.latency && a.timeout == b.timeout;
}

// LE 1M PHY air time of a link-layer data PDU with `octets` payload bytes, in microseconds
// (Core Vol 6 Part B 4.5.10: (payload + 14) x 8 us; 27 -> 328, 251 -> 2120). The bridge asks for
// this together with its maximum length in its own data length update at connect (D2).
constexpr std::uint16_t data_len_time_us(std::uint16_t octets)
{
    return static_cast<std::uint16_t>((octets + 14u) * 8u);
}

// The latency recommended for the power package (R6) to measure: the device may then skip up to
// four empty connection events (see events_per_s_x1000 and docs/apple-ble-compliance.md).
constexpr std::uint16_t kRecommendedLatency = 4;

// Event-count model, not a power figure: the connection events per second at which the peripheral
// has to switch its radio on, in thousandths, for a central that grants `interval_units` and
// `latency` and a peripheral that sends data in `data_events_per_s` events per second (1 for our
// 1 Hz CSC + CPS tick: both notifications leave in the same event). With latency L the peripheral
// listens at least every (L + 1)-th event; a data event also counts as a listen and restarts that
// count, so per second: data + (events - data) / (L + 1), and never more than every event.
constexpr std::uint32_t events_per_s_x1000(std::uint16_t interval_units, std::uint16_t latency,
                       std::uint32_t data_events_per_s)
{
    const std::uint64_t events_x1000 = 1000ULL * kS / interval_us(interval_units);
    const std::uint64_t data_x1000 = std::uint64_t{data_events_per_s} * 1000;
    if (data_x1000 >= events_x1000) {
        return static_cast<std::uint32_t>(events_x1000);
    }
    return static_cast<std::uint32_t>(data_x1000 +
                      (events_x1000 - data_x1000) / (std::uint64_t{latency} + 1));
}

} // namespace xbike::app::ble
