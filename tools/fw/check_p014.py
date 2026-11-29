#!/usr/bin/env python3
"""Static check E1 (docs/firmware-architecture.md 5.6, 7.5): P0.14 is only ever an output LOW.

On the XIAO nRF52840, P0.14 returns the battery divider (VBAT - 1M - P0.31/AIN7 - 510k - P0.14) to
ground. Driven HIGH, or left floating, it lets the full battery voltage reach AIN7, above the pin's
rating. The firmware holds it LOW with a devicetree gpio-hog plus an EARLY init; this script fails
on anything else that could configure the pin:

  sources   firmware/app/src/**/*.{c,cpp,h,hpp} and firmware/app/{boards,tests}/**/*.overlay
  --dts     generated devicetrees (firmware/out/*.dts, i.e. build/.../zephyr/zephyr.dts)

Rules (each finding names the rule):
  DT-PSEL   no pinctrl routes a peripheral to P0.14 (NRF_PSEL(x, 0, 14) / psels value 0x0e)
  DT-REF    no node references the pin (<&gpio0 14 ...>): a driver would own it (power-gpios!)
  DT-HOG    every gpio0 hog on pin 14 is output-low and active-high; the board overlay and every
            generated xiao_ble devicetree have exactly one such hog
  DT-PWM0   generated xiao_ble devicetree: pwm0 disabled (P0.17 is the charge status input)
  C-OP      a C/C++ statement naming P0.14 (p014 / P0_14 / NRF_GPIO_PIN_MAP(0, 14)) may only
            configure it with GPIO_OUTPUT_LOW or nrf_gpio_pin_clear / nrf_gpio_cfg_output
  C-LIT     no Zephyr GPIO call with a literal pin 14; no direct NRF_P0 register or port writes
  C-RAW     raw nrfx pin (re)configuration calls must name a constant pin that is not P0.14

Stdlib only, Python 3.9+. Exit status 1 when anything is found.
"""
import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
APP = ROOT / "firmware" / "app"
BOARD_OVERLAY = APP / "boards" / "xiao_ble.overlay"

P0_14 = 14

# ---- shared helpers --------------------------------------------------------------------------


def strip_comments_and_strings(text):
    """Blank out comments and string/char literals, keeping every newline (line numbers)."""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        two = text[i:i + 2]
        if two == "//":
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif two == "/*":
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", text[i:j]))
            i = j
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            j = min(j + 1, n)
            out.append(c + " " * max(0, j - i - 2) + (c if j - i >= 2 else ""))
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def line_of(text, pos):
    return text.count("\n", 0, pos) + 1


def to_int(token):
    token = token.strip().rstrip("uUlL")
    try:
        return int(token, 0)
    except ValueError:
        return None


def block_end(text, open_pos):
    """Index just after the brace that closes the '{' at open_pos."""
    depth = 0
    for i in range(open_pos, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return i + 1
    return len(text)


class Finding:
    def __init__(self, path, line, rule, message):
        self.path, self.line, self.rule, self.message = path, line, rule, message

    def __str__(self):
        try:
            shown = Path(self.path).resolve().relative_to(ROOT)
        except ValueError:
            shown = self.path
        return "%s:%d: [%s] %s" % (shown, self.line, self.rule, self.message)


# ---- devicetree overlays (source) ------------------------------------------------------------

HOG_FLAG_ACTIVE_LOW = re.compile(r"GPIO_ACTIVE_LOW")


def _hog_pins(body):
    """(pin, flags-text) pairs of a hog's `gpios = <pin flags ...>` property."""
    m = re.search(r"\bgpios\s*=\s*<([^>]*)>", body)
    if not m:
        return []
    cells = re.findall(r"\([^()]*\)|[^\s()]+", m.group(1))
    return [(to_int(cells[k]), cells[k + 1]) for k in range(0, len(cells) - 1, 2)]


def _check_hog(path, text, start, body, findings):
    """Checks one hog node body; returns True if it is a valid P0.14 output-low hog."""
    valid = False
    for pin, flags in _hog_pins(body):
        if pin != P0_14:
            continue
        line = line_of(text, start)
        flag_value = to_int(flags)
        active_low = bool(HOG_FLAG_ACTIVE_LOW.search(flags)) or (
            flag_value is not None and flag_value & 0x1)
        if re.search(r"\boutput-high\s*;", body) or re.search(r"\binput\s*;", body):
            findings.append(Finding(path, line, "DT-HOG", "P0.14 hog is output-high or input"))
        elif not re.search(r"\boutput-low\s*;", body):
            findings.append(Finding(path, line, "DT-HOG", "P0.14 hog is not output-low"))
        elif active_low:
            findings.append(Finding(path, line, "DT-HOG",
                                    "P0.14 hog is GPIO_ACTIVE_LOW: output-low would drive it HIGH"))
        else:
            valid = True
    return valid


def _hogs_in(text, region_start, region_end):
    """(start, body) of every node with `gpio-hog;` directly inside a region."""
    out = []
    for m in re.finditer(r"[\w,.@-]+\s*(?::\s*[\w,.@-]+\s*)?\{", text[region_start:region_end]):
        open_pos = region_start + m.end() - 1
        end = block_end(text, open_pos)
        body = text[open_pos + 1:end - 1]
        if re.search(r"\bgpio-hog\s*;", body):
            out.append((region_start + m.start(), body))
    return out


def check_overlay(path, require_hog=False):
    raw = Path(path).read_text(encoding="utf-8")
    text = strip_comments_and_strings(raw)
    findings = []
    for m in re.finditer(r"NRF_PSEL\(\s*\w+\s*,\s*(\w+)\s*,\s*(\w+)\s*\)", text):
        if to_int(m.group(1)) == 0 and to_int(m.group(2)) == P0_14:
            findings.append(Finding(path, line_of(text, m.start()), "DT-PSEL",
                                    "pinctrl routes a peripheral to P0.14"))
    for m in re.finditer(r"&gpio0\s+(\w+)", text):
        if to_int(m.group(1)) == P0_14:
            findings.append(Finding(path, line_of(text, m.start()), "DT-REF",
                                    "node references P0.14 (a driver would own the pin); "
                                    "P0.14 may only be the gpio0 output-low hog"))
    valid = 0
    for m in re.finditer(r"&gpio0\s*\{", text):
        open_pos = m.end() - 1
        for start, body in _hogs_in(text, open_pos + 1, block_end(text, open_pos) - 1):
            valid += _check_hog(path, text, start, body, findings)
    if require_hog and valid != 1:
        findings.append(Finding(path, 1, "DT-HOG",
                                "expected exactly one output-low hog for P0.14 in &gpio0, found %d"
                                % valid))
    return findings


# ---- generated devicetree --------------------------------------------------------------------


def _node(text, pattern):
    m = re.search(pattern, text)
    if not m:
        return None, None
    open_pos = m.end() - 1
    return m.start(), text[open_pos + 1:block_end(text, open_pos) - 1]


def check_generated_dts(path):
    raw = Path(path).read_text(encoding="utf-8")
    text = strip_comments_and_strings(raw)  # same length and offsets as raw
    findings = []
    for m in re.finditer(r"\bpsels\s*=\s*<([^>]*)>", text):
        for cell in m.group(1).split():
            value = to_int(cell)
            if value is not None and value & 0x1FF == P0_14:
                findings.append(Finding(path, line_of(text, m.start()), "DT-PSEL",
                                        "pinctrl routes a peripheral to P0.14 (psel 0x%x)" % value))
    for m in re.finditer(r"&gpio0\s+(\w+)", text):
        if to_int(m.group(1)) == P0_14:
            findings.append(Finding(path, line_of(text, m.start()), "DT-REF",
                                    "node references P0.14: only the output-low hog may own it"))
    start, gpio0 = _node(text, r"\bgpio0\s*:\s*gpio@[0-9a-f]+\s*\{")
    xiao = re.search(r'compatible\s*=\s*"seeed,xiao', raw) is not None
    if gpio0 is None:
        if xiao:
            findings.append(Finding(path, 1, "DT-HOG", "gpio0 node not found"))
        return findings
    gpio0_open = text.index("{", start)
    valid = 0
    for hog_start, body in _hogs_in(text, gpio0_open + 1, block_end(text, gpio0_open) - 1):
        valid += _check_hog(path, text, hog_start, body, findings)
    if xiao and valid != 1:
        findings.append(Finding(path, line_of(text, start), "DT-HOG",
                                "expected exactly one output-low hog for P0.14, found %d" % valid))
    pwm = re.search(r"\bpwm0\s*:\s*pwm@[0-9a-f]+\s*\{", text)
    if xiao and pwm is not None:
        end = block_end(text, pwm.end() - 1)
        # Raw text keeps the string value; drop child nodes so only pwm0's own status counts.
        own = re.sub(r"(?s)\{.*\}", "", raw[pwm.end():end - 1])
        if not re.search(r'^\s*status\s*=\s*"disabled"\s*;', own, re.M):
            findings.append(Finding(path, line_of(text, pwm.start()), "DT-PWM0",
                                    "pwm0 is not disabled: it drives P0.17, the charge status input"))
    return findings


# ---- C/C++ sources ---------------------------------------------------------------------------

P014_ID = re.compile(r"(?i)\b\w*p0_?14\w*\b|\bNRF_GPIO_PIN_MAP\s*\(\s*0\s*,\s*14\s*\)")
FORBIDDEN_ON_P014 = re.compile(
    r"\b(GPIO_OUTPUT_HIGH|GPIO_OUTPUT_ACTIVE|GPIO_OUTPUT_INACTIVE|GPIO_INPUT|GPIO_DISCONNECTED|"
    r"GPIO_PULL_UP|GPIO_PULL_DOWN|GPIO_OPEN_DRAIN|GPIO_OPEN_SOURCE|"
    r"gpio_pin_set\w*|gpio_pin_toggle\w*|gpio_port_set\w*|gpio_port_toggle\w*|"
    r"gpio_pin_interrupt_configure\w*|"
    r"nrf_gpio_pin_set|nrf_gpio_pin_toggle|nrf_gpio_pin_write|nrf_gpio_pin_dir_set|"
    r"nrf_gpio_cfg_input|nrf_gpio_cfg_default|nrf_gpio_cfg_sense_input|nrf_gpio_cfg_watcher|"
    r"nrf_gpio_cfg|nrf_gpio_reconfigure|nrf_gpio_range_cfg_input)\b")
# Raw nrfx calls that set direction, output level or pull of a pin.
RAW_PIN_CALL = re.compile(
    r"\b(nrf_gpio_cfg_default|nrf_gpio_cfg_input|nrf_gpio_cfg_sense_input|nrf_gpio_cfg_watcher|"
    r"nrf_gpio_cfg_output|nrf_gpio_cfg|nrf_gpio_reconfigure|nrf_gpio_pin_dir_set|"
    r"nrf_gpio_pin_set|nrf_gpio_pin_toggle|nrf_gpio_pin_write)\s*\(")
RAW_RANGE_CALL = re.compile(r"\bnrf_gpio_range_cfg_input\s*\(")
PORT_WRITE = re.compile(
    r"\bNRF_P0\s*->\s*(OUT|OUTSET|DIR|DIRSET|DIRCLR|PIN_CNF)\b|"
    r"\bnrf_gpio_port_(out_set|out_write|dir_write|dir_set|dir_input_set|dir_output_set)\s*\(\s*NRF_P0\b")
ZEPHYR_LITERAL_PIN = re.compile(r"\bgpio_pin_(configure|set|set_raw|toggle)\s*\(([^,]*),\s*(\w+)\s*,")


def _first_arg(text, open_paren):
    depth, i = 0, open_paren
    for i in range(open_paren, len(text)):
        if text[i] == "(":
            depth += 1
        elif text[i] == ")":
            depth -= 1
            if depth == 0:
                break
        elif text[i] == "," and depth == 1:
            break
    return text[open_paren + 1:i].strip()


def _constant_pin(arg):
    """The absolute pin number of a constant pin argument, else None."""
    value = to_int(arg)
    if value is not None:
        return value
    m = re.fullmatch(r"NRF_GPIO_PIN_MAP\s*\(\s*(\w+)\s*,\s*(\w+)\s*\)", arg)
    if m and to_int(m.group(1)) is not None and to_int(m.group(2)) is not None:
        return to_int(m.group(1)) * 32 + to_int(m.group(2))
    return None


def check_c_source(path):
    text = strip_comments_and_strings(Path(path).read_text(encoding="utf-8"))
    findings = []
    # Statements: split on ; { } but keep offsets.
    for m in re.finditer(r"[^;{}]+", text):
        stmt = m.group(0)
        if not stmt.strip():
            continue
        line = line_of(text, m.start() + len(stmt) - len(stmt.lstrip()))
        if P014_ID.search(stmt):
            bad = FORBIDDEN_ON_P014.search(stmt)
            if bad:
                findings.append(Finding(path, line, "C-OP",
                                        "P0.14 used with %s: it may only be output LOW" % bad.group(1)))
            elif re.search(r"\bgpio_pin_configure\w*\s*\(", stmt) and "GPIO_OUTPUT_LOW" not in stmt:
                findings.append(Finding(path, line, "C-OP",
                                        "P0.14 configured without GPIO_OUTPUT_LOW"))
        for z in ZEPHYR_LITERAL_PIN.finditer(stmt):
            if to_int(z.group(3)) == P0_14:
                findings.append(Finding(path, line, "C-LIT",
                                        "GPIO call with literal pin 14: use the devicetree hog"))
        if PORT_WRITE.search(stmt):
            findings.append(Finding(path, line, "C-LIT", "direct NRF_P0 register/port write"))
        if RAW_RANGE_CALL.search(stmt):
            findings.append(Finding(path, line, "C-RAW",
                                    "nrf_gpio_range_cfg_input may include P0.14"))
        for r in RAW_PIN_CALL.finditer(stmt):
            arg = _first_arg(stmt, r.end() - 1)
            if P014_ID.search(arg):
                if r.group(1) != "nrf_gpio_cfg_output":
                    findings.append(Finding(path, line, "C-RAW",
                                            "%s on P0.14" % r.group(1)))
                continue
            pin = _constant_pin(arg)
            if pin is None:
                findings.append(Finding(path, line, "C-RAW",
                                        "%s(%s): pin not a constant, cannot prove it is not P0.14"
                                        % (r.group(1), arg)))
            elif pin == P0_14:
                findings.append(Finding(path, line, "C-RAW", "%s on P0.14" % r.group(1)))
    return findings


# ---- driver ----------------------------------------------------------------------------------


def source_files(app=APP):
    app = Path(app)
    c_files = sorted(p for ext in ("c", "cpp", "h", "hpp") for p in (app / "src").rglob("*." + ext))
    overlays = sorted(list((app / "boards").rglob("*.overlay")) + list((app / "tests").rglob("*.overlay")))
    return c_files, overlays


def check_sources(app=APP):
    c_files, overlays = source_files(app)
    findings = []
    for p in c_files:
        findings += check_c_source(p)
    board = Path(app) / "boards" / "xiao_ble.overlay"
    for p in overlays:
        findings += check_overlay(p, require_hog=Path(p).resolve() == board.resolve())
    if not board.exists():
        findings.append(Finding(board, 1, "DT-HOG", "board overlay missing"))
    return findings, len(c_files) + len(overlays)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--sources", action="store_true", help="scan firmware/app sources and overlays")
    ap.add_argument("--app", default=str(APP), help="application directory (default: firmware/app)")
    ap.add_argument("--dts", nargs="*", default=[], help="generated devicetree files to check")
    args = ap.parse_args(argv)
    if not args.sources and not args.dts:
        ap.error("nothing to check: pass --sources and/or --dts FILE...")
    findings, checked = [], 0
    if args.sources:
        f, n = check_sources(args.app)
        findings += f
        checked += n
    for d in args.dts:
        findings += check_generated_dts(d)
        checked += 1
    for f in findings:
        print(f, file=sys.stderr)
    if findings:
        print("check_p014: %d finding(s): P0.14 must only ever be output LOW (E1)" % len(findings),
              file=sys.stderr)
        return 1
    print("check_p014: OK (%d files: P0.14 output-low only)" % checked)
    return 0


if __name__ == "__main__":
    sys.exit(main())
