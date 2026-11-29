// The 1200 bps touch recogniser: usb/touch_logic.h.
#include "third_party/doctest.h"
#include "usb/touch_logic.h"

using xbike::app::usb::TouchDetector;

TEST_CASE("usb touch: 1200 baud with DTR up, then DTR down, fires once")
{
	TouchDetector d;
	CHECK_FALSE(d.step(115200, true));
	CHECK_FALSE(d.step(1200, true));
	CHECK_FALSE(d.step(1200, true));
	CHECK(d.step(1200, false));
	CHECK_FALSE(d.step(1200, false));  // once only
}

TEST_CASE("usb touch: an ordinary terminal never fires")
{
	TouchDetector d;
	CHECK_FALSE(d.step(115200, false));
	CHECK_FALSE(d.step(115200, true));
	CHECK_FALSE(d.step(115200, false));  // closed at 115200
	CHECK_FALSE(d.step(9600, true));
	CHECK_FALSE(d.step(9600, false));
}

TEST_CASE("usb touch: 1200 baud without DTR having been seen up does not fire")
{
	TouchDetector d;
	CHECK_FALSE(d.step(1200, false));
	CHECK_FALSE(d.step(1200, false));
}

TEST_CASE("usb touch: changing the baud rate between raise and drop disarms")
{
	TouchDetector d;
	CHECK_FALSE(d.step(1200, true));
	CHECK_FALSE(d.step(115200, true));
	CHECK_FALSE(d.step(1200, false));
}

TEST_CASE("usb touch: can fire again after a second touch")
{
	TouchDetector d;
	d.step(1200, true);
	CHECK(d.step(1200, false));
	d.step(1200, true);
	CHECK(d.step(1200, false));
}
