"""Write simple 3D models built from axis-aligned boxes, as VRML 2.0 and as STEP (AP214, one solid per box).

Coordinates are footprint coordinates in mm: x right, y DOWN (as in the footprint editor), z up from the
board surface on the footprint's side. KiCad's 3D models use y up, so y is negated on output. VRML is written
in KiCad's VRML unit (0.1 inch = 2.54 mm); STEP in mm.

A box is (name, (x0, y0, z0), (x1, y1, z1), (r, g, b)).
"""


def _model_coords(box):
    _name, a, b, _rgb = box
    x0, x1 = sorted((a[0], b[0]))
    y0, y1 = sorted((-a[1], -b[1]))
    z0, z1 = sorted((a[2], b[2]))
    return x0, y0, z0, x1, y1, z1


def write_vrml(path, boxes, comment):
    lines = ["#VRML V2.0 utf8", "# " + comment]
    for box in boxes:
        x0, y0, z0, x1, y1, z1 = _model_coords(box)
        r, g, b = box[3]
        u = 2.54
        lines.append(
            "Transform { translation %.4f %.4f %.4f children [ Shape { appearance Appearance { material Material "
            "{ diffuseColor %.3f %.3f %.3f specularColor 0.2 0.2 0.2 shininess 0.3 } } geometry Box { size %.4f %.4f %.4f } } ] }"
            % ((x0 + x1) / 2 / u, (y0 + y1) / 2 / u, (z0 + z1) / 2 / u, r, g, b, (x1 - x0) / u, (y1 - y0) / u, (z1 - z0) / u))
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


# Box corners: index = xi + 2*yi + 4*zi. Faces listed counter-clockwise seen from outside.
_FACES = [(0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)]


def write_step(path, boxes, name):
    ents = []

    def add(text):
        ents.append(text)
        return "#%d" % len(ents)

    def pt(p):
        return add("CARTESIAN_POINT('',(%.4f,%.4f,%.4f))" % p)

    def dirn(d):
        return add("DIRECTION('',(%.4f,%.4f,%.4f))" % d)

    app = add("APPLICATION_CONTEXT('automotive design')")
    add("APPLICATION_PROTOCOL_DEFINITION('international standard','automotive_design',2000,%s)" % app)
    pctx = add("PRODUCT_CONTEXT('',%s,'mechanical')" % app)
    prod = add("PRODUCT('%s','%s','',(%s))" % (name, name, pctx))
    form = add("PRODUCT_DEFINITION_FORMATION('','',%s)" % prod)
    pdctx = add("PRODUCT_DEFINITION_CONTEXT('part definition',%s,'design')" % app)
    pdef = add("PRODUCT_DEFINITION('design','',%s,%s)" % (form, pdctx))
    pds = add("PRODUCT_DEFINITION_SHAPE('','',%s)" % pdef)
    add("PRODUCT_RELATED_PRODUCT_CATEGORY('part',$,(%s))" % prod)
    lu = add("(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.,.METRE.))")
    au = add("(NAMED_UNIT(*)PLANE_ANGLE_UNIT()SI_UNIT($,.RADIAN.))")
    su = add("(NAMED_UNIT(*)SI_UNIT($,.STERADIAN.)SOLID_ANGLE_UNIT())")
    unc = add("UNCERTAINTY_MEASURE_WITH_UNIT(LENGTH_MEASURE(1.E-07),%s,'distance_accuracy_value','confusion accuracy')" % lu)
    ctx = add("(GEOMETRIC_REPRESENTATION_CONTEXT(3)GLOBAL_UNCERTAINTY_ASSIGNED_CONTEXT((%s))"
              "GLOBAL_UNIT_ASSIGNED_CONTEXT((%s,%s,%s))REPRESENTATION_CONTEXT('Context #1','3D Context with UNIT and UNCERTAINTY'))"
              % (unc, lu, au, su))
    origin = add("AXIS2_PLACEMENT_3D('',%s,%s,%s)" % (pt((0, 0, 0)), dirn((0, 0, 1)), dirn((1, 0, 0))))

    solids, styled = [], []
    for box in boxes:
        x0, y0, z0, x1, y1, z1 = _model_coords(box)
        corners = [(x1 if i & 1 else x0, y1 if i & 2 else y0, z1 if i & 4 else z0) for i in range(8)]
        verts = [add("VERTEX_POINT('',%s)" % pt(c)) for c in corners]
        edges = {}

        def edge(a, b):
            lo, hi = min(a, b), max(a, b)
            if (lo, hi) not in edges:
                p, q = corners[lo], corners[hi]
                d = tuple(q[k] - p[k] for k in range(3))
                length = sum(v * v for v in d) ** 0.5
                vec = add("VECTOR('',%s,%.4f)" % (dirn(tuple(v / length for v in d)), length))
                line = add("LINE('',%s,%s)" % (pt(p), vec))
                edges[(lo, hi)] = add("EDGE_CURVE('',%s,%s,%s,.T.)" % (verts[lo], verts[hi], line))
            return add("ORIENTED_EDGE('',*,*,%s,%s)" % (edges[(lo, hi)], ".T." if a < b else ".F."))

        faces = []
        for f in _FACES:
            oes = [edge(f[k], f[(k + 1) % 4]) for k in range(4)]
            loop = add("EDGE_LOOP('',(%s))" % ",".join(oes))
            bound = add("FACE_OUTER_BOUND('',%s,.T.)" % loop)
            p0, p1, p2 = corners[f[0]], corners[f[1]], corners[f[2]]
            u = tuple(p1[k] - p0[k] for k in range(3))
            v = tuple(p2[k] - p1[k] for k in range(3))
            n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
            nl = sum(c * c for c in n) ** 0.5
            ul = sum(c * c for c in u) ** 0.5
            axis = add("AXIS2_PLACEMENT_3D('',%s,%s,%s)" % (
                pt(p0), dirn(tuple(c / nl for c in n)), dirn(tuple(c / ul for c in u))))
            plane = add("PLANE('',%s)" % axis)
            faces.append(add("ADVANCED_FACE('',(%s),%s,.T.)" % (bound, plane)))
        shell = add("CLOSED_SHELL('',(%s))" % ",".join(faces))
        solid = add("MANIFOLD_SOLID_BREP('%s',%s)" % (box[0], shell))
        solids.append(solid)
        r, g, b = box[3]
        col = add("COLOUR_RGB('',%.3f,%.3f,%.3f)" % (r, g, b))
        fill = add("FILL_AREA_STYLE('',(%s))" % add("FILL_AREA_STYLE_COLOUR('',%s)" % col))
        side = add("SURFACE_SIDE_STYLE('',(%s))" % add("SURFACE_STYLE_FILL_AREA(%s)" % fill))
        psa = add("PRESENTATION_STYLE_ASSIGNMENT((%s))" % add("SURFACE_STYLE_USAGE(.BOTH.,%s)" % side))
        styled.append(add("STYLED_ITEM('color',(%s),%s)" % (psa, solid)))

    rep = add("ADVANCED_BREP_SHAPE_REPRESENTATION('',(%s,%s),%s)" % (origin, ",".join(solids), ctx))
    add("SHAPE_DEFINITION_REPRESENTATION(%s,%s)" % (pds, rep))
    add("MECHANICAL_DESIGN_GEOMETRIC_PRESENTATION_REPRESENTATION('',(%s),%s)" % (",".join(styled), ctx))

    out = ["ISO-10303-21;", "HEADER;", "FILE_DESCRIPTION(('%s'),'2;1');" % name,
           "FILE_NAME('%s.step','2026-12-01T00:00:00',(''),(''),'xbike boxmodel','xbike boxmodel','');" % name,
           "FILE_SCHEMA(('AUTOMOTIVE_DESIGN { 1 0 10303 214 1 1 1 1 }'));", "ENDSEC;", "DATA;"]
    out += ["#%d=%s;" % (i + 1, e) for i, e in enumerate(ents)]
    out += ["ENDSEC;", "END-ISO-10303-21;"]
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out) + "\n")
