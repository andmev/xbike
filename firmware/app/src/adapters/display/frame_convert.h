#pragma once
// Core framebuffer -> SSD1306 page layout (docs/firmware-architecture.md 5.4). Zephyr-free: tested on
// the host (firmware/app/tests/host/test_frame_convert.cpp).
//
// In:  the core's frame (ui_view.h): row-major, 16 bytes per row, bit 7 (MSB) = leftmost pixel,
//      1 = lit.
// Out: what Zephyr's SSD1306 driver (drivers/display/ssd1306.c, NCS v3.4.2) takes from
//      display_write(): SCREEN_INFO_MONO_VTILED without SCREEN_INFO_MONO_MSB_FIRST, i.e. the
//      controller's own GDDRAM order: 8 pages x 128 columns, byte [page * 128 + x] holds the pixels
//      (x, 8 * page .. 8 * page + 7), bit 0 (LSB) = top row of the page. The adapter selects
//      PIXEL_FORMAT_MONO01 (0 = dark, 1 = lit), so a lit bit stays a 1: no inversion here.
#include <cstddef>
#include <cstdint>

#include <xbike/ui_view.h>

namespace xbike::app::display {

inline constexpr int kPages = kDisplayHeight / 8;
inline constexpr std::size_t kRowBytes = static_cast<std::size_t>(kDisplayWidth / 8);
static_assert(kDisplayHeight % 8 == 0, "SSD1306 pages are 8 rows high");
static_assert(static_cast<std::size_t>(kPages) * static_cast<std::size_t>(kDisplayWidth) == kFramebufferBytes);

// Same size as the core frame; a distinct type so that the two layouts cannot be mixed up.
struct PageFrame {
	std::uint8_t bytes[kFramebufferBytes];
};

// One page (8 rows) of `in` in page layout: out[x] holds the pixels (x, 8 * page .. 8 * page + 7).
inline void to_page(const Framebuffer &in, int page, std::uint8_t (&out)[kDisplayWidth])
{
	for (int x = 0; x < kDisplayWidth; ++x) {
		const std::size_t col_byte = static_cast<std::size_t>(x / 8);
		const unsigned mask = 0x80u >> (x % 8);
		unsigned v = 0;
		for (int bit = 0; bit < 8; ++bit) {
			const std::size_t row = static_cast<std::size_t>(page) * 8u + static_cast<std::size_t>(bit);
			if ((in[row * kRowBytes + col_byte] & mask) != 0u) {
				v |= 1u << bit;
			}
		}
		out[x] = static_cast<std::uint8_t>(v);
	}
}

inline void to_pages(const Framebuffer &in, PageFrame &out)
{
	for (int page = 0; page < kPages; ++page) {
		std::uint8_t row[kDisplayWidth];
		to_page(in, page, row);
		for (int x = 0; x < kDisplayWidth; ++x) {
			out.bytes[static_cast<std::size_t>(page * kDisplayWidth + x)] = row[x];
		}
	}
}

} // namespace xbike::app::display
