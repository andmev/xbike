/*
 * Test only: a deferred display device whose init function fails the first
 * xbike_flaky_fail_inits times (like an SSD1306 that NAKs while it powers up or while its wire is
 * loose), then succeeds. The display API calls only count; they never fail.
 */
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/display.h>

#include <errno.h>

#define DT_DRV_COMPAT xbike_test_flaky_display

int xbike_flaky_fail_inits;
int xbike_flaky_init_calls;
int xbike_flaky_writes;
static enum display_pixel_format g_pf = PIXEL_FORMAT_MONO10;

static int flaky_init(const struct device *dev)
{
	ARG_UNUSED(dev);
	++xbike_flaky_init_calls;
	if (xbike_flaky_fail_inits > 0) {
		--xbike_flaky_fail_inits;
		return -EIO;
	}
	return 0;
}

static int flaky_write(const struct device *dev, const uint16_t x, const uint16_t y,
		       const struct display_buffer_descriptor *desc, const void *buf)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(x);
	ARG_UNUSED(y);
	ARG_UNUSED(desc);
	ARG_UNUSED(buf);
	++xbike_flaky_writes;
	return 0;
}

static int flaky_ok(const struct device *dev)
{
	ARG_UNUSED(dev);
	return 0;
}

static int flaky_contrast(const struct device *dev, const uint8_t contrast)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(contrast);
	return 0;
}

static void flaky_caps(const struct device *dev, struct display_capabilities *caps)
{
	ARG_UNUSED(dev);
	*caps = (struct display_capabilities){0};
	caps->x_resolution = DT_INST_PROP(0, width);
	caps->y_resolution = DT_INST_PROP(0, height);
	caps->supported_pixel_formats = PIXEL_FORMAT_MONO01 | PIXEL_FORMAT_MONO10;
	caps->current_pixel_format = g_pf;
}

static int flaky_set_pf(const struct device *dev, const enum display_pixel_format pf)
{
	ARG_UNUSED(dev);
	g_pf = pf;
	return 0;
}

static DEVICE_API(display, flaky_api) = {
	.blanking_on = flaky_ok,
	.blanking_off = flaky_ok,
	.write = flaky_write,
	.set_contrast = flaky_contrast,
	.get_capabilities = flaky_caps,
	.set_pixel_format = flaky_set_pf,
};

DEVICE_DT_INST_DEFINE(0, flaky_init, NULL, NULL, NULL, POST_KERNEL, CONFIG_DISPLAY_INIT_PRIORITY,
		      &flaky_api);
