import adsk.core, adsk.fusion

# mm. Known: board 80x60, hole grid calibrated from the photo. Assumed (to confirm): battery, heights, bracket spacing.
P = dict(
    board_w=80.0, board_h=60.0, board_t=1.6, x0=7.3, y0=3.2, pitch=2.54, hole_inset=2.5,
    wall=2.0, roof=2.0, back=4.0, part=1.6, clr=0.5, corner_r=4.0,
    under=15.0, bat_l=50.0, bat_w=42.0, bat_t=7.0,
    xiao_l=21.0, xiao_w=17.5, xiao_h=4.4, xiao_top=8.0, xiao_air=2.1, chan_w=6.0,
    oled_w=27.3, oled_h=27.8, oled_lift=2.7, oled_pcb=1.2, oled_glass=1.6,
    win_w=24.0, win_h=13.5, glass_w=25.0, glass_h=15.0, glass_from_top=6.0,
    btn=12.0, btn_body=3.0, btn_total=7.3, btn_hole=14.0, cap_d=13.0, cap_top=8.5, dish_d=18.0, dish_depth=2.0,  # 45 deg cone ends exactly at btn_hole: no ledge, no support
    grip_w=19.3, grip_y0=-3.0, grip_y1=27.4, grip_z=2.0, grip_t=1.6, hdr_l=10.2, hdr_y0=24.9, hdr_y1=27.4, hdr_h=5.5,
    above=8.1,  # v17.4: lid 2 mm thicker so the XIAO sits under the roof (was 6.1 plus a 4 mm XIAO cap)
    usb_w=13.0, usb_h=7.5, usb_z=2.6, glass=5.5,
    reed_x=9.84, reed_w=8.0, reed_h=5.0, grip_slot_w=12.0, grip_slot_h=6.0,
    batwire_y=42.0, batwire_w=10.0,
    boss_d=5.2, screw_clear=3.4, screw_pilot=2.6, cbore_d=6.2, cbore_h=2.0, post_d=9.0, head_bore=6.4, lid_screw=16.0, lid_thread=5.4, back_screw=8.0, back_boss_d=7.0,
    m4_dx=58.0, m4_dy=40.0, m4_hole=4.5, m4_nut_af=7.2, m4_nut_h=3.4,
    btn_gap=11.0,  # v17.1: lower edge of the display glass to the top edge of the switch body, measured
)

def mm(v): return v / 10.0

def run(_context: str):
    import math
    app = adsk.core.Application.get()
    app.documents.add(adsk.core.DocumentTypes.FusionDesignDocumentType)
    design = adsk.fusion.Design.cast(app.activeProduct)
    design.designType = adsk.fusion.DesignTypes.ParametricDesignType
    root = design.rootComponent
    p = P
    NEW = adsk.fusion.FeatureOperations.NewBodyFeatureOperation
    CUT = adsk.fusion.FeatureOperations.CutFeatureOperation
    JOIN = adsk.fusion.FeatureOperations.JoinFeatureOperation

    def comp(name):
        occ = root.occurrences.addNewComponent(adsk.core.Matrix3D.create())
        occ.component.name = name
        return occ.component

    def plane(c, z):
        pi = c.constructionPlanes.createInput()
        pi.setByOffset(c.xYConstructionPlane, adsk.core.ValueInput.createByReal(mm(z)))
        pl = c.constructionPlanes.add(pi); pl.isLightBulbOn = False
        return pl

    def extrude(c, prof, h, op, bodies=None):
        ei = c.features.extrudeFeatures.createInput(prof, op)
        ei.setDistanceExtent(False, adsk.core.ValueInput.createByReal(mm(h)))
        if bodies is not None: ei.participantBodies = bodies
        return c.features.extrudeFeatures.add(ei)

    def box(c, x0, y0, x1, y1, z0, h, op=NEW, bodies=None, name=None):
        sk = c.sketches.add(plane(c, z0))
        sk.sketchCurves.sketchLines.addTwoPointRectangle(adsk.core.Point3D.create(mm(x0), mm(y0), 0), adsk.core.Point3D.create(mm(x1), mm(y1), 0))
        f = extrude(c, sk.profiles.item(0), h, op, bodies)
        if op == NEW and name: f.bodies.item(0).name = name
        return f

    def cyl(c, cx, cy, d, z0, h, op=NEW, bodies=None, name=None):
        sk = c.sketches.add(plane(c, z0))
        sk.sketchCurves.sketchCircles.addByCenterRadius(adsk.core.Point3D.create(mm(cx), mm(cy), 0), mm(d / 2))
        f = extrude(c, sk.profiles.item(0), h, op, bodies)
        if op == NEW and name: f.bodies.item(0).name = name
        return f

    def hexp(c, cx, cy, af, z0, h, bodies):
        import math
        sk = c.sketches.add(plane(c, z0))
        r = af / 2 / math.cos(math.pi / 6)
        pts = [adsk.core.Point3D.create(mm(cx + r * math.cos(math.pi / 3 * i)), mm(cy + r * math.sin(math.pi / 3 * i)), 0) for i in range(6)]
        L = sk.sketchCurves.sketchLines
        for i in range(6): L.addByTwoPoints(pts[i], pts[(i + 1) % 6])
        extrude(c, sk.profiles.item(0), h, CUT, bodies)

    def fillet_vertical(c, body, r):
        edges = adsk.core.ObjectCollection.create()
        for e in body.edges:
            a, b = e.startVertex.geometry, e.endVertex.geometry
            if abs(a.x - b.x) < 1e-6 and abs(a.y - b.y) < 1e-6: edges.add(e)
        fi = c.features.filletFeatures.createInput()
        fi.edgeSetInputs.addConstantRadiusEdgeSet(edges, adsk.core.ValueInput.createByReal(mm(r)), False)
        c.features.filletFeatures.add(fi)

    col = lambda i: p['x0'] + i * p['pitch']
    row = lambda r: p['y0'] + (r - 1) * p['pitch']
    bt = p['board_t']

    # ---- reference parts
    ref = comp('Reference (do not print)')
    box(ref, 0, 0, p['board_w'], p['board_h'], 0, bt, name='Perfboard')
    xc, yc = col(3), row(18)
    box(ref, xc - p['xiao_l'] / 2, yc - p['xiao_w'] / 2, xc + p['xiao_l'] / 2, yc + p['xiao_w'] / 2, bt + p['xiao_top'] - p['xiao_h'], p['xiao_h'], name='XIAO')  # long side along A..G, USB towards column A
    ox = col(14.5); otop = row(21) + 1.5; oz = bt + p['oled_lift']
    box(ref, ox - p['oled_w'] / 2, otop - p['oled_h'], ox + p['oled_w'] / 2, otop, oz, p['oled_pcb'], name='OLED pcb')
    wy = otop - p['glass_from_top'] - p['glass_h'] / 2
    box(ref, ox - p['glass_w'] / 2, wy - p['glass_h'] / 2, ox + p['glass_w'] / 2, wy + p['glass_h'] / 2, oz + p['oled_pcb'], p['oled_glass'], name='OLED glass')
    # v17.1: measured by the owner on the real device: the display glass sits exactly in the window, and the top edge
    # of each 12 mm switch body is 11 mm below the lower edge of the glass (window). x stays on the grid (columns 9, 21).
    by = wy - p['win_h'] / 2 - p['btn_gap'] - p['btn'] / 2
    btns = [(col(9), by), (col(21), by)]
    gcx = (btns[0][0] + btns[1][0]) / 2; gw = min(p['grip_w'], btns[1][0] - btns[0][0] - 12 - 0.6)
    p['grip_x0'], p['grip_x1'] = gcx - gw / 2, gcx + gw / 2
    p['hdr_x0'], p['hdr_x1'] = ox - p['hdr_l'] / 2, ox + p['hdr_l'] / 2
    for i, (bx, by) in enumerate(btns):
        box(ref, bx - 6, by - 6, bx + 6, by + 6, bt, p['btn_body'], name='Button ' + '-+'[i])
        cyl(ref, bx, by, 6.8, bt + p['btn_body'], p['btn_total'] - p['btn_body'], name='Plunger ' + '-+'[i])
    box(ref, p['grip_x0'], p['grip_y0'], p['grip_x1'], p['grip_y1'], bt + p['grip_z'], p['grip_t'], name='Grip board SH601-M1')
    box(ref, p['hdr_x0'], p['hdr_y0'], p['hdr_x1'], p['hdr_y1'], bt, p['hdr_h'], name='Grip header')
    for i, (bx, by) in enumerate(btns):
        cyl(ref, bx, by, p['cap_d'], bt + p['btn_total'], p['cap_top'] - p['btn_total'], name='Cap ' + '-+'[i])
    # v17.3: no battery divider; battery and the wires under the board share one 15 mm space (owner's choice)
    z_bay_bot = -p['under']
    pilot_h = p['back_screw'] - (p['back'] - p['cbore_h']) + 1.0
    z_boss_top = z_bay_bot + pilot_h + 1.0       # back-screw boss: blind pilot hole + 1 mm roof
    z_bottom = z_bay_bot - p['back']
    bcx, bcy = p['board_w'] / 2, p['board_h'] / 2
    box(ref, bcx - p['bat_l'] / 2, bcy - p['bat_w'] / 2, bcx + p['bat_l'] / 2, bcy + p['bat_w'] / 2, z_bay_bot + 0.2, p['bat_t'], name='LiPo')

    e = p['clr'] + p['wall']
    yin0 = min(-p['clr'], p['grip_y0'] - p['clr'])
    X0, Y0, X1, Y1 = -e, yin0 - p['wall'], p['board_w'] + e, p['board_h'] + e
    I0, J0, I1, J1 = -p['clr'], yin0, p['board_w'] + p['clr'], p['board_h'] + p['clr']
    z_ceil = bt + p['above']; z_top = z_ceil + p['roof']
    holes = [(p['hole_inset'], p['hole_inset']), (p['board_w'] - p['hole_inset'], p['hole_inset']),
             (p['hole_inset'], p['board_h'] - p['hole_inset']), (p['board_w'] - p['hole_inset'], p['board_h'] - p['hole_inset'])]


    # ================= v17: support-free redesign =================
    VI = adsk.core.ValueInput
    def taper_cut(c, sk_z, draw, h, deg, bodies):
        sk = c.sketches.add(plane(c, sk_z)); draw(sk)
        ei = c.features.extrudeFeatures.createInput(sk.profiles.item(0), CUT)
        ei.setOneSideExtent(adsk.fusion.DistanceExtentDefinition.create(VI.createByReal(mm(abs(h)))),
                            adsk.fusion.ExtentDirections.PositiveExtentDirection if h > 0 else adsk.fusion.ExtentDirections.NegativeExtentDirection,
                            VI.createByString('%g deg' % deg))
        ei.participantBodies = bodies
        return c.features.extrudeFeatures.add(ei)
    def rect(x0, y0, x1, y1):
        return lambda sk: sk.sketchCurves.sketchLines.addTwoPointRectangle(adsk.core.Point3D.create(mm(x0), mm(y0), 0), adsk.core.Point3D.create(mm(x1), mm(y1), 0))
    def circ(cx, cy, d):
        return lambda sk: sk.sketchCurves.sketchCircles.addByCenterRadius(adsk.core.Point3D.create(mm(cx), mm(cy), 0), mm(d / 2))
    LH = 0.3  # two 0.15 layers per bridging step
    def bridge_trick(c, cx, cy, big, small, z, bodies):
        # counterbore below z (big), hole above (small): printable without supports (crossed bridges)
        box(c, cx - big / 2, cy - small / 2, cx + big / 2, cy + small / 2, z, LH, CUT, bodies)
        box(c, cx - small / 2, cy - small / 2, cx + small / 2, cy + small / 2, z + LH, LH, CUT, bodies)

    RING = bt + 1.0          # frame rim rises above the board bottom: board sits in a guided pocket
    PCLR = 0.3               # board pocket clearance
    LEAD = 0.8               # 45 deg lead-in chamfer
    z_lid0 = RING            # lid starts on top of the frame rim
    gx = (p['grip_x0'] + p['grip_x1']) / 2
    GRIP_W = 26.0            # wide cable opening, open towards the frame: drop wires in, no threading
    bbx = [(p['board_w'] / 2, J0 + 3.5), (p['board_w'] / 2, J1 - 3.5), (I0 + 3.5, p['board_h'] / 2), (I1 - 3.5, p['board_h'] / 2)]

    # ---- Back cover (print outside face down)
    back = comp('Back cover')
    kb = box(back, X0, Y0, X1, Y1, z_bottom, p['back'], name='Back cover').bodies.item(0)
    fillet_vertical(back, kb, p['corner_r'])
    for hx, hy in bbx:
        cyl(back, hx, hy, p['screw_clear'], z_bottom, p['back'], CUT, [kb])
        cyl(back, hx, hy, p['cbore_d'], z_bottom, p['cbore_h'], CUT, [kb])
        bridge_trick(back, hx, hy, p['cbore_d'], p['screw_clear'], z_bottom + p['cbore_h'], [kb])
    ax0, ay0, ax1, ay1 = bcx - p['bat_l']/2 - 1.7, bcy - p['bat_w']/2 - 1.7, bcx + p['bat_l']/2 + 1.7, bcy + p['bat_w']/2 + 1.7
    box(back, ax0, ay0, ax1, ay1, z_bay_bot, 3.0, JOIN, [kb])
    box(back, ax0 + 1.2, ay0 + 1.2, ax1 - 1.2, ay1 - 1.2, z_bay_bot, 3.0, CUT, [kb])
    box(back, bcx - 8, ay0 - 1, bcx + 8, ay1 + 1, z_bay_bot, 3.0, CUT, [kb])
    for sx in (-1, 1):
        for sy in (-1, 1):
            mx, my = bcx + sx * p['m4_dx'] / 2, bcy + sy * p['m4_dy'] / 2
            cyl(back, mx, my, p['m4_hole'], z_bottom, p['back'], CUT, [kb])
            hexp(back, mx, my, p['m4_nut_af'], z_bay_bot - p['m4_nut_h'], p['m4_nut_h'] + 3.0, [kb])  # through the bay rim: nut drops in

    # ---- Middle frame: open tube, no partition (print battery side down)
    mid = comp('Middle frame')
    mb = box(mid, X0, Y0, X1, Y1, z_bay_bot, RING - z_bay_bot, name='Middle frame').bodies.item(0)
    fillet_vertical(mid, mb, p['corner_r'])
    box(mid, I0, J0, I1, J1, z_bay_bot, -z_bay_bot, CUT, [mb])
    box(mid, -PCLR, -PCLR, p['board_w'] + PCLR, p['board_h'] + PCLR, 0, RING, CUT, [mb])          # board pocket
    taper_cut(mid, RING, rect(-PCLR - LEAD, -PCLR - LEAD, p['board_w'] + PCLR + LEAD, p['board_h'] + PCLR + LEAD), -LEAD, -45, [mb])  # lead-in
    # grip-side ledge under the pocket wall: 45 deg wedge, prints without support
    pl = mid.constructionPlanes.createInput(); pl.setByOffset(mid.yZConstructionPlane, VI.createByReal(mm(I0)))
    wpl = mid.constructionPlanes.add(pl); wpl.isLightBulbOn = False
    sk = mid.sketches.add(wpl)
    pts = [sk.modelToSketchSpace(adsk.core.Point3D.create(mm(I0), mm(yy), mm(zz))) for yy, zz in ((J0, -(-PCLR - J0)), (J0, 0.0), (-PCLR, 0.0))]
    for i in range(3): sk.sketchCurves.sketchLines.addByTwoPoints(pts[i], pts[(i + 1) % 3])
    ei = mid.features.extrudeFeatures.createInput(sk.profiles.item(0), JOIN)
    ei.setOneSideExtent(adsk.fusion.DistanceExtentDefinition.create(VI.createByReal(mm(I1 - I0))), adsk.fusion.ExtentDirections.PositiveExtentDirection)
    ei.participantBodies = [mb]
    wf = mid.features.extrudeFeatures.add(ei)
    if wf.bodies.item(0).boundingBox.maxPoint.x < mm(I1 - 1):  # direction check
        raise Exception('wedge went the wrong way')
    seat = bt + p['lid_thread'] - p['lid_screw']
    for hx, hy in holes:
        cyl(mid, hx, hy, p['post_d'], z_bay_bot, -z_bay_bot, JOIN, [mb])
        cyl(mid, hx, hy, p['head_bore'], z_bay_bot, seat - z_bay_bot, CUT, [mb])
        cyl(mid, hx, hy, p['screw_clear'], seat, -seat, CUT, [mb])
        bridge_trick(mid, hx, hy, p['head_bore'], p['screw_clear'], seat, [mb])
    for hx, hy in bbx:
        cyl(mid, hx, hy, p['back_boss_d'], z_bay_bot, z_boss_top - z_bay_bot, JOIN, [mb])
        # v17.2: the boss only touched the wall along a line; a full-width web ties it into the wall (D-shaped boss)
        r = p['back_boss_d'] / 2; wd = {I0: abs(hx - I0), I1: abs(hx - I1), J0: abs(hy - J0), J1: abs(hy - J1)}
        wall = min(wd, key=wd.get)
        if wall in (I0, I1):
            box(mid, min(hx, wall) - 0.5, hy - r, max(hx, wall) + 0.5, hy + r, z_bay_bot, z_boss_top - z_bay_bot, JOIN, [mb])
        else:
            box(mid, hx - r, min(hy, wall) - 0.5, hx + r, max(hy, wall) + 0.5, z_bay_bot, z_boss_top - z_bay_bot, JOIN, [mb])
        cyl(mid, hx, hy, p['screw_pilot'], z_bay_bot, pilot_h, CUT, [mb])
    # cable exits through the rim: reed and grip (open upwards)
    box(mid, p['reed_x'] - p['reed_w'] / 2, Y0 - 1, p['reed_x'] + p['reed_w'] / 2, -PCLR + 0.01, 0, RING, CUT, [mb])
    box(mid, gx - GRIP_W / 2, Y0 - 1, gx + GRIP_W / 2, -PCLR + 0.01, bt, RING - bt, CUT, [mb])

    # ---- Front lid (print face down: flat top, no plateau)
    lid = comp('Front lid')
    lb = box(lid, X0, Y0, X1, Y1, z_lid0, z_top - z_lid0, name='Front lid').bodies.item(0)
    fillet_vertical(lid, lb, p['corner_r'])
    box(lid, I0, J0, I1, J1, z_lid0, z_ceil - z_lid0, CUT, [lb])
    for hx, hy in holes:
        cyl(lid, hx, hy, p['boss_d'], bt, z_ceil - bt, JOIN, [lb])
        cyl(lid, hx, hy, p['screw_pilot'], bt, z_ceil - bt + p['roof'] - 0.8, CUT, [lb])
    box(lid, ox - p['win_w'] / 2, wy - p['win_h'] / 2, ox + p['win_w'] / 2, wy + p['win_h'] / 2, z_ceil, p['roof'], CUT, [lb])
    taper_cut(lid, z_top, rect(ox - p['win_w'] / 2 - 2.0, wy - p['win_h'] / 2 - 2.0, ox + p['win_w'] / 2 + 2.0, wy + p['win_h'] / 2 + 2.0), -2.0, -45, [lb])  # 45 deg bezel, 2 mm: the glass sits deeper now
    for bx, by in btns:
        cyl(lid, bx, by, p['dish_d'], z_ceil - p['dish_depth'], p['dish_depth'], JOIN, [lb])
        cyl(lid, bx, by, p['btn_hole'], z_ceil - p['dish_depth'], p['roof'] + p['dish_depth'], CUT, [lb])
        taper_cut(lid, z_top, circ(bx, by, p['dish_d']), -p['dish_depth'], -45, [lb])           # 45 deg countersink
    box(lid, p['reed_x'] - p['reed_w'] / 2, Y0 - 1, p['reed_x'] + p['reed_w'] / 2, J0 + 0.01, z_lid0, p['reed_h'] - z_lid0, CUT, [lb])
    box(lid, gx - GRIP_W / 2, Y0 - 1, gx + GRIP_W / 2, J0 + 0.01, z_lid0, z_ceil - z_lid0, CUT, [lb])
    # v17.4: no XIAO cap. The XIAO sits under a closed roof, thinned from inside to 1.4 mm over it;
    # the USB-C plug enters through a notch in the wall on the column-A side.
    px0, px1, py0, py1 = I0, xc + p['xiao_l'] / 2 + 1.0, yc - p['xiao_w'] / 2 - 1.0, yc + p['xiao_w'] / 2 + 1.0
    XIAO_ROOF = 1.4
    box(lid, px0, py0, px1, py1, z_ceil, p['roof'] - XIAO_ROOF, CUT, [lb])
    uz = bt + p['xiao_top'] - 1.6
    box(lid, X0 - 1, yc - 6.25, I0 + 0.01, yc + 6.25, uz - 3.75, z_top - (uz - 3.75), CUT, [lb])

    off = {'Front lid': 6.0, 'Back cover': -12.0}
    for o in root.occurrences:
        dz = off.get(o.component.name)
        if dz is not None:
            m = adsk.core.Matrix3D.create(); m.translation = adsk.core.Vector3D.create(0, 0, mm(dz))
            o.transform2 = m
    app.activeViewport.fit()
    # self-checks of taper directions
    def inside(b, x, y, z):
        return b.pointContainment(adsk.core.Point3D.create(mm(x), mm(y), mm(z))) == adsk.fusion.PointContainment.PointInsidePointContainment
    bx, by = btns[0]
    rd = p['dish_d'] / 2
    print('countersink ok', not inside(lb, bx + rd - 0.3, by, z_top - 0.1) and inside(lb, bx + rd - 0.3, by, z_top - 0.6) and not inside(lb, bx + p['btn_hole'] / 2 - 0.2, by, z_ceil + 0.5))
    print('lead-in ok', not inside(mb, -PCLR - 0.6, 30, RING - 0.1) and inside(mb, -PCLR - 0.6, 30, RING - LEAD - 0.1))
    print('wedge ok', inside(mb, 40, J0 + 1.0, -0.5) and not inside(mb, 40, -PCLR - 0.2, -2.9))
    print('z: frame %.1f..%.1f lid %.1f..%.1f' % (z_bay_bot, RING, z_lid0, z_top))
    xiao_top_z = bt + p['xiao_top']
    print('XIAO top z %.1f, roof underside over it %.1f: air %.1f mm, roof %.1f mm; XIAO %.1f mm below the face' % (xiao_top_z, z_top - XIAO_ROOF, z_top - XIAO_ROOF - xiao_top_z, XIAO_ROOF, z_top - xiao_top_z))
    print('XIAO covered', inside(lb, xc, yc, z_top - 0.7) and not inside(lb, xc, yc, z_top - XIAO_ROOF - 0.1))
    print('button cap top %.1f mm below the face, countersink %.0f mm' % (z_top - bt - p['cap_top'], p['dish_d']))
    zb = (z_bay_bot + z_boss_top) / 2
    for hx, hy in bbx:  # v17.2: web between boss and wall is solid, pilot hole is still open
        wx = I0 + 0.3 if abs(hx - I0) < 4 else I1 - 0.3 if abs(hx - I1) < 4 else hx
        wy = J0 + 0.3 if abs(hy - J0) < 4 else J1 - 0.3 if abs(hy - J1) < 4 else hy
        mx_, my_ = (hx + wx) / 2 + (2.6 if wx == hx else 0), (hy + wy) / 2 + (2.6 if wy == hy else 0)
        print('boss web ok', (hx, hy), inside(mb, mx_, my_, zb) and not inside(mb, hx, hy, zb))
    print('screws: M3x16 head seat z %.1f, head bore %.1f mm deep from frame bottom %.1f; M3x8 thread in boss %.1f mm (pilot %.1f, boss top z %.1f); battery top z %.1f, wire space above it %.1f mm' % (
        seat, seat - z_bay_bot, z_bay_bot, p['back_screw'] - (p['back'] - p['cbore_h']), pilot_h, z_boss_top, z_bay_bot + 0.2 + p['bat_t'], -(z_bay_bot + 0.2 + p['bat_t'])))
    print('total height %.1f mm' % (z_top - z_bottom))
