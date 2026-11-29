"""Tests for tools/fw/check_p014.py: P0.14 may only ever be an output LOW (E1)."""
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import check_p014 as cp  # noqa: E402

ROOT = Path(__file__).resolve().parents[3]

GOOD_HOG = """
&gpio0 {
	xbike_p014_hog: p014-low-hog {
		gpio-hog;
		gpios = <14 GPIO_ACTIVE_HIGH>;
		output-low;
		line-name = "P0.14 battery divider return, always LOW";
	};
};
"""


def rules(findings):
    return sorted(f.rule for f in findings)


def write(tmp_path, name, text):
    p = tmp_path / name
    p.write_text(text, encoding="utf-8")
    return p


# ---- the real tree ---------------------------------------------------------------------------


def test_repository_sources_pass():
    findings, checked = cp.check_sources()
    assert findings == [], "\n".join(str(f) for f in findings)
    assert checked >= 3


@pytest.mark.parametrize("dts", sorted((ROOT / "firmware" / "out").glob("*.dts")) or [None],
                         ids=lambda p: p.name if p else "no-build")
def test_generated_devicetrees_pass(dts):
    if dts is None:
        pytest.skip("no firmware build in firmware/out")
    findings = cp.check_generated_dts(dts)
    assert findings == [], "\n".join(str(f) for f in findings)


# ---- overlays --------------------------------------------------------------------------------


def test_overlay_with_good_hog_passes(tmp_path):
    assert cp.check_overlay(write(tmp_path, "a.overlay", GOOD_HOG), require_hog=True) == []


def test_board_overlay_without_hog_fails(tmp_path):
    assert rules(cp.check_overlay(write(tmp_path, "a.overlay", "/ { };\n"), require_hog=True)) == [
        "DT-HOG"]


@pytest.mark.parametrize("body", [
    "gpio-hog; gpios = <14 GPIO_ACTIVE_HIGH>; output-high;",
    "gpio-hog; gpios = <14 GPIO_ACTIVE_HIGH>; input;",
    "gpio-hog; gpios = <14 GPIO_ACTIVE_HIGH>;",
    "gpio-hog; gpios = <14 GPIO_ACTIVE_LOW>; output-low;",
    "gpio-hog; gpios = <14 1>; output-low;",
    "gpio-hog; gpios = <14 (GPIO_ACTIVE_LOW | GPIO_PULL_UP)>; output-low;",
])
def test_bad_p014_hogs_fail(tmp_path, body):
    text = "&gpio0 {\n\th: hog {\n\t\t%s\n\t};\n};\n" % body
    found = cp.check_overlay(write(tmp_path, "a.overlay", text), require_hog=True)
    assert "DT-HOG" in rules(found)


def test_hog_on_another_pin_or_port_is_not_p014(tmp_path):
    text = GOOD_HOG + """
&gpio0 { other: other-hog { gpio-hog; gpios = <13 GPIO_ACTIVE_HIGH>; output-high; }; };
&gpio1 { p114: p114-hog { gpio-hog; gpios = <14 GPIO_ACTIVE_HIGH>; output-high; }; };
"""
    assert cp.check_overlay(write(tmp_path, "a.overlay", text), require_hog=True) == []


def test_divider_power_gpios_on_p014_fails(tmp_path):
    text = GOOD_HOG + """
/ { vbatt { compatible = "voltage-divider"; io-channels = <&adc 7>;
	output-ohms = <510000>; full-ohms = <1510000>;
	power-gpios = <&gpio0 14 GPIO_ACTIVE_LOW>; }; };
"""
    assert rules(cp.check_overlay(write(tmp_path, "a.overlay", text))) == ["DT-REF"]


def test_any_reference_to_p014_fails(tmp_path):
    text = GOOD_HOG + "/ { zephyr,user { x-gpios = <&gpio0 0xe 0>; }; };\n"
    assert rules(cp.check_overlay(write(tmp_path, "a.overlay", text))) == ["DT-REF"]


def test_pinctrl_on_p014_fails(tmp_path):
    text = GOOD_HOG + "&pinctrl { g { group1 { psels = <NRF_PSEL(PWM_OUT0, 0, 14)>; }; }; };\n"
    assert rules(cp.check_overlay(write(tmp_path, "a.overlay", text))) == ["DT-PSEL"]


def test_comments_and_strings_are_ignored(tmp_path):
    text = GOOD_HOG + """
/* power-gpios = <&gpio0 14 GPIO_ACTIVE_LOW>; NRF_PSEL(PWM_OUT0, 0, 14) */
// <&gpio0 14 0>
/ { n { label = "&gpio0 14"; }; };
"""
    assert cp.check_overlay(write(tmp_path, "a.overlay", text), require_hog=True) == []


# ---- C/C++ sources ---------------------------------------------------------------------------


def check_c(tmp_path, code):
    return rules(cp.check_c_source(write(tmp_path, "x.cpp", code)))


@pytest.mark.parametrize("code", [
    "void f() { gpio_pin_configure(g_p014_port, kP014Pin, GPIO_OUTPUT_LOW); }",
    "int f() { nrf_gpio_pin_clear(kP014); nrf_gpio_cfg_output(kP014); return 0; }",
    "static_assert(DT_PROP(XBIKE_P014_HOG, output_low), \"x\");",
    "void f() { for (pin = 0; pin < 48; ++pin) { nrf_gpio_cfg_sense_set(pin, NRF_GPIO_PIN_NOSENSE);"
    " nrf_gpio_pin_latch_clear(pin); } }",
    "void f() { nrf_gpio_cfg_input(NRF_GPIO_PIN_MAP(1, 3), NRF_GPIO_PIN_PULLUP); }",
    "void f() { gpio_pin_configure(dev, 13, GPIO_INPUT); }",
    "// gpio_pin_set(g_p014_port, kP014Pin, 1); GPIO_OUTPUT_HIGH on P0.14\nvoid f();",
])
def test_allowed_c(tmp_path, code):
    assert check_c(tmp_path, code) == []


@pytest.mark.parametrize("code,rule", [
    ("void f() { gpio_pin_configure(g_p014_port, kP014Pin, GPIO_OUTPUT_HIGH); }", "C-OP"),
    ("void f() { gpio_pin_configure(g_p014_port, kP014Pin, GPIO_INPUT); }", "C-OP"),
    ("void f() { gpio_pin_configure(g_p014_port, kP014Pin, GPIO_DISCONNECTED); }", "C-OP"),
    ("void f() { gpio_pin_configure(g_p014_port, kP014Pin, GPIO_OUTPUT); }", "C-OP"),
    ("void f() { gpio_pin_set(g_p014_port, kP014Pin, 1); }", "C-OP"),
    ("void f() { gpio_pin_toggle(g_p014_port, kP014Pin); }", "C-OP"),
    ("void f() { gpio_pin_configure(dev, 14, GPIO_OUTPUT_LOW); }", "C-LIT"),
    ("void f() { NRF_P0->OUTSET = 1u << 14; }", "C-LIT"),
    ("void f() { nrf_gpio_port_dir_input_set(NRF_P0, mask); }", "C-LIT"),
    ("void f() { for (p = 0; p < 32; ++p) nrf_gpio_cfg_default(p); }", "C-RAW"),
    ("void f() { nrf_gpio_range_cfg_input(0, 31, NRF_GPIO_PIN_NOPULL); }", "C-RAW"),
    ("void f() { nrf_gpio_cfg_input(14, NRF_GPIO_PIN_NOPULL); }", "C-RAW"),
    ("void f(uint32_t pin) { nrf_gpio_cfg_output(pin); }", "C-RAW"),
])
def test_forbidden_c(tmp_path, code, rule):
    assert rule in check_c(tmp_path, code)


def test_pin_map_0_14_is_recognised_as_p014(tmp_path):
    found = check_c(tmp_path, "void f() { nrf_gpio_pin_set(NRF_GPIO_PIN_MAP(0, 14)); }")
    assert "C-OP" in found and "C-RAW" in found


# ---- generated devicetree --------------------------------------------------------------------

DTS = """/dts-v1/;
/ {
	compatible = "seeed,xiao-ble";
	soc {
		gpio0: gpio@50000000 {
			compatible = "nordic,nrf-gpio";
			xbike_p014_hog: p014-low-hog {
				gpio-hog;
				gpios = < 0xe 0x0 >;
				output-low;
				line-name = "P0.14 battery divider return, always LOW";
			};
		};
		pwm0: pwm@4001c000 {
			compatible = "nordic,nrf-pwm";
			status = "disabled"; /* in xbike/app/boards/xiao_ble.overlay:103 */
		};
	};
	pinctrl {
		pwm0_default: pwm0_default { group1 { psels = < 0xb000011 >; }; };
	};
	leds { led0: led_0 { gpios = < &gpio0 0x1a 0x1 >; }; };
	zephyr,user { xbike-charge-gpios = < &gpio0 0x11 0x11 >; };
};
"""


def check_dts(tmp_path, text):
    return rules(cp.check_generated_dts(write(tmp_path, "zephyr.dts", text)))


def test_generated_good(tmp_path):
    assert check_dts(tmp_path, DTS) == []


@pytest.mark.parametrize("old,new,rule", [
    ("output-low;", "output-high;", "DT-HOG"),
    ("< 0xe 0x0 >", "< 0xe 0x1 >", "DT-HOG"),
    ("< 0xe 0x0 >", "< 0xd 0x0 >", "DT-HOG"),
    ('status = "disabled"; /* in', 'status = "okay"; /* in', "DT-PWM0"),
    ("< 0xb000011 >", "< 0xb00000e >", "DT-PSEL"),
    ("< &gpio0 0x11 0x11 >", "< &gpio0 0xe 0x11 >", "DT-REF"),
    ("< &gpio0 0x1a 0x1 >", "< &gpio0 0x1a 0x1 &gpio0 0xe 0x1 >", "DT-REF"),
])
def test_generated_bad(tmp_path, old, new, rule):
    assert old in DTS
    assert rule in check_dts(tmp_path, DTS.replace(old, new))


def test_generated_without_pwm0_status_fails(tmp_path):
    assert "DT-PWM0" in check_dts(tmp_path, DTS.replace('status = "disabled"; /* in', "/* in"))


def test_non_xiao_devicetree_needs_no_hog(tmp_path):
    text = DTS.replace('"seeed,xiao-ble"', '"zephyr,native-sim"').replace("gpio-hog;", "")
    assert check_dts(tmp_path, text) == []


# ---- command line ----------------------------------------------------------------------------


def test_main_exit_codes(tmp_path, capsys):
    good = write(tmp_path, "good.dts", DTS)
    bad = write(tmp_path, "bad.dts", DTS.replace("output-low;", "output-high;"))
    assert cp.main(["--dts", str(good)]) == 0
    assert cp.main(["--dts", str(good), str(bad)]) == 1
    assert "DT-HOG" in capsys.readouterr().err
    assert cp.main(["--sources"]) == 0
    with pytest.raises(SystemExit):
        cp.main([])
