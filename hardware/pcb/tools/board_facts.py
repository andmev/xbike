#!/usr/bin/env python3
"""Print facts about hardware/pcb/xbike-main/xbike-main.kicad_pcb as JSON, for hardware/pcb/tests/test_board.py.

Runs under the Python that ships with KiCad (it needs `pcbnew`). All lengths in mm, board coordinates
(x right, y down, seen from the front = KiCad's top side).
"""
import json
import math
import os
import sys

import pcbnew

PCB = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..",
                                                         "xbike-main", "xbike-main.kicad_pcb")
mm = pcbnew.ToMM


def pt(v):
    return [round(mm(v.x), 4), round(mm(v.y), 4)]


def bbox(items):
    b = None
    for it in items:
        r = it.GetBoundingBox()
        c = [mm(r.GetLeft()), mm(r.GetTop()), mm(r.GetRight()), mm(r.GetBottom())]
        b = c if b is None else [min(b[0], c[0]), min(b[1], c[1]), max(b[2], c[2]), max(b[3], c[3])]
    return [round(v, 4) for v in b] if b else None


board = pcbnew.LoadBoard(PCB)
out = {"outline": bbox([d for d in board.GetDrawings() if d.GetLayer() == pcbnew.Edge_Cuts]),
       "thickness": round(mm(board.GetDesignSettings().GetBoardThickness()), 3),
       "copper_layers": board.GetCopperLayerCount(), "footprints": {}, "texts": [], "tracks": [], "vias": [],
       "keepouts": [], "zones": []}

for fp in board.GetFootprints():
    ref = fp.GetReference()
    g = list(fp.GraphicalItems())
    lay = lambda *ls: [x for x in g if x.GetLayer() in ls]
    out["footprints"][ref] = {
        "side": "back" if fp.IsFlipped() else "front",
        "pos": pt(fp.GetPosition()),
        "rot": fp.GetOrientationDegrees(),
        "fpid": fp.GetFPIDAsString(),
        "pads": [{"num": p.GetNumber(), "pos": pt(p.GetPosition()), "net": p.GetNetname(),
                  "size": [round(mm(p.GetBoundingBox().GetWidth()), 4), round(mm(p.GetBoundingBox().GetHeight()), 4)]}
                 for p in fp.Pads()],
        "fab": bbox(lay(pcbnew.F_Fab, pcbnew.B_Fab)),
        "courtyard": bbox(lay(pcbnew.F_CrtYd, pcbnew.B_CrtYd)),
        "fab_rects": [bbox([x]) for x in lay(pcbnew.F_Fab, pcbnew.B_Fab) if x.GetClass() == "PCB_SHAPE"
                      and x.GetShape() == pcbnew.SHAPE_T_RECTANGLE],
    }
    for t in [fp.Reference()] + [x for x in g if isinstance(x, pcbnew.PCB_TEXT)]:
        if t.GetLayer() in (pcbnew.F_SilkS, pcbnew.B_SilkS) and t.IsVisible():
            out["texts"].append({"text": t.GetShownText(False), "layer": t.GetLayerName(), "pos": pt(t.GetPosition()),
                                 "owner": ref})
    for z in fp.Zones():
        if z.GetIsRuleArea():
            out["keepouts"].append({"owner": ref, "name": z.GetZoneName(),
                                    "layers": [board.GetLayerName(l) for l in z.GetLayerSet().CuStack()],
                                    "bbox": bbox([z]), "outline": z.Outline()})

for d in board.GetDrawings():
    if isinstance(d, pcbnew.PCB_TEXT) and d.GetLayer() in (pcbnew.F_SilkS, pcbnew.B_SilkS):
        out["texts"].append({"text": d.GetShownText(False), "layer": d.GetLayerName(), "pos": pt(d.GetPosition()),
                             "owner": None})

for t in board.GetTracks():
    if isinstance(t, pcbnew.PCB_VIA):
        out["vias"].append({"pos": pt(t.GetPosition()), "net": t.GetNetname(), "size": round(mm(t.GetWidth()), 4),
                            "drill": round(mm(t.GetDrillValue()), 4)})
    else:
        out["tracks"].append({"a": pt(t.GetStart()), "b": pt(t.GetEnd()), "net": t.GetNetname(),
                              "layer": t.GetLayerName(), "width": round(mm(t.GetWidth()), 4)})

# Copper that falls inside each keep-out: filled zones, tracks, vias, pads (area in mm^2 / counts).
for k in out["keepouts"]:
    ko = k.pop("outline")
    hits = {"zone_area": 0.0, "tracks": 0, "vias": 0, "pads": 0}
    for z in board.Zones():
        if z.GetIsRuleArea():
            continue
        for layer in z.GetLayerSet().CuStack():
            fill = z.GetFilledPolysList(layer).CloneDropTriangulation()
            fill.BooleanIntersection(ko)
            hits["zone_area"] += fill.Area() / 1e12
    for t in board.GetTracks():
        if ko.Collide(t.GetEffectiveShape()):
            hits["vias" if isinstance(t, pcbnew.PCB_VIA) else "tracks"] += 1
    for fp in board.GetFootprints():
        for p in fp.Pads():
            if any(ko.Collide(p.GetEffectiveShape(l)) for l in (pcbnew.F_Cu, pcbnew.B_Cu)):
                hits["pads"] += 1
    k["copper_inside"] = hits

for z in board.Zones():
    if not z.GetIsRuleArea():
        out["zones"].append({"net": z.GetNetname(), "layer": ",".join(board.GetLayerName(l) for l in z.GetLayerSet().CuStack()), "filled": z.IsFilled(),
                             "fill_area": round(sum(z.GetFilledPolysList(l).Area() for l in z.GetLayerSet().CuStack()) / 1e12, 2)})

json.dump(out, sys.stdout, indent=1)
