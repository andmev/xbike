// The batdemo fake battery drop: battery_test_ramp.h (power_nrf.cpp, "batdemo" build variant).
#include "battery_test_ramp.h"

#include <cstdint>

#include "third_party/doctest.h"

using namespace xbike::app;

TEST_CASE("battery test ramp: a ramp of 0 changes nothing")
{
	CHECK(ramped_battery_mv(4100, 0, 0) == 4100);
	CHECK(ramped_battery_mv(4100, 0, 3600000) == 4100);
}

TEST_CASE("battery test ramp: no drop at boot, then ramp times minutes")
{
	CHECK(ramped_battery_mv(4100, 100, 0) == 4100);
	CHECK(ramped_battery_mv(4100, 100, 60000) == 4000);
	CHECK(ramped_battery_mv(4100, 100, 30000) == 4050);
}

TEST_CASE("battery test ramp: a full cell at 3900 mV reports 3300 after 6 minutes")
{
	CHECK(ramped_battery_mv(3900, 100, 6U * 60000U) == 3300);
}

TEST_CASE("battery test ramp: saturates at 0 and never wraps")
{
	CHECK(ramped_battery_mv(3900, 100, 39U * 60000U) == 0);
	CHECK(ramped_battery_mv(3900, 100, 100U * 60000U) == 0);
	CHECK(ramped_battery_mv(0, 100, 60000) == 0);
	CHECK(ramped_battery_mv(65535, 1000, UINT64_C(1) << 40) == 0);
}
