"""Layout test for the xbike main board (hardware/pcb/xbike-main/xbike-main.kicad_pcb).

Checks the board against the schematic and against the design decisions in hardware/pcb/README.md: DRC clean,
the same nets as the schematic, the outline target, every part on the board, the XIAO's USB-C at the board
edge and its antenna keep-out free of copper, the battery connector's "+", the buttons' order, the track
rules. Geometry comes from hardware/pcb/tools/board_facts.py, which runs under the Python that ships with
KiCad (it needs `pcbnew`); kicad-cli runs DRC. Without KiCad every test is skipped.

    python3 -m unittest discover -s hardware/pcb/tests -v
"""
import json
import math
import os
import shutil
import subprocess
import tempfile
import unittest

from test_netlist import PROJECT, SCHEMATIC, children, child, find_cli, parse_sexpr, read

HERE = os.path.dirname(os.path.abspath(__file__))
PCB = os.path.join(PROJECT, "xbike-main.kicad_pcb")
FACTS = os.path.join(HERE, "..", "tools", "board_facts.py")
MAC_PY = "/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3.9"

TARGET_W, TARGET_H = 30.0, 50.0       # README, "Board": at most 30 x 50 mm
POWER_NETS = {"+3V3", "/BAT+", "/BAT+_SW"}
# DRC warnings that are accepted (README, "DRC"): the bottom connectors' library silkscreen reaches the board
# edge because their bodies end flush with it.
ACCEPTED_WARNINGS = {("silk_edge_clearance", "J1"), ("silk_edge_clearance", "J3")}
# Parts that stick out of the outline on purpose, and by how much at most (mm).
OVERHANG = {"U1": 1.25, "SW3": 4.1}
TOL = 0.1


def find_kicad_python():
    for c in (os.environ.get("KICAD_PYTHON"), MAC_PY):
        if c and os.path.isfile(c) and os.access(c, os.X_OK):
            return c
    return None


def inside(box, outer, tol=TOL):
    return (box[0] >= outer[0] - tol and box[1] >= outer[1] - tol and box[2] <= outer[2] + tol
            and box[3] <= outer[3] + tol)


class BoardTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cli, py = find_cli(), find_kicad_python()
        if not cls.cli or not py:
            raise unittest.SkipTest("KiCad 10 (kicad-cli and its Python with pcbnew) not found")
        res = subprocess.run([py, FACTS, PCB], capture_output=True, text=True, check=True)
        cls.f = json.loads(res.stdout)
        o = cls.f["outline"]
        cls.ox, cls.oy = o[0] + 0.025, o[1] + 0.025      # the outline's line width is 0.05 mm
        cls.outline = [o[0] + 0.025, o[1] + 0.025, o[2] - 0.025, o[3] - 0.025]
        cls.fp = cls.f["footprints"]
        cls.tmp = tempfile.mkdtemp(prefix="xbike-board-")

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(getattr(cls, "tmp", ""), ignore_errors=True)

    def pad(self, ref, num):
        return [p for p in self.fp[ref]["pads"] if p["num"] == num][0]

    def local(self, xy):
        return (xy[0] - self.ox, xy[1] - self.oy)

    # ------------------------------------------------------------------------------------------- DRC
    def test_drc_is_clean_and_matches_the_schematic(self):
        out = os.path.join(self.tmp, "drc.json")
        subprocess.run([self.cli, "pcb", "drc", "--schematic-parity", "--severity-all", "--format", "json", "-o", out,
                        PCB], check=False, capture_output=True)
        r = json.loads(read(out))
        errors = [v["description"] for v in r["violations"] if v["severity"] == "error"]
        self.assertEqual(errors, [])
        self.assertEqual(r["unconnected_items"], [])
        self.assertEqual(r["schematic_parity"], [])
        for v in r["violations"]:
            refs = {i["description"].split(" of ")[-1].split(" ")[0] for i in v["items"] if " of " in i["description"]}
            self.assertTrue(refs and all((v["type"], ref) in ACCEPTED_WARNINGS for ref in refs),
                            "unexpected DRC warning: %s %s" % (v["type"], [i["description"] for i in v["items"]]))

    # ---------------------------------------------------------------------------------- nets and parts
    def test_board_nets_equal_the_schematic(self):
        net = os.path.join(self.tmp, "x.net")
        subprocess.run([self.cli, "sch", "export", "netlist", "--format", "kicadsexpr", "-o", net, SCHEMATIC],
                       check=True, capture_output=True)
        tree = parse_sexpr(read(net))
        sch = {}
        for n in children(children(tree, "nets")[0], "net"):
            for x in children(n, "node"):
                sch[(child(x, "ref"), child(x, "pin"))] = child(n, "name")
        refs = {child(c, "ref") for c in children(children(tree, "components")[0], "comp")}
        self.assertEqual(set(self.fp), refs)
        board = {}
        for ref, fp in self.fp.items():
            for p in fp["pads"]:
                if p["num"]:
                    board.setdefault((ref, p["num"]), set()).add(p["net"])
        for key, name in sch.items():
            self.assertEqual(board.get(key), {name}, "%s.%s" % key)
        for key, nets in board.items():
            self.assertIn(key, sch, "pad %s.%s is not in the schematic" % key)

    def test_footprints_match_the_schematic(self):
        self.assertEqual(self.fp["U1"]["fpid"], "xbike:XIAO_nRF52840_THT")
        self.assertEqual(self.fp["J2"]["fpid"], "xbike:OLED_SSD1306_0.96in_I2C_1x04_P2.54mm")

    # ----------------------------------------------------------------------------------- outline
    def test_outline_is_within_the_target(self):
        o = self.outline
        w, h = o[2] - o[0], o[3] - o[1]
        self.assertLessEqual(w, TARGET_W + 0.01)
        self.assertLessEqual(h, TARGET_H + 0.01)
        # it still holds the display module (27.3 x 27.8) and the two 12 mm buttons side by side
        self.assertGreaterEqual(w, 27.3)
        self.assertEqual(self.f["copper_layers"], 2)
        self.assertAlmostEqual(self.f["thickness"], 1.6)

    def test_every_footprint_is_inside_the_outline(self):
        o = self.outline
        for ref, fp in self.fp.items():
            for p in fp["pads"]:
                x, y = p["pos"]
                hw, hh = p["size"][0] / 2, p["size"][1] / 2
                self.assertTrue(inside([x - hw, y - hh, x + hw, y + hh], o, 0), "%s pad %s" % (ref, p["num"]))
            body = fp["fab"] or fp["courtyard"]
            if not body:
                continue
            allow = OVERHANG.get(ref, 0) + TOL
            self.assertTrue(inside(body, o, allow), "%s body %s outside %s" % (ref, body, o))

    def test_overhangs_are_only_the_usb_c_and_the_switch_lever(self):
        o = self.outline
        self.assertLess(self.fp["U1"]["fab"][0], o[0] - 1.0)        # USB-C out of the left edge
        self.assertGreater(self.fp["SW3"]["fab"][2], o[2] + 3.5)     # lever out of the right edge

    # ------------------------------------------------------------------------------------------ XIAO
    def xiao_rects(self):
        u = self.fp["U1"]
        xs = [p["pos"][0] for p in u["pads"]]
        ys = [p["pos"][1] for p in u["pads"]]
        module = [r for r in u["fab_rects"] if r[0] <= min(xs) and r[2] >= max(xs) and r[1] <= min(ys) and r[3] >= max(ys)]
        self.assertEqual(len(module), 1)
        others = [r for r in u["fab_rects"] if r != module[0]]
        usb = [r for r in others if r[0] < module[0][0] - 0.5]
        ant = [r for r in others if r not in usb]
        self.assertEqual((len(usb), len(ant)), (1, 1))
        return module[0], usb[0], ant[0]

    def test_xiao_is_on_the_back_and_display_on_the_front(self):
        self.assertEqual(self.fp["U1"]["side"], "back")
        self.assertEqual(self.fp["J2"]["side"], "front")
        for ref in ("J1", "J3", "J4", "SW3", "R1", "C1", "J5"):
            self.assertEqual(self.fp[ref]["side"], "back", ref)
        for ref in ("SW1", "SW2"):
            self.assertEqual(self.fp[ref]["side"], "front", ref)

    def test_xiao_usb_c_end_is_at_the_board_edge(self):
        module, usb, _ant = self.xiao_rects()
        self.assertAlmostEqual(module[0], self.outline[0], delta=0.1)          # module end flush with the edge
        self.assertAlmostEqual(self.outline[0] - usb[0], 1.2, delta=0.1)       # USB-C sticks out 1.2 mm

    def test_antenna_keep_out_has_no_copper(self):
        ko = [k for k in self.f["keepouts"] if k["owner"] == "U1"]
        self.assertEqual(len(ko), 1)
        k = ko[0]
        self.assertEqual(set(k["layers"]), {"F.Cu", "B.Cu"})
        self.assertEqual(k["copper_inside"], {"zone_area": 0.0, "tracks": 0, "vias": 0, "pads": 0})
        _module, _usb, ant = self.xiao_rects()
        self.assertTrue(inside(ant, k["bbox"], 0.05), "antenna %s not inside keep-out %s" % (ant, k["bbox"]))
        # the keep-out reaches past the module's antenna end
        module = self.xiao_rects()[0]
        self.assertGreaterEqual(k["bbox"][2], module[2] - 0.05)

    # ----------------------------------------------------------------------------- buttons, display
    def test_buttons_plus_right_minus_left_below_the_display(self):
        sw1 = [p["pos"] for p in self.fp["SW1"]["pads"]]
        sw2 = [p["pos"] for p in self.fp["SW2"]["pads"]]
        self.assertGreater(min(x for x, _ in sw1), max(x for x, _ in sw2))        # SW1 "+" right of SW2 "-"
        self.assertEqual({p["net"] for p in self.fp["SW1"]["pads"] if p["num"] == "1"}, {"/BTN_UP"})
        self.assertEqual({p["net"] for p in self.fp["SW2"]["pads"] if p["num"] == "1"}, {"/BTN_DOWN"})
        disp = self.fp["J2"]["fab"]
        for ref in ("SW1", "SW2"):
            body = self.fp[ref]["fab"]
            self.assertGreater(body[1], disp[3], "%s overlaps the display module" % ref)
        mid = (self.fp["SW1"]["pos"][0] + self.fp["SW2"]["pos"][0]) / 2
        self.assertAlmostEqual(mid, (disp[0] + disp[2]) / 2, delta=0.2)
        signs = {t["text"]: t for t in self.f["texts"] if t["layer"] == "F.Silkscreen" and t["text"] in "+-"}
        self.assertIn("+", signs)
        self.assertIn("-", signs)

    def test_j4_has_a_plus_at_pin_1(self):
        p1 = self.pad("J4", "1")
        self.assertEqual(p1["net"], "/BAT+")
        plus = [t for t in self.f["texts"] if t["text"] == "+" and t["owner"] in (None, "J4")
                and math.dist(t["pos"], p1["pos"]) <= 3.6]
        self.assertTrue(plus, "no '+' silkscreen near J4 pin 1")

    def test_connector_labels(self):
        texts = {t["text"] for t in self.f["texts"]}
        for want in ("REED", "GRIP", "BATT", "E", "O"):
            self.assertIn(want, texts)

    def test_cable_connectors_face_the_bottom_edge(self):
        for ref in ("J1", "J3"):
            self.assertAlmostEqual(self.fp[ref]["fab"][3], self.outline[3], delta=0.1, msg=ref)

    # ------------------------------------------------------------------------------------- routing
    def test_track_widths_and_vias(self):
        for t in self.f["tracks"]:
            want = 0.5 if t["net"] in POWER_NETS else 0.25
            self.assertGreaterEqual(t["width"], want - 1e-6, t)
        for v in self.f["vias"]:
            self.assertEqual((v["size"], v["drill"]), (0.6, 0.3), v)
        pro = json.loads(read(os.path.join(PROJECT, "xbike-main.kicad_pro")))
        rules = pro["board"]["design_settings"]["rules"]
        self.assertEqual(rules["min_clearance"], 0.2)
        self.assertEqual(rules["min_track_width"], 0.25)
        self.assertEqual(rules["min_via_diameter"], 0.6)
        self.assertEqual(rules["min_through_hole_diameter"], 0.3)

    def test_no_acute_angles(self):
        ends = {}
        for t in self.f["tracks"]:
            a, b = tuple(t["a"]), tuple(t["b"])
            if a == b:
                continue
            for p, q in ((a, b), (b, a)):
                ends.setdefault((t["layer"], t["net"], p), []).append((q[0] - p[0], q[1] - p[1]))
        for key, dirs in ends.items():
            for i in range(len(dirs)):
                for j in range(i + 1, len(dirs)):
                    u, v = dirs[i], dirs[j]
                    cos = (u[0] * v[0] + u[1] * v[1]) / (math.hypot(*u) * math.hypot(*v))
                    self.assertLessEqual(cos, 1e-6, "acute angle at %s %s" % (key[1], self.local(key[2])))

    def test_ground_pours_on_both_layers(self):
        layers = {z["layer"] for z in self.f["zones"] if z["net"] == "GND" and z["filled"] and z["fill_area"] > 100}
        self.assertEqual(layers, {"F.Cu", "B.Cu"})
        self.assertGreaterEqual(len([v for v in self.f["vias"] if v["net"] == "GND"]), 20)


if __name__ == "__main__":
    unittest.main()
