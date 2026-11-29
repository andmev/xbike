#include "store_codec.h"

#include <cstring>

namespace xbike::app::store {

namespace {
void put_u32(std::uint8_t *p, std::uint32_t v)
{
	p[0] = static_cast<std::uint8_t>(v);
	p[1] = static_cast<std::uint8_t>(v >> 8);
	p[2] = static_cast<std::uint8_t>(v >> 16);
	p[3] = static_cast<std::uint8_t>(v >> 24);
}
std::uint32_t get_u32(const std::uint8_t *p)
{
	return static_cast<std::uint32_t>(p[0]) | static_cast<std::uint32_t>(p[1]) << 8 |
	       static_cast<std::uint32_t>(p[2]) << 16 | static_cast<std::uint32_t>(p[3]) << 24;
}
} // namespace

std::uint16_t crc16(const std::uint8_t *data, std::size_t len)
{
	std::uint16_t crc = 0xFFFF;
	for (std::size_t i = 0; i < len; ++i) {
		crc = static_cast<std::uint16_t>(crc ^ (static_cast<std::uint16_t>(data[i]) << 8));
		for (int b = 0; b < 8; ++b) {
			crc = static_cast<std::uint16_t>((crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1);
		}
	}
	return crc;
}

std::size_t seal(const std::uint8_t *payload, std::size_t payload_len, std::uint8_t *out)
{
	if (out != payload) {
		std::memmove(out, payload, payload_len);
	}
	const std::uint16_t c = crc16(out, payload_len);
	out[payload_len] = static_cast<std::uint8_t>(c);
	out[payload_len + 1] = static_cast<std::uint8_t>(c >> 8);
	return payload_len + kCrcSize;
}

bool check(const std::uint8_t *in, std::size_t len, std::size_t expected_payload)
{
	if (in == nullptr || len != expected_payload + kCrcSize) {
		return false;
	}
	const std::uint16_t stored = static_cast<std::uint16_t>(in[expected_payload] |
								 in[expected_payload + 1] << 8);
	return stored == crc16(in, expected_payload);
}

std::size_t encode_version(std::uint8_t v, std::uint8_t *out)
{
	return seal(&v, 1, out);
}

std::size_t encode_level(std::uint8_t level, std::uint8_t *out)
{
	return seal(&level, 1, out);
}

std::size_t encode_crash(const CrashData &c, std::uint8_t *out)
{
	std::uint8_t p[kCrashPayload] = {};
	p[0] = c.count;
	for (std::size_t i = 0; i < 5; ++i) {
		put_u32(p + 1 + 4 * i, c.uptimes[i]);
	}
	return seal(p, sizeof p, out);
}

std::size_t encode_page(const JournalPage &p, std::uint8_t *out)
{
	std::uint8_t buf[kPageMaxPayload] = {};
	put_u32(buf, p.base_seq);
	buf[4] = p.n;
	for (std::size_t i = 0; i < p.n && i < kRecordsPerPage; ++i) {
		encode_record(p.rec[i], buf + 5 + kJournalRecordSize * i);
	}
	return seal(buf, 5 + kJournalRecordSize * p.n, out);
}

bool decode_version(const std::uint8_t *in, std::size_t len, std::uint8_t &v)
{
	if (!check(in, len, kVersionPayload)) {
		return false;
	}
	v = in[0];
	return true;
}

bool decode_level(const std::uint8_t *in, std::size_t len, std::uint8_t &level)
{
	if (!check(in, len, kLevelPayload) || in[0] == 0 || in[0] > kMaxStoredLevel) {
		return false;
	}
	level = in[0];
	return true;
}

bool decode_crash(const std::uint8_t *in, std::size_t len, CrashData &c)
{
	if (!check(in, len, kCrashPayload) || in[0] > 5) {
		return false;
	}
	c.count = in[0];
	for (std::size_t i = 0; i < 5; ++i) {
		c.uptimes[i] = i < c.count ? get_u32(in + 1 + 4 * i) : 0;
	}
	return true;
}

bool decode_page(const std::uint8_t *in, std::size_t len, JournalPage &p)
{
	if (in == nullptr || len < 5 + kCrcSize) {
		return false;
	}
	const std::size_t n = in[4];
	if (n < 1 || n > kRecordsPerPage || !check(in, len, 5 + kJournalRecordSize * n)) {
		return false;
	}
	const std::uint32_t base = get_u32(in);
	if (base % kRecordsPerPage != 0) {
		return false;
	}
	JournalPage out;
	out.base_seq = base;
	out.n = static_cast<std::uint8_t>(n);
	for (std::size_t i = 0; i < n; ++i) {
		out.rec[i] = decode_record(in + 5 + kJournalRecordSize * i);
		if (out.rec[i].type == 0) {
			return false;
		}
	}
	p = out;
	return true;
}

void page_key(std::size_t page, char out[kPageKeySize])
{
	std::memcpy(out, "xbike/j/", 8);
	out[8] = static_cast<char>('0' + (page % kJournalPages));
	out[9] = '\0';
}

int parse_page_name(const char *name)
{
	if (name == nullptr || name[0] != 'j' || name[1] != '/' || name[2] < '0' ||
	    name[2] >= static_cast<char>('0' + kJournalPages) || name[3] != '\0') {
		return -1;
	}
	return name[2] - '0';
}

} // namespace xbike::app::store
