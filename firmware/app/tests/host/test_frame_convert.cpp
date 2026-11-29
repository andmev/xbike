// Core framebuffer -> SSD1306 page layout: display/frame_convert.h (FW3.6). The expected bytes are
// written out by hand, so a bit-order (MSB/LSB), byte-order or row/column transposition mistake
// in the conversion cannot pass by agreeing with itself.
#include <cstdint>
#include <cstring>

#include "display/frame_convert.h"
#include "third_party/doctest.h"

using namespace xbike;
using namespace xbike::app::display;

namespace {

void set_px(Framebuffer &f, int x, int y)
{
	f[static_cast<std::size_t>(y) * 16u + static_cast<std::size_t>(x / 8)] |=
		static_cast<std::uint8_t>(0x80u >> (x % 8));
}

std::size_t at(int page, int x)
{
	return static_cast<std::size_t>(page * 128 + x);
}

PageFrame convert(const Framebuffer &f)
{
	PageFrame out;
	std::memset(out.bytes, 0xA5, sizeof(out.bytes));  // every byte must be written
	to_pages(f, out);
	return out;
}

int lit_count(const PageFrame &p)
{
	int n = 0;
	for (std::uint8_t b : p.bytes) {
		for (int i = 0; i < 8; ++i) {
			n += (b >> i) & 1;
		}
	}
	return n;
}

} // namespace

TEST_CASE("frame convert: a blank frame is blank, a full frame is full")
{
	Framebuffer f{};
	PageFrame p = convert(f);
	for (std::uint8_t b : p.bytes) {
		CHECK(b == 0x00);
	}
	f.fill(0xFF);
	p = convert(f);
	for (std::uint8_t b : p.bytes) {
		CHECK(b == 0xFF);
	}
}

TEST_CASE("frame convert: one pixel in each corner")
{
	struct Case {
		int x, y;
		std::size_t index;
		std::uint8_t byte;
	};
	const Case cases[] = {
		{0, 0, at(0, 0), 0x01},      // top left: page 0, column 0, LSB
		{127, 0, at(0, 127), 0x01},  // top right: page 0, last column, LSB
		{0, 63, at(7, 0), 0x80},     // bottom left: page 7, column 0, MSB
		{127, 63, at(7, 127), 0x80}, // bottom right
	};
	for (const Case &c : cases) {
		CAPTURE(c.x);
		CAPTURE(c.y);
		Framebuffer f{};
		set_px(f, c.x, c.y);
		const PageFrame p = convert(f);
		CHECK(p.bytes[c.index] == c.byte);
		CHECK(lit_count(p) == 1);
	}
}

TEST_CASE("frame convert: neighbours along x and along y land in different places")
{
	// (1, 0) and (0, 1) are the classic transposition pair.
	Framebuffer f{};
	set_px(f, 1, 0);
	PageFrame p = convert(f);
	CHECK(p.bytes[at(0, 1)] == 0x01);
	CHECK(lit_count(p) == 1);

	f = Framebuffer{};
	set_px(f, 0, 1);
	p = convert(f);
	CHECK(p.bytes[at(0, 0)] == 0x02);
	CHECK(lit_count(p) == 1);

	// (8, 0) is the MSB of the core's second byte; (0, 8) is the first row of page 1.
	f = Framebuffer{};
	set_px(f, 8, 0);
	set_px(f, 0, 8);
	p = convert(f);
	CHECK(p.bytes[at(0, 8)] == 0x01);
	CHECK(p.bytes[at(1, 0)] == 0x01);
	CHECK(lit_count(p) == 2);
}

TEST_CASE("frame convert: a one-pixel border")
{
	Framebuffer f{};
	for (int x = 0; x < 128; ++x) {
		set_px(f, x, 0);
		set_px(f, x, 63);
	}
	for (int y = 0; y < 64; ++y) {
		set_px(f, 0, y);
		set_px(f, 127, y);
	}
	const PageFrame p = convert(f);
	for (int page = 0; page < 8; ++page) {
		CAPTURE(page);
		CHECK(p.bytes[at(page, 0)] == 0xFF);
		CHECK(p.bytes[at(page, 127)] == 0xFF);
		const std::uint8_t inner = page == 0 ? 0x01 : page == 7 ? 0x80 : 0x00;
		for (int x = 1; x < 127; ++x) {
			CHECK(p.bytes[at(page, x)] == inner);
		}
	}
}

TEST_CASE("frame convert: the diagonal x = y")
{
	Framebuffer f{};
	for (int i = 0; i < 64; ++i) {
		set_px(f, i, i);
	}
	const PageFrame p = convert(f);
	for (int page = 0; page < 8; ++page) {
		for (int x = 0; x < 128; ++x) {
			const bool on_diag = x / 8 == page && x < 64;
			const std::uint8_t want =
				on_diag ? static_cast<std::uint8_t>(1u << (x % 8)) : std::uint8_t{0};
			CHECK(p.bytes[at(page, x)] == want);
		}
	}
}

TEST_CASE("frame convert: an asymmetric glyph (F) keeps its orientation")
{
	// An 8 x 8 "F" at x 16..23, y 8..15 (page 1):
	//   y8  #####...   0xF8
	//   y9  #.......   0x80
	//   y10 #.......
	//   y11 ####....   0xF0
	//   y12 #.......
	//   y13 #.......
	//   y14 #.......
	//   y15 ........
	const std::uint8_t rows[8] = {0xF8, 0x80, 0x80, 0xF0, 0x80, 0x80, 0x80, 0x00};
	Framebuffer f{};
	for (int r = 0; r < 8; ++r) {
		f[static_cast<std::size_t>(8 + r) * 16u + 2u] = rows[r];
	}
	const PageFrame p = convert(f);
	CHECK(p.bytes[at(1, 16)] == 0x7F);  // the stem: rows 0..6
	CHECK(p.bytes[at(1, 17)] == 0x09);  // rows 0 and 3
	CHECK(p.bytes[at(1, 18)] == 0x09);
	CHECK(p.bytes[at(1, 19)] == 0x09);
	CHECK(p.bytes[at(1, 20)] == 0x01);  // only the top bar reaches x = 20
	for (int x = 21; x < 24; ++x) {
		CHECK(p.bytes[at(1, x)] == 0x00);
	}
	CHECK(lit_count(p) == 7 + 2 + 2 + 2 + 1);
}

TEST_CASE("frame convert: every pixel of a pseudo-random frame lands at its own place")
{
	Framebuffer f{};
	std::uint32_t s = 0x12345678u;
	for (auto &b : f) {
		s = s * 1664525u + 1013904223u;
		b = static_cast<std::uint8_t>(s >> 24);
	}
	const PageFrame p = convert(f);
	for (int y = 0; y < 64; ++y) {
		for (int x = 0; x < 128; ++x) {
			const bool in = (f[static_cast<std::size_t>(y) * 16u + static_cast<std::size_t>(x / 8)] >>
					 (7 - x % 8)) & 1u;
			const bool out = (p.bytes[at(y / 8, x)] >> (y % 8)) & 1u;
			REQUIRE(in == out);
		}
	}
}
