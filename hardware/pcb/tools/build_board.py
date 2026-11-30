#!/usr/bin/env python3
"""Build hardware/pcb/xbike-main/xbike-main.kicad_pcb from the schematic: placement, routing, ground pours.

Run with the Python that ships with KiCad 10 (it has the `pcbnew` module), from the repository root:

    /Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3.9 \
        hardware/pcb/tools/build_board.py

The board is a "sandwich", seen from the front (the side that faces the rider, KiCad's top layer):
  front: the display module at the top edge, the two 12x12 buttons below it ("-" left, "+" right);
  back:  the XIAO with its USB-C out of the left edge, the connectors along the bottom edge, the power
         switch on the right edge, R1, C1, the battery pads and the test pads.
All coordinates below are millimetres from the board's top-left corner, seen from the front.
Every number that comes from a part drawing is listed in hardware/pcb/README.md ("To be measured").
"""
import json
import math
import os
import re
import subprocess
import sys
import tempfile

import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.abspath(os.path.join(HERE, "..", "xbike-main"))
SCH = os.path.join(PROJECT, "xbike-main.kicad_sch")
PCB = os.path.join(PROJECT, "xbike-main.kicad_pcb")
PRO = os.path.join(PROJECT, "xbike-main.kicad_pro")
KICAD = "/Applications/KiCad/KiCad.app/Contents"
CLI = os.environ.get("KICAD_CLI", KICAD + "/MacOS/kicad-cli")
STD_FP = os.environ.get("KICAD10_FOOTPRINT_DIR", KICAD + "/SharedSupport/footprints")

X0, Y0 = 100.0, 100.0          # board origin on the KiCad sheet
W, H, R = 30.0, 49.6, 1.0      # board size and corner radius
SIG, PWR = 0.25, 0.5           # track widths

mm = pcbnew.FromMM


def P(x, y):
    return pcbnew.VECTOR2I(mm(X0 + x), mm(Y0 + y))


def local(v):
    return (round(pcbnew.ToMM(v.x) - X0, 3), round(pcbnew.ToMM(v.y) - Y0, 3))


# --------------------------------------------------------------------------------------------- netlist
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


def kids(e, key):
    return [x for x in e if isinstance(x, list) and x and x[0] == key]


def kid(e, key):
    r = kids(e, key)
    return r[0][1] if r and len(r[0]) > 1 else None


def netlist():
    tmp = tempfile.mkdtemp(prefix="xbike-build-")
    out = os.path.join(tmp, "x.net")
    subprocess.run([CLI, "sch", "export", "netlist", "--format", "kicadsexpr", "-o", out, SCH], check=True,
                   capture_output=True)
    tree = parse_sexpr(open(out, encoding="utf-8").read())
    comps = {}
    for c in kids(kids(tree, "components")[0], "comp"):
        props = {kid(p, "name"): kid(p, "value") for p in kids(c, "property")}
        fields = {}
        for f in kids(kids(c, "fields")[0], "field") if kids(c, "fields") else []:
            name = kid(f, "name")
            fields[name] = f[2] if len(f) > 2 and isinstance(f[2], str) else ""
        comps[kid(c, "ref")] = {"value": kid(c, "value"), "footprint": kid(c, "footprint"),
                                "tstamp": kid(c, "tstamps"), "dnp": "dnp" in props,
                                "exclude_from_bom": "exclude_from_bom" in props, "fields": fields}
    nets = {}
    for n in kids(kids(tree, "nets")[0], "net"):
        name = kid(n, "name")
        for x in kids(n, "node"):
            nets[(kid(x, "ref"), kid(x, "pin"))] = name
    return comps, nets


# ------------------------------------------------------------------------------------------- placement
# (ref, side, {pad: (x, y)}): the footprint is turned until these pads land exactly there.
BTN_Y = 35.6          # button centres: their courtyards start just below the lower M2 screw heads (H3, H4)
BTN_L, BTN_R = 7.72, 22.28   # "-" left, "+" right; courtyards (14.56 mm wide) side by side
J_BOTTOM = H          # bottom connector bodies end at the bottom edge
PLACEMENT = {
    # front
    "J2": ("F", {"1": (11.19, 1.5), "4": (18.81, 1.5)}),
    "SW2": ("F", {"1": [(BTN_L + 2.5, BTN_Y - 6.25), (BTN_L + 2.5, BTN_Y + 6.25)],
                  "2": [(BTN_L - 2.5, BTN_Y - 6.25), (BTN_L - 2.5, BTN_Y + 6.25)]}),
    "SW1": ("F", {"1": [(BTN_R - 2.5, BTN_Y - 6.25), (BTN_R - 2.5, BTN_Y + 6.25)],
                  "2": [(BTN_R + 2.5, BTN_Y - 6.25), (BTN_R + 2.5, BTN_Y + 6.25)]}),
    "H1": ("F", {"": (3.35, 2.0)}),
    "H2": ("F", {"": (26.65, 2.0)}),
    "H3": ("F", {"": (3.35, 25.8)}),
    "H4": ("F", {"": (26.65, 25.8)}),
    # back
    "U1": ("B", {"1": (2.88, 5.78), "7": (18.12, 5.78), "14": (2.88, 21.02)}),
    "SW3": ("B", {"1": (27.8, 9.0), "3": (27.8, 13.0)}),
    "J5": ("B", {"1": (23.65, 9.0), "2": (23.65, 11.54)}),
    "J4": ("B", {"1": (26.95, 20.2), "2": (24.95, 20.2)}),
    "R1": ("B", {}),  # set below from the net of each pin
    "C1": ("B", {"1": (6.4, 23.65), "2": (8.9, 23.65)}),
    "TP1": ("B", {"1": (22.2, 2.0)}),
    "TP2": ("B", {"1": (7.6, 2.0)}),
    # cable connectors: x here, y fitted so the body ends at the bottom edge
    "J1": ("B", {"1": (3.05, 47.0), "2": (5.55, 47.0)}),
    "J3": ("B", {"1": (19.35, 47.0), "2": (21.85, 47.0), "3": (24.35, 47.0), "4": (26.85, 47.0)}),
}
R1_REED, R1_REED_IN = (6.4, 26.2), (14.02, 26.2)
BODY_FIT = {"J1", "J3"}

# Standard 3D models that are not where the footprint says (KiCad 10 has no SW_PUSH-12mm.step; the Wuerth
# 430476085716 has the same 12.5 x 5.0 mm pin grid and body).
MODEL_OVERRIDE = {
    "SW1": "${KICAD10_3DMODEL_DIR}/Button_Switch_THT.3dshapes/SW_PUSH-12mm_Wuerth-430476085716.step",
    "SW2": "${KICAD10_3DMODEL_DIR}/Button_Switch_THT.3dshapes/SW_PUSH-12mm_Wuerth-430476085716.step",
}


def load_fp(spec):
    lib, name = spec.split(":")
    path = os.path.join(PROJECT, "xbike.pretty") if lib == "xbike" else os.path.join(STD_FP, lib + ".pretty")
    fp = pcbnew.FootprintLoad(path, name)
    if fp is None:
        sys.exit("footprint not found: " + spec)
    fp.SetFPID(pcbnew.LIB_ID(lib, name))
    return fp


def pad_map(fp):
    out = {}
    for p in fp.Pads():
        out.setdefault(p.GetNumber(), []).append(local(p.GetPosition()))
    return out


def fit(fp, side, want):
    """Turn (and flip for the back) the footprint so the wanted pads land on their positions."""
    if side == "B":
        fp.Flip(fp.GetPosition(), pcbnew.FLIP_DIRECTION_LEFT_RIGHT)
    want = {k: (v if isinstance(v, list) else [v]) for k, v in want.items()}
    for rot in (0, 90, 180, 270):
        fp.SetOrientationDegrees(rot)
        fp.SetPosition(P(0, 0))
        pm = pad_map(fp)
        k0 = next(iter(want))
        ax, ay = min(pm[k0])
        bx, by = min(want[k0])
        dx, dy = bx - ax, by - ay
        ok = True
        for k, pts in want.items():
            got = sorted((round(x + dx, 2), round(y + dy, 2)) for x, y in pm[k])
            if got != sorted((round(x, 2), round(y, 2)) for x, y in pts):
                ok = False
        if ok:
            fp.SetPosition(P(dx, dy))
            return
    sys.exit("cannot fit %s to %s" % (fp.GetReference(), want))


def courtyard(fp, layer):
    bb = None
    for g in fp.GraphicalItems():
        if g.GetLayer() == layer:
            b = g.GetBoundingBox()
            if bb is None:
                bb = [b.GetLeft(), b.GetTop(), b.GetRight(), b.GetBottom()]
            else:
                bb = [min(bb[0], b.GetLeft()), min(bb[1], b.GetTop()), max(bb[2], b.GetRight()), max(bb[3], b.GetBottom())]
    return [pcbnew.ToMM(v) for v in bb]


def body_bottom(fp):
    """Lowest point of the connector body (its F/B.Fab outline) in board coordinates."""
    ys = []
    for g in fp.GraphicalItems():
        if g.GetLayer() in (pcbnew.F_Fab, pcbnew.B_Fab) and g.GetClass() in ("PCB_SHAPE", "FP_SHAPE"):
            b = g.GetBoundingBox()
            ys.append(pcbnew.ToMM(b.GetBottom()) - Y0)
    return max(ys)


# ----------------------------------------------------------------------------------------------- board
def outline(board):
    def seg(a, b):
        s = pcbnew.PCB_SHAPE(board, pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(P(*a))
        s.SetEnd(P(*b))
        s.SetLayer(pcbnew.Edge_Cuts)
        s.SetWidth(mm(0.05))
        board.Add(s)

    def arc(c, start, angle):
        s = pcbnew.PCB_SHAPE(board, pcbnew.SHAPE_T_ARC)
        s.SetCenter(P(*c))
        s.SetStart(P(*start))
        s.SetArcAngleAndEnd(pcbnew.EDA_ANGLE(angle, pcbnew.DEGREES_T), True)
        s.SetLayer(pcbnew.Edge_Cuts)
        s.SetWidth(mm(0.05))
        board.Add(s)

    seg((R, 0), (W - R, 0))
    seg((W, R), (W, H - R))
    seg((W - R, H), (R, H))
    seg((0, H - R), (0, R))
    arc((W - R, R), (W - R, 0), 90)
    arc((W - R, H - R), (W, H - R), 90)
    arc((R, H - R), (R, H), 90)
    arc((R, R), (0, R), 90)


def outline_poly(inset=0.0, steps=8):
    pts = []
    for cx, cy, a0 in ((W - R, R, -90), (W - R, H - R, 0), (R, H - R, 90), (R, R, 180)):
        for i in range(steps + 1):
            a = math.radians(a0 + 90.0 * i / steps)
            pts.append((cx + (R - inset) * math.cos(a), cy + (R - inset) * math.sin(a)))
    return pts


def add_zone(board, net, layer, prio=0):
    z = pcbnew.ZONE(board)
    z.SetLayer(layer)
    z.SetNet(net)
    z.SetAssignedPriority(prio)
    ol = z.Outline()
    ol.NewOutline()
    for x, y in outline_poly():
        ol.Append(mm(X0 + x), mm(Y0 + y))
    z.SetLocalClearance(mm(0.3))
    z.SetMinThickness(mm(0.25))
    z.SetThermalReliefGap(mm(0.4))
    z.SetThermalReliefSpokeWidth(mm(0.5))
    z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL)
    z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
    z.SetZoneName("GND " + ("front" if layer == pcbnew.F_Cu else "back"))
    board.Add(z)
    return z


def track(board, net, layer, width, pts):
    for a, b in zip(pts, pts[1:]):
        t = pcbnew.PCB_TRACK(board)
        t.SetStart(P(*a))
        t.SetEnd(P(*b))
        t.SetWidth(mm(width))
        t.SetLayer(layer)
        t.SetNet(net)
        board.Add(t)


def via(board, net, at):
    v = pcbnew.PCB_VIA(board)
    v.SetPosition(P(*at))
    v.SetWidth(mm(0.6))
    v.SetDrill(mm(0.3))
    v.SetNet(net)
    board.Add(v)
    return v


def silk(board, txt, at, layer, size=1.0, thick=0.15, rot=0, justify=None):
    t = pcbnew.PCB_TEXT(board)
    t.SetText(txt)
    t.SetPosition(P(*at))
    t.SetLayer(layer)
    t.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size)))
    t.SetTextThickness(mm(thick))
    if rot:
        t.SetTextAngleDegrees(rot)
    if layer in (pcbnew.B_SilkS, pcbnew.B_Fab, pcbnew.B_Cu):
        t.SetMirrored(True)
    if justify == "left":
        t.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_LEFT)
    board.Add(t)


def design_rules(board):
    ds = board.GetDesignSettings()
    ds.m_MinClearance = mm(0.2)
    ds.m_TrackMinWidth = mm(0.25)
    ds.m_ViasMinSize = mm(0.6)
    ds.m_ViasMinAnnularWidth = mm(0.15)
    ds.m_MinThroughDrill = mm(0.3)
    ds.m_CopperEdgeClearance = mm(0.3)
    ds.m_HoleClearance = mm(0.25)
    ds.m_HoleToHoleMin = mm(0.5)
    ds.m_SilkClearance = mm(0.0)
    ds.m_MinSilkTextHeight = mm(0.6)
    ds.m_MinSilkTextThickness = mm(0.1)
    ns = ds.m_NetSettings
    d = ns.GetDefaultNetclass()
    d.SetClearance(mm(0.2))
    d.SetTrackWidth(mm(SIG))
    d.SetViaDiameter(mm(0.6))
    d.SetViaDrill(mm(0.3))
    pw = pcbnew.NETCLASS("Power")
    pw.SetClearance(mm(0.2))
    pw.SetTrackWidth(mm(PWR))
    pw.SetViaDiameter(mm(0.8))
    pw.SetViaDrill(mm(0.4))
    ns.SetNetclass("Power", pw)
    for n in ("+3V3", "/BAT+", "/BAT+_SW"):
        ns.SetNetclassPatternAssignment(n, "Power")
    ds.m_TrackWidthList.append(mm(SIG))
    ds.m_TrackWidthList.append(mm(PWR))
    ds.m_ViasDimensionsList.append(pcbnew.VIA_DIMENSION(mm(0.6), mm(0.3)))


# ---------------------------------------------------------------------------------------------- routing
def routes(pad):
    """(net, layer, width, points). pad(ref, num) -> (x, y) of that pad's centre."""
    F, B = pcbnew.F_Cu, pcbnew.B_Cu
    j1 = pad("J1", "1")
    j3 = {n: pad("J3", n) for n in "1234"}
    j4 = pad("J4", "1")
    sw3 = {n: pad("SW3", n) for n in "123"}
    sw1_in, sw2_in = BTN_R - 2.5, BTN_L + 2.5
    top = BTN_Y - 6.25
    lane = j3["1"][1] - 2.7                     # under the buttons, above the connector pads
    return [
        # I2C: SCL on the front, SDA on the back (they cross)
        ("SCL", F, SIG, [pad("J2", "3"), (16.27, 3.0), (15.58, 3.69), pad("U1", "6")]),
        ("SDA", B, SIG, [pad("J2", "4"), (18.81, 2.8), (18.21, 3.4), (13.78, 3.4), (13.04, 4.14), pad("U1", "5")]),
        # 3V3 (front layer): XIAO pin -> left edge -> display + test pad at the top, grip connector at the bottom
        ("+3V3", F, PWR, [pad("U1", "12"), (7.96, 19.0), (0.75, 19.0)]),
        ("+3V3", F, PWR, [pad("J2", "2"), (13.73, 3.9), (1.25, 3.9), (0.75, 4.4), (0.75, 19.0)]),
        ("+3V3", F, PWR, [(0.75, 19.0), (0.75, lane - 0.5), (1.25, lane), (j3["1"][0] - 0.65, lane),
                          (j3["1"][0], lane + 0.65), j3["1"]]),
        ("+3V3", F, PWR, [pad("TP2", "1"), (7.6, 3.9)]),
        # buttons: "-" (SW2, left) on D2 (front layer), "+" (SW1, right) on D1 (back layer); they cross
        ("BTN_DOWN", F, SIG, [pad("U1", "3"), (7.96, 7.2), (11.77, 11.01), (11.77, 22.6), (sw2_in, 24.15),
                              (sw2_in, top)]),
        ("BTN_DOWN", B, SIG, [(sw2_in, top), (sw2_in, BTN_Y + 6.25)]),   # the switch's two pin-1 legs
        ("BTN_UP", B, SIG, [(sw1_in, top), (sw1_in, BTN_Y + 6.25)]),
        ("BTN_UP", B, SIG, [pad("U1", "2"), (5.42, 7.4), (14.31, 16.29), (14.31, 22.3), (15.8, 23.8),
                            (17.9, 23.8), (sw1_in, 25.68), (sw1_in, top)]),
        # reed: J1 -> R1 (REED_IN end, right) ... R1 (REED end, left) -> C1 -> D0
        ("REED_IN", B, SIG, [j1, (j1[0], lane + 0.8), (3.55, lane), (12.0, lane), (12.5, lane - 0.5),
                             (12.5, 27.7), R1_REED_IN]),
        ("REED", B, SIG, [R1_REED, pad("C1", "1"), (5.0, 23.65), (4.15, 22.8), (4.15, 8.2), (2.88, 6.93),
                          pad("U1", "1")]),
        # grip board: E to D7 from below, O up the right of the XIAO's antenna end to D6
        ("GRIP_E", F, SIG, [j3["2"], (j3["2"][0], 27.0), (18.12, 23.27), pad("U1", "8")]),
        ("GRIP_O", F, SIG, [j3["3"], (j3["3"][0], lane + 0.6), (22.95, lane - 0.8), (22.95, 23.5), (22.35, 22.9),
                            (22.35, 6.5), (18.85, 6.5), pad("U1", "7")]),
        # battery: J4 -> SW3 (common) -> J5 (to the XIAO's BAT+ pad)
        ("BAT+", F, PWR, [j4, (j4[0], j4[1] - 1.2), (25.4, j4[1] - 2.75), (25.4, sw3["2"][1] + 0.5),
                          (25.9, sw3["2"][1]), sw3["2"]]),
        ("BAT+_SW", F, PWR, [sw3["1"], pad("J5", "1")]),
    ]


def stitch_points(board, step=2.2):
    """GND via candidates on a grid, clear of every pad, track, hole, keep-out and the screw heads."""
    obst = []   # (x0, y0, x1, y1, r): segment (or point) with a radius
    for t in board.GetTracks():
        a, b = local(t.GetStart()), local(t.GetEnd())
        obst.append((a[0], a[1], b[0], b[1], pcbnew.ToMM(t.GetWidth()) / 2))
    for fp in board.GetFootprints():
        for p in fp.Pads():
            x, y = local(p.GetPosition())
            sz = p.GetSize()
            obst.append((x, y, x, y, max(pcbnew.ToMM(sz.x), pcbnew.ToMM(sz.y)) / 2))
    holes = [local(fp.GetPosition()) for fp in board.GetFootprints() if fp.GetReference().startswith("H")]
    keep = []
    for fp in board.GetFootprints():
        for z in fp.Zones():
            bb = z.GetBoundingBox()
            keep.append((pcbnew.ToMM(bb.GetLeft()) - X0, pcbnew.ToMM(bb.GetTop()) - Y0,
                         pcbnew.ToMM(bb.GetRight()) - X0, pcbnew.ToMM(bb.GetBottom()) - Y0))

    def dseg(px, py, o):
        x0, y0, x1, y1, r = o
        dx, dy = x1 - x0, y1 - y0
        L = dx * dx + dy * dy
        t = 0 if L == 0 else max(0, min(1, ((px - x0) * dx + (py - y0) * dy) / L))
        return math.hypot(px - (x0 + t * dx), py - (y0 + t * dy)) - r

    pts = []
    y = 1.2
    while y < H - 0.8:
        x = 1.2
        while x < W - 0.8:
            ok = 0.9 <= x <= W - 0.9 and 0.9 <= y <= H - 0.9
            ok = ok and all(dseg(x, y, o) >= 0.3 + 0.25 for o in obst)
            ok = ok and all(math.hypot(x - hx, y - hy) >= 2.3 for hx, hy in holes)
            ok = ok and not any(k[0] - 0.6 <= x <= k[2] + 0.6 and k[1] - 0.6 <= y <= k[3] + 0.6 for k in keep)
            if ok:
                pts.append((round(x, 2), round(y, 2)))
            x += step
        y += step
    return pts


def build(drop_vias=()):
    comps, nets = netlist()
    board = pcbnew.NewBoard(PCB)
    design_rules(board)
    board.SetCopperLayerCount(2)
    netinfo = {}
    for name in sorted(set(nets.values())):
        ni = pcbnew.NETINFO_ITEM(board, name)
        board.Add(ni)
        netinfo[name] = ni
        netinfo[name.lstrip("/")] = ni

    r1_pin_reed = "1" if nets[("R1", "1")].lstrip("/") == "REED" else "2"
    PLACEMENT["R1"] = ("B", {r1_pin_reed: R1_REED, ("2" if r1_pin_reed == "1" else "1"): R1_REED_IN})

    fps = {}
    for ref, c in sorted(comps.items()):
        fp = load_fp(c["footprint"])
        fp.SetReference(ref)
        fp.SetValue(c["value"])
        fp.SetPath(pcbnew.KIID_PATH("/" + c["tstamp"]))
        fp.SetSheetname("Root")
        fp.SetSheetfile("xbike-main.kicad_sch")
        attrs = fp.GetAttributes()
        if c["dnp"]:
            attrs |= pcbnew.FP_DNP
        if c["exclude_from_bom"]:
            attrs |= pcbnew.FP_EXCLUDE_FROM_BOM
        else:
            attrs &= ~pcbnew.FP_EXCLUDE_FROM_BOM
        fp.SetAttributes(attrs)
        for k, v in c["fields"].items():
            if k not in ("Reference", "Value", "Footprint") and v:
                fp.SetField(k, v)
        for f in fp.GetFields():
            if f.GetName() not in ("Reference", "Value"):
                f.SetVisible(False)
        board.Add(fp)
        side, want = PLACEMENT[ref]
        fit(fp, side, want)
        if ref in BODY_FIT:
            dy = J_BOTTOM - body_bottom(fp)
            fp.Move(pcbnew.VECTOR2I(0, mm(dy)))
        if ref in MODEL_OVERRIDE:
            mdl = pcbnew.FP_3DMODEL()
            mdl.m_Filename = MODEL_OVERRIDE[ref]
            fp.Models().clear()
            fp.Add3DModel(mdl)
        for p in fp.Pads():
            key = (ref, p.GetNumber())
            if key in nets:
                p.SetNet(netinfo[nets[key]])
        fps[ref] = fp

    def pad(ref, num):
        for p in fps[ref].Pads():
            if p.GetNumber() == num:
                return local(p.GetPosition())
        raise KeyError((ref, num))

    outline(board)
    for net, layer, width, pts in routes(pad):
        track(board, netinfo[net], layer, width, pts)
    for at in stitch_points(board):
        if at not in drop_vias:
            via(board, netinfo["GND"], at)

    gnd = netinfo["GND"]
    add_zone(board, gnd, pcbnew.F_Cu)
    add_zone(board, gnd, pcbnew.B_Cu)
    labels(board, pad, fps)

    pcbnew.SaveBoard(PCB, board)   # zones are filled by `kicad-cli pcb drc --refill-zones --save-board`
    fix_project()
    return fps, pad


def labels(board, pad, fps):
    FS, BS = pcbnew.F_SilkS, pcbnew.B_SilkS
    for ref in ("H1", "H2", "H3", "H4", "TP1", "TP2", "J5", "SW3", "J1", "J3"):
        fps[ref].Reference().SetVisible(False)
    ref_at = {  # reference designators: inside the part's outline, clear of pads
        "SW1": (BTN_R, BTN_Y + 4.8, 0), "SW2": (BTN_L, BTN_Y + 4.8, 0), "U1": (10.5, 18.0, 0),
        "R1": (10.2, 26.2, 0), "C1": (11.0, 23.65, 0), "J4": (25.95, 17.05, 0),
    }
    for ref, (x, y, rot) in ref_at.items():
        t = fps[ref].Reference()
        t.SetPosition(P(x, y))
        t.SetTextAngleDegrees(rot)
        t.SetTextSize(pcbnew.VECTOR2I(mm(0.7), mm(0.7)))
        t.SetTextThickness(mm(0.12))
    # front: button signs below the buttons, connector pin names below their pins
    silk(board, "-", (BTN_L, BTN_Y - 4.9), FS, 1.5, 0.25)   # under the button (assembly)
    silk(board, "+", (BTN_R, BTN_Y - 4.9), FS, 1.5, 0.25)
    silk(board, "-", (BTN_L, 44.45), FS, 1.4, 0.25)          # below the button (visible)
    silk(board, "+", (BTN_R, 44.45), FS, 1.4, 0.25)
    yl = pad("J3", "1")[1] + 1.75
    for n, t in zip("1234", ("+", "E", "O", "-")):
        silk(board, t, (pad("J3", n)[0], yl), FS, 0.7, 0.13)
    silk(board, "REED", ((pad("J1", "1")[0] + pad("J1", "2")[0]) / 2, yl), FS, 0.7, 0.12)
    silk(board, "GRIP", (pad("J3", "1")[0] - 2.9, pad("J3", "1")[1]), FS, 0.7, 0.12, rot=90)
    # back: names above the connector bodies, battery "+", power switch, test pads, board name
    silk(board, "REED", (2.4, 42.9), BS, 0.7, 0.12)
    silk(board, "GRIP", (BTN_R, 42.9), BS, 0.7, 0.12)
    j4 = pad("J4", "1")
    silk(board, "+", (j4[0], j4[1] + 3.5), BS, 0.9, 0.16)
    silk(board, "BATT", (j4[0] - 2.4, j4[1] + 3.5), BS, 0.7, 0.12)
    silk(board, "POWER", (25.05, 6.4), BS, 0.6, 0.1, rot=90)
    silk(board, "GND", (pad("TP1", "1")[0], 3.65), BS, 0.6, 0.1)
    silk(board, "3V3", (pad("TP2", "1")[0], 3.65), BS, 0.6, 0.1)
    silk(board, "xbike main v1", (15.0, 36.0), BS, 0.9, 0.14)
    silk(board, "2026-12", (15.0, 37.6), BS, 0.7, 0.12)


DRU = """(version 1)
# JLCPCB standard 2-layer process; the board minimums are in xbike-main.kicad_pro.
(rule "3V3 and battery tracks at least 0.5 mm"
    (condition "A.NetClass == 'Power'")
    (constraint track_width (min 0.5mm)))
"""


def fix_project():
    """Keep the schematic's sheet list in the project file that SaveBoard rewrote."""
    with open(PRO.replace(".kicad_pro", ".kicad_dru"), "w", encoding="utf-8", newline="\n") as f:
        f.write(DRU)
    pro = json.load(open(PRO, encoding="utf-8"))
    pro["sheets"] = [["3b965ab2-379b-508b-8a2f-c3a04f2f2f39", "Root"]]
    pro.setdefault("meta", {})["filename"] = "xbike-main.kicad_pro"
    with open(PRO, "w", encoding="utf-8", newline="\n") as f:
        json.dump(pro, f, indent=2)
        f.write("\n")


def drc(extra=()):
    out = os.path.join(tempfile.mkdtemp(prefix="xbike-drc-"), "drc.json")
    subprocess.run([CLI, "pcb", "drc", "--refill-zones", "--save-board", "--schematic-parity", "--severity-all",
                    "--format", "json", "-o", out, PCB, *extra], check=True, capture_output=True)
    return json.load(open(out, encoding="utf-8"))


def dangling_vias(report):
    """GND stitching vias that the pours did not reach (DRC: via_dangling or unconnected)."""
    found = set()
    for v in report["violations"] + report["unconnected_items"]:
        if v["type"] in ("via_dangling", "unconnected_items"):
            for it in v["items"]:
                if it["description"].startswith("Via [GND]"):
                    found.add((round(it["pos"]["x"] - X0, 2), round(it["pos"]["y"] - Y0, 2)))
    return found


if __name__ == "__main__":
    drop = set()
    for _ in range(4):
        fps, pad = build(drop)
        new = dangling_vias(drc()) - drop
        if not new:
            break
        drop |= new
    for ref, fp in sorted(fps.items()):
        print(ref, "B" if fp.IsFlipped() else "F", sorted((p.GetNumber(), local(p.GetPosition())) for p in fp.Pads()))
    print("stitching vias dropped:", len(drop))
