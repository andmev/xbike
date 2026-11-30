"""Wiring test for the xbike main board: the hardware equivalent of a unit test.

Exports the netlist of hardware/pcb/xbike-main/xbike-main.kicad_sch with kicad-cli and checks it against
the connection table in tasks/pcb.md and the pins in firmware/app/boards/xiao_ble.overlay.

Runs under pytest (`pytest hardware/pcb/tests -q`) or plain Python (`python3 -m unittest discover -s
hardware/pcb/tests`). Without kicad-cli every test is skipped, so CI without KiCad stays green. kicad-cli is
found through $KICAD_CLI, then PATH, then the default macOS install.
"""
import json
import os
import re
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
PROJECT = os.path.join(REPO, "hardware", "pcb", "xbike-main")
SCHEMATIC = os.path.join(PROJECT, "xbike-main.kicad_sch")
OVERLAY = os.path.join(REPO, "firmware", "app", "boards", "xiao_ble.overlay")
PLAN = os.path.join(REPO, "tasks", "pcb.md")
MAC_CLI = "/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli"

# Seeed XIAO nRF52840 pin map (https://wiki.seeedstudio.com/XIAO_BLE/, "Pin Map"), with the module pin
# numbers of Seeed's schematic (symbol U4): 1..7 = D0..D6, 8..14 = D7, D8, D9, D10, 3V3, GND, 5V.
XIAO = {
    "D0": ("1", "P0.02"), "D1": ("2", "P0.03"), "D2": ("3", "P0.28"), "D3": ("4", "P0.29"),
    "D4": ("5", "P0.04"), "D5": ("6", "P0.05"), "D6": ("7", "P1.11"), "D7": ("8", "P1.12"),
    "D8": ("9", "P1.13"), "D9": ("10", "P1.14"), "D10": ("11", "P1.15"),
    "3V3": ("12", None), "GND": ("13", None), "5V": ("14", None),
}

# What the XIAO pins carry (tasks/pcb.md table). None = not connected.
XIAO_USE = {
    "D0": "REED", "D1": "BTN_UP", "D2": "BTN_DOWN", "D3": None, "D4": "SDA", "D5": "SCL",
    "D6": "GRIP_O", "D7": "GRIP_E", "D8": None, "D9": None, "D10": None, "3V3": "+3V3", "GND": "GND", "5V": None,
}

# Every net, with exactly the pins it must hold (ref.pin). R1's two pins are interchangeable: see R1_NETS.
NETS = {
    "REED": {"U1.1", "C1.1"},
    "REED_IN": {"J1.1"},
    "BTN_UP": {"U1.2", "SW1.1"},
    "BTN_DOWN": {"U1.3", "SW2.1"},
    "SDA": {"U1.5", "J2.4"},
    "SCL": {"U1.6", "J2.3"},
    "GRIP_O": {"U1.7", "J3.3"},
    "GRIP_E": {"U1.8", "J3.2"},
    "+3V3": {"U1.12", "J2.2", "J3.1", "TP2.1"},
    "GND": {"U1.13", "J1.2", "C1.2", "SW1.2", "SW2.2", "J2.1", "J3.4", "J4.2", "J5.2", "TP1.1"},
    "BAT+": {"J4.1", "SW3.2"},
    "BAT+_SW": {"SW3.1", "J5.1"},
}
R1_NETS = {"REED", "REED_IN"}  # R1 sits between the reed connector and D0
UNCONNECTED = {"U1.4", "U1.9", "U1.10", "U1.11", "U1.14", "SW3.3"}

FOOTPRINTS = {
    "U1": "xbike:XIAO_nRF52840_THT",
    "J5": "xbike:XIAO_BAT_Pads",
    "J1": "Connector_JST:JST_XH_B2B-XH-A_1x02_P2.50mm_Vertical",
    "J3": "Connector_JST:JST_XH_B4B-XH-A_1x04_P2.50mm_Vertical",
    "J4": "Connector_JST:JST_PH_B2B-PH-K_1x02_P2.00mm_Vertical",
    "J2": "xbike:OLED_SSD1306_0.96in_I2C_1x04_P2.54mm",
    "SW1": "Button_Switch_THT:SW_PUSH-12mm",
    "SW2": "Button_Switch_THT:SW_PUSH-12mm",
    "SW3": "Button_Switch_THT:SW_Slide_SPDT_Angled_CK_OS102011MA1Q",
    "R1": "Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P7.62mm_Horizontal",
    "H1": "MountingHole:MountingHole_2.2mm_M2_ISO7380",
}


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def find_cli():
    for c in (os.environ.get("KICAD_CLI"), shutil.which("kicad-cli"), MAC_CLI):
        if c and os.path.isfile(c) and os.access(c, os.X_OK):
            return c
    return None


def parse_sexpr(text):
    tok = re.compile(r'\s*(?:(\()|(\))|"((?:[^"\\]|\\.)*)"|([^\s()"]+))')
    stack, pos = [[]], 0
    while True:
        m = tok.match(text, pos)
        if not m or m.end() == pos:
            break
        pos = m.end()
        if m.group(1):
            stack.append([])
        elif m.group(2):
            done = stack.pop()
            stack[-1].append(done)
        elif m.group(3) is not None:
            stack[-1].append(m.group(3).replace('\\"', '"'))
        else:
            stack[-1].append(m.group(4))
    return stack[0][0]


def children(e, key):
    return [x for x in e if isinstance(x, list) and x and x[0] == key]


def child(e, key):
    r = children(e, key)
    return r[0][1] if r and len(r[0]) > 1 else None


def overlay_pins():
    """Port pins the firmware uses, read from the devicetree overlay: role -> 'P<port>.<pin>'."""
    text = read(OVERLAY)

    def gpio(prop, node):
        block = re.search(r"%s\s*\{(.*?)\};" % re.escape(node), text, re.S).group(1)
        m = re.search(r"%s\s*=\s*<&gpio(\d)\s+(\d+)" % re.escape(prop), block)
        return "P%s.%02d" % (m.group(1), int(m.group(2)))

    pins = {
        "REED": gpio("gpios", "xbike_reed: xbike-reed"),
        "BTN_UP": gpio("up-gpios", "xbike_buttons: xbike-buttons"),
        "BTN_DOWN": gpio("down-gpios", "xbike_buttons: xbike-buttons"),
        "GRIP_O": gpio("out-gpios", "xbike_grip: xbike-grip"),
        "GRIP_E": gpio("en-gpios", "xbike_grip: xbike-grip"),
    }
    # The display uses the board's own i2c1 pinctrl; the overlay states the pins in its comment.
    m = re.search(r"SDA = (D\d+) = (P\d\.\d\d), SCL = (D\d+) = (P\d\.\d\d)", text)
    pins["SDA"], pins["SCL"] = m.group(2), m.group(4)
    return pins, {"SDA": m.group(1), "SCL": m.group(3)}


class NetlistTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cli = find_cli()
        if not cls.cli:
            raise unittest.SkipTest("kicad-cli not found (install KiCad 10 or set KICAD_CLI)")
        cls.tmp = tempfile.mkdtemp(prefix="xbike-netlist-")
        net = os.path.join(cls.tmp, "xbike-main.net")
        subprocess.run([cls.cli, "sch", "export", "netlist", "--format", "kicadsexpr", "-o", net, SCHEMATIC],
                       check=True, capture_output=True)
        tree = parse_sexpr(read(net))
        cls.nets = {}
        for n in children(children(tree, "nets")[0], "net"):
            name = child(n, "name").lstrip("/")
            cls.nets[name] = {"%s.%s" % (child(x, "ref"), child(x, "pin")) for x in children(n, "node")}
        cls.parts = {}
        for c in children(children(tree, "components")[0], "comp"):
            cls.parts[child(c, "ref")] = {"value": child(c, "value"), "footprint": child(c, "footprint") or ""}
        cls.pin_net = {p: name for name, pins in cls.nets.items() for p in pins}

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(getattr(cls, "tmp", ""), ignore_errors=True)

    def test_every_net_holds_exactly_its_pins(self):
        for name, pins in NETS.items():
            self.assertIn(name, self.nets, "net %s missing" % name)
            got = {p for p in self.nets[name] if not p.startswith("R1.")}
            self.assertEqual(got, pins, "net %s" % name)

    def test_r1_sits_between_the_reed_connector_and_d0(self):
        self.assertEqual({self.pin_net["R1.1"], self.pin_net["R1.2"]}, R1_NETS)
        self.assertEqual(self.parts["R1"]["value"], "1k")
        self.assertEqual(self.parts["C1"]["value"], "100n DNP")

    def test_no_other_nets(self):
        named = {n for n in self.nets if not n.startswith("unconnected-")}
        self.assertEqual(named, set(NETS))

    def test_xiao_pins_carry_only_what_the_plan_says(self):
        for d, (num, _port) in XIAO.items():
            pin = "U1." + num
            want = XIAO_USE[d]
            net = self.pin_net[pin]
            if want is None:
                self.assertTrue(net.startswith("unconnected-"), "%s (%s) must be unconnected, is on %s" % (d, pin, net))
                self.assertEqual(self.nets[net], {pin})
            else:
                self.assertEqual(net, want, "%s (%s)" % (d, pin))

    def test_unconnected_pins(self):
        for pin in UNCONNECTED:
            self.assertTrue(self.pin_net[pin].startswith("unconnected-"), pin)

    def test_pins_match_the_firmware_overlay(self):
        ports, i2c = overlay_pins()
        self.assertEqual(i2c, {"SDA": "D4", "SCL": "D5"})
        for d, use in XIAO_USE.items():
            if use in ports:
                self.assertEqual(XIAO[d][1], ports[use], "%s = %s in the schematic, overlay has %s" % (use, d, ports[use]))
        # D3 = P0.29 is reserved and configured nowhere in the overlay.
        self.assertNotRegex(read(OVERLAY), r"<&gpio0\s+29\b")

    def test_pins_match_the_plan_table(self):
        plan = read(PLAN)
        for d, port in re.findall(r"\b(D\d+) \((P\d\.\d\d)\)", plan):
            self.assertEqual(XIAO[d][1], port, "tasks/pcb.md: %s (%s)" % (d, port))
        self.assertRegex(plan, r"SDA to D4")
        self.assertRegex(plan, r"SCL to D5")
        self.assertRegex(plan, r"O to D6 \(P1\.11\), E to D7 \(P1\.12\)")
        self.assertRegex(plan, r"R1 1 kΩ to D0")

    def test_every_part_has_a_footprint(self):
        for ref, part in self.parts.items():
            self.assertTrue(part["footprint"], "%s has no footprint" % ref)
        for ref, fp in FOOTPRINTS.items():
            self.assertEqual(self.parts[ref]["footprint"], fp, ref)

    def test_footprints_exist(self):
        share = os.path.join(os.path.dirname(os.path.dirname(self.cli)), "SharedSupport", "footprints")
        for ref, part in self.parts.items():
            lib, name = part["footprint"].split(":")
            if lib == "xbike":
                path = os.path.join(PROJECT, "xbike.pretty", name + ".kicad_mod")
            elif os.path.isdir(share):
                path = os.path.join(share, lib + ".pretty", name + ".kicad_mod")
            else:
                continue  # library location unknown outside the macOS bundle
            self.assertTrue(os.path.isfile(path), "%s: %s" % (ref, part["footprint"]))

    def test_xiao_footprint_pads_match_the_symbol(self):
        fp = parse_sexpr(read(os.path.join(PROJECT, "xbike.pretty", "XIAO_nRF52840_THT.kicad_mod")))
        pads = {p[1]: (float(children(p, "at")[0][1]), float(children(p, "at")[0][2])) for p in children(fp, "pad")}
        self.assertEqual(set(pads), {str(i) for i in range(1, 15)})
        for i in range(7):  # D0..D6 down the left row, D7..5V up the right row, 2.54 mm pitch, rows 15.24 mm apart
            self.assertEqual(pads[str(i + 1)], (-7.62, round(-7.62 + 2.54 * i, 2)))
            self.assertEqual(pads[str(i + 8)], (7.62, round(7.62 - 2.54 * i, 2)))

    def test_erc_is_clean(self):
        out = os.path.join(self.tmp, "erc.json")
        subprocess.run([self.cli, "sch", "erc", "--severity-all", "--format", "json", "-o", out, SCHEMATIC],
                       check=False, capture_output=True)
        report = json.loads(read(out))
        violations = [v["description"] for s in report["sheets"] for v in s["violations"]]
        self.assertEqual(violations, [])


if __name__ == "__main__":
    unittest.main()
