#pragma once
// The "1200 bps touch" recogniser (Arduino convention), Zephyr-free so it is tested on the host.
//
// The host opens the CDC ACM port at 1200 baud with DTR raised, then drops DTR (closing the port
// does that). step() is fed the line state a few times a second and says true exactly once, on the
// poll that sees DTR low again while the baud rate is still 1200 after DTR had been seen high at
// 1200 baud. A terminal program that opens the port at another baud rate never arms it, and a port
// that was left at 1200 baud with DTR low (no raise seen) does not fire either.
#include <cstdint>

namespace xbike::app::usb {

constexpr std::uint32_t kTouchBaud = 1200;

class TouchDetector {
 public:
	bool step(std::uint32_t baud, bool dtr)
	{
		if (baud != kTouchBaud) {
			armed_ = false;
			return false;
		}
		if (dtr) {
			armed_ = true;
			return false;
		}
		const bool fire = armed_;
		armed_ = false;
		return fire;
	}

 private:
	bool armed_ = false;
};

} // namespace xbike::app::usb
