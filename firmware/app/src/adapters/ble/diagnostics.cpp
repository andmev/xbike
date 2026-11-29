// Pure part of the Diagnostics service: the Status byte layout (host-tested).
#include "diagnostics.h"

namespace xbike::app::ble {

namespace {
void put_u32(std::uint8_t *p, std::uint32_t v)
{
	p[0] = static_cast<std::uint8_t>(v);
	p[1] = static_cast<std::uint8_t>(v >> 8);
	p[2] = static_cast<std::uint8_t>(v >> 16);
	p[3] = static_cast<std::uint8_t>(v >> 24);
}
} // namespace

void encode_status(const DiagnosticsStatus &s, std::uint8_t out[kStatusSize])
{
	out[0] = kStatusLayoutVersion;
	out[1] = s.info.reset_reason;
	out[2] = 0;
	out[3] = 0;
	put_u32(out + 4, s.uptime_s);
	put_u32(out + 8, s.events_lost);
	put_u32(out + 12, s.info.command_overflows);
	put_u32(out + 16, s.info.journal_dropped);
	put_u32(out + 20, s.notify_skipped);
	put_u32(out + 24, s.adv_start_failures);
	put_u32(out + 28, s.notify_sent);
}

} // namespace xbike::app::ble
