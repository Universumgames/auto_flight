"""Extract the mounting holes of a KiCad PCB and write an OpenSCAD library with
bosses / pockets for threaded heat-set inserts.

The generated file only defines variables, functions and modules, so it can be
pulled into another model with `include <...>` (variables visible) or
`use <...>` (modules only) and placed anywhere, e.g. on the cockpit floor plate.

Coordinates in the generated file: millimetres, X to the right, Y up (KiCad's
Y axis points down, it is flipped), origin selectable with --origin.

Re-run it whenever the board changes (after saving in KiCad): positions, number
and size of the holes are read fresh every time and the output is rewritten.
The modules in the generated file loop over `pcb_holes`, so models using them
need no changes when holes are added, moved or removed.

usage:
  python pcb_mounts.py [BOARD.kicad_pcb] [-o OUT.scad] [--origin center|min|aux|grid]
                       [--insert-len 6] [--insert-d D] [--pocket-extra 0.8]
                       [--plate-t 3] [--min-floor 1]
                       [--boss-h 5] [--boss-wall 2] [--refs H1,H2] [--all-holes]

Insert pockets: depth = insert length + --pocket-extra (room for displaced
plastic), measured down from the boss top. The bosses stand on a plate of
thickness --plate-t; if the pocket would leave less than --min-floor of
material above the plate underside, the boss is raised automatically (with a
warning). The generated pcb_add_mounts() repeats that check for the values it
is actually called with (h, plate_t, ...), unless through = true.

Hole detection (default): footprints whose library id starts with
"MountingHole" or whose reference is H<number>; the largest drilled pad of the
footprint is the hole. --all-holes additionally takes every non-plated hole
(np_thru_hole pad) of all other footprints.

No third-party dependencies.
"""
import argparse
import datetime
import math
import re
import sys
from pathlib import Path

# ----------------------------------------------------------------- inserts
# heat-set insert for a given screw size: (hole diameter, default insert length)
# in mm. Hole diameters follow the common "Ruthex"-style inserts; for M3 the
# 4.0 mm hole suits the usual M3 x 5 / x 6 inserts with ~4.5-5 mm OD (use
# --insert-d 4.2 for knurled inserts with 5 mm OD or more). The length is only
# the default: --insert-len overrides it for every hole. M3 defaults to 6 mm so
# a pocket made for it also takes 5 mm inserts.
INSERTS = {
    "M2":   (3.2, 4.0),
    "M2.5": (3.6, 5.7),
    "M3":   (4.0, 6.0),
    "M4":   (5.6, 8.1),
    "M5":   (6.4, 9.5),
}
# largest PCB drill (mm) that still belongs to that screw size
DRILL_TO_SCREW = [(2.45, "M2"), (2.95, "M2.5"), (3.6, "M3"), (4.6, "M4"), (5.6, "M5")]


def screw_for_drill(d):
    for limit, name in DRILL_TO_SCREW:
        if d <= limit:
            return name
    raise SystemExit(f"no insert defined for a {d} mm hole, extend INSERTS/DRILL_TO_SCREW")


# ----------------------------------------------------------------- s-expr
TOKEN = re.compile(r'\s*(?:(\()|(\))|"((?:[^"\\]|\\.)*)"|([^\s()"]+))')


def parse_sexpr(text):
    """Parse a KiCad s-expression into nested lists of str (quoted strings
    and atoms both become str)."""
    stack, cur, pos = [], [], 0
    n = len(text)
    while pos < n:
        m = TOKEN.match(text, pos)
        if not m:
            if text[pos:].strip() == "":
                break
            raise ValueError(f"cannot parse at offset {pos}: {text[pos:pos + 40]!r}")
        pos = m.end()
        if m.group(1):
            stack.append(cur)
            cur = []
        elif m.group(2):
            done, cur = cur, stack.pop()
            cur.append(done)
        elif m.group(3) is not None:
            cur.append(m.group(3).replace('\\"', '"').replace("\\\\", "\\"))
        else:
            cur.append(m.group(4))
    return cur[0]


def children(node, name):
    return [c for c in node[1:] if isinstance(c, list) and c and c[0] == name]


def child(node, name):
    c = children(node, name)
    return c[0] if c else None


def floats(node, start=1):
    return [float(v) for v in node[start:] if isinstance(v, str) and re.fullmatch(r"-?[\d.]+(e-?\d+)?", v)]


# ----------------------------------------------------------------- board
def footprint_ref(fp):
    for p in children(fp, "property"):
        if p[1] == "Reference":
            return p[2]
    t = [c for c in children(fp, "fp_text") if c[1] == "reference"]  # KiCad <= 7
    return t[0][2] if t else "?"


def pad_world(fp_at, pad_at):
    fx, fy = fp_at[0], fp_at[1]
    rot = math.radians(fp_at[2]) if len(fp_at) > 2 else 0.0
    px, py = pad_at[0], pad_at[1]
    # KiCad: Y down, positive angle = counter-clockwise on screen
    return (fx + px * math.cos(rot) + py * math.sin(rot),
            fy - px * math.sin(rot) + py * math.cos(rot))


def pad_drill(pad):
    d = child(pad, "drill")
    if d is None:
        return None
    vals = floats(d)
    return min(vals) if vals else None   # oval: use the smaller dimension


def find_holes(board, refs=None, all_holes=False):
    holes = []
    for fp in children(board, "footprint") + children(board, "module"):
        lib = fp[1] if isinstance(fp[1], str) else ""
        ref = footprint_ref(fp)
        at = floats(child(fp, "at"))
        is_mount = lib.split(":")[-1].startswith("MountingHole") or re.fullmatch(r"H\d+", ref)
        pads = []
        for pad in children(fp, "pad"):
            d = pad_drill(pad)
            if d:
                pads.append((pad, d))
        if not pads:
            continue
        if refs is not None:
            if ref not in refs:
                continue
            is_mount = True
        if is_mount:
            pad, d = max(pads, key=lambda t: t[1])
            x, y = pad_world(at, floats(child(pad, "at")))
            holes.append({"ref": ref, "x": x, "y": y, "drill": d})
        elif all_holes:
            for i, (pad, d) in enumerate(pads):
                if pad[2] != "np_thru_hole":
                    continue
                x, y = pad_world(at, floats(child(pad, "at")))
                holes.append({"ref": f"{ref}.{pad[1] or i}", "x": x, "y": y, "drill": d})
    if refs is not None:
        missing = set(refs) - {h["ref"] for h in holes}
        if missing:
            raise SystemExit(f"footprints not found or without a drilled pad: {sorted(missing)}")
    return sorted(holes, key=lambda h: natural_key(h["ref"]))


def natural_key(s):
    return [int(t) if t.isdigit() else t for t in re.split(r"(\d+)", s)]


def arc_points(start, mid, end, n=24):
    (x1, y1), (x2, y2), (x3, y3) = start, mid, end
    d = 2 * (x1 * (y2 - y3) + x2 * (y3 - y1) + x3 * (y1 - y2))
    if abs(d) < 1e-12:
        return [start, end]
    ux = ((x1**2 + y1**2) * (y2 - y3) + (x2**2 + y2**2) * (y3 - y1) + (x3**2 + y3**2) * (y1 - y2)) / d
    uy = ((x1**2 + y1**2) * (x3 - x2) + (x2**2 + y2**2) * (x1 - x3) + (x3**2 + y3**2) * (x2 - x1)) / d
    r = math.hypot(x1 - ux, y1 - uy)
    a1, a2, a3 = (math.atan2(p[1] - uy, p[0] - ux) for p in (start, mid, end))
    # sweep from a1 to a3 passing through a2
    sweep = (a3 - a1) % (2 * math.pi)
    if (a2 - a1) % (2 * math.pi) > sweep:
        sweep -= 2 * math.pi
    return [(ux + r * math.cos(a1 + sweep * i / n), uy + r * math.sin(a1 + sweep * i / n)) for i in range(n + 1)]


def edge_segments(board):
    """Edge.Cuts geometry as a list of polylines (lists of (x, y))."""
    segs = []
    for kind in ("gr_line", "gr_rect", "gr_arc", "gr_circle", "gr_poly"):
        for g in children(board, kind):
            layer = child(g, "layer")
            if not layer or layer[1] != "Edge.Cuts":
                continue
            if kind == "gr_line":
                segs.append([tuple(floats(child(g, "start"))), tuple(floats(child(g, "end")))])
            elif kind == "gr_rect":
                (x1, y1), (x2, y2) = floats(child(g, "start")), floats(child(g, "end"))
                segs.append([(x1, y1), (x2, y1), (x2, y2), (x1, y2), (x1, y1)])
            elif kind == "gr_arc":
                segs.append(arc_points(tuple(floats(child(g, "start"))), tuple(floats(child(g, "mid"))),
                                       tuple(floats(child(g, "end")))))
            elif kind == "gr_circle":
                cx, cy = floats(child(g, "center"))
                ex, ey = floats(child(g, "end"))
                r = math.hypot(ex - cx, ey - cy)
                segs.append([(cx + r * math.cos(2 * math.pi * i / 48), cy + r * math.sin(2 * math.pi * i / 48))
                             for i in range(49)])
            elif kind == "gr_poly":
                pts = [tuple(floats(xy)) for xy in children(child(g, "pts"), "xy")]
                segs.append(pts + pts[:1])
    return segs


def chain_outline(segs, tol=0.01):
    """Join polylines end to end into the longest closed loop; None if that fails."""
    segs = [list(s) for s in segs]
    loops = []
    while segs:
        loop = segs.pop(0)
        changed = True
        while changed and math.dist(loop[0], loop[-1]) > tol:
            changed = False
            for i, s in enumerate(segs):
                if math.dist(loop[-1], s[0]) <= tol:
                    loop += s[1:]
                elif math.dist(loop[-1], s[-1]) <= tol:
                    loop += s[-2::-1]
                else:
                    continue
                segs.pop(i)
                changed = True
                break
        if math.dist(loop[0], loop[-1]) <= tol:
            loops.append(loop[:-1])
    if not loops:
        return None

    def area(p):
        return abs(sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(p, p[1:] + p[:1]))) / 2
    return max(loops, key=area)


# ----------------------------------------------------------------- output
def fmt(v):
    return f"{v:.3f}".rstrip("0").rstrip(".") if abs(v) > 5e-4 else "0"


def insert_for(hole, insert_d=None, insert_len=None):
    """(hole diameter, length) of the insert used for a hole, after overrides."""
    d, l = INSERTS[screw_for_drill(hole["drill"])]
    return (insert_d if insert_d is not None else d, insert_len if insert_len is not None else l)


def write_scad(path, src, holes, outline, bbox, origin_name, origin, thickness, boss_h, boss_wall,
               boss_h_req, pocket_extra, plate_t, min_floor):
    ox, oy = origin

    def tx(x, y):  # KiCad -> SCAD (flip Y)
        return x - ox, -(y - oy)

    (xmin, ymin), (xmax, ymax) = bbox
    rows = []
    for h in holes:
        x, y = tx(h["x"], h["y"])
        screw = screw_for_drill(h["drill"])
        ins_d, ins_l = h["insert"]
        rows.append(f'    ["{h["ref"]}", {fmt(x)}, {fmt(y)}, {fmt(h["drill"])}, "{screw}", {fmt(ins_d)}, {fmt(ins_l)}],')
    outline_pts = ", ".join(f"[{fmt(a)}, {fmt(b)}]" for a, b in (tx(*p) for p in outline))
    lo, hi = tx(xmin, ymax), tx(xmax, ymin)
    boss_d_max = max(h["insert"][0] for h in holes) + 2 * boss_wall

    text = f"""// GENERATED by scripts/pcb_mounts.py - do not edit, re-run the script instead.
//   source : {src}
//   date   : {datetime.date.today().isoformat()}
//   origin : {origin_name}  (KiCad {fmt(ox)}, {fmt(oy)})
//
// Mounting holes of the PCB plus bosses with pockets for threaded heat-set
// inserts. Units mm, X right, Y up (KiCad Y flipped), Z up from the surface
// the bosses stand on (z = 0). The PCB lies on top of the bosses.
//
// Typical use on a plate whose top face is at z = plate_top:
//
//   include <plane_pcb_mounts.generated.scad>
//   pcb_add_mounts(pos = [x, y, plate_top], rot = 90) plate();
//
// pcb_add_mounts() unions the bosses onto its children and then cuts the
// insert pockets, so a pocket deeper than the boss continues into the plate.
// Pass plate_t = thickness of that plate: the boss is then raised if needed so
// that at least min_floor of material stays below every pocket (no break
// through the underside), unless through = true.
// For more control use pcb_mount_bosses() / pcb_mount_pockets() directly
// (subtract the pockets after the union) and %pcb_ghost() to preview the board.

// board
// KiCad coordinates of the origin used here: a model exported with
// `kicad-cli pcb export stl/step` (no origin option, Y flipped) lines up with
// these holes after translate([-pcb_origin_kicad[0], pcb_origin_kicad[1], 0])
pcb_origin_kicad = [{fmt(ox)}, {fmt(oy)}];
pcb_thickness = {fmt(thickness)};
pcb_size      = [{fmt(xmax - xmin)}, {fmt(ymax - ymin)}];
pcb_bbox      = [[{fmt(lo[0])}, {fmt(lo[1])}], [{fmt(hi[0])}, {fmt(hi[1])}]];
pcb_outline   = [{outline_pts}];

// holes: [ref, x, y, pcb drill, screw, insert hole diameter, insert length]
pcb_holes = [
{chr(10).join(rows)}
];

// defaults (all overridable per call)
pcb_boss_h_requested = {fmt(boss_h_req)};  // --boss-h
pcb_boss_h    = {fmt(boss_h)};    // standoff height = gap below the PCB (raised if the pocket needs it)
pcb_boss_wall = {fmt(boss_wall)};    // wall around the insert
pcb_pocket_extra = {fmt(pocket_extra)};  // pocket deeper than the insert (room for displaced plastic)
pcb_plate_t   = {fmt(plate_t)};    // thickness of the plate the bosses stand on
pcb_min_floor = {fmt(min_floor)};    // material kept below the pocket bottom
pcb_lead_in   = 0.4;              // chamfer at the pocket mouth
pcb_boss_d_max = {fmt(boss_d_max)};

function pcb_hole_positions() = [for (h = pcb_holes) [h[1], h[2]]];

// pocket depth below the boss top
function pcb_pocket_depth(m, extra = pcb_pocket_extra) = m[6] + extra;
function pcb_pocket_depth_max(extra = pcb_pocket_extra) =
    max([for (m = pcb_holes) pcb_pocket_depth(m, extra)]);
// smallest boss height >= h that keeps min_floor below the deepest pocket
function pcb_boss_h_for(h = pcb_boss_h, plate_t = pcb_plate_t, min_floor = pcb_min_floor,
                        extra = pcb_pocket_extra) =
    max(h, pcb_pocket_depth_max(extra) + min_floor - plate_t);

module pcb_mount_bosses(h = pcb_boss_h, wall = pcb_boss_wall, base_flare = 1) {{
    for (m = pcb_holes) translate([m[1], m[2], 0]) {{
        d = m[5] + 2 * wall;
        cylinder(d = d, h = h, $fn = 48);
        // small fillet-like flare at the foot for strength
        if (base_flare > 0) cylinder(d1 = d + 2 * base_flare, d2 = d, h = base_flare, $fn = 48);
    }}
}}

// insert pockets, measured down from the boss top (z = h)
module pcb_mount_pockets(h = pcb_boss_h, extra = pcb_pocket_extra, lead_in = pcb_lead_in,
                         through = false, through_depth = 20) {{
    for (m = pcb_holes) translate([m[1], m[2], 0]) {{
        depth = pcb_pocket_depth(m, extra);
        translate([0, 0, h - depth]) cylinder(d = m[5], h = depth + 0.01, $fn = 32);
        translate([0, 0, h - lead_in]) cylinder(d1 = m[5], d2 = m[5] + 2 * lead_in, h = lead_in + 0.01, $fn = 32);
        // optional screw clearance below the insert (e.g. to push it out again)
        if (through) translate([0, 0, h - depth - through_depth]) cylinder(d = m[3], h = through_depth + 0.02, $fn = 24);
    }}
}}

// stand-alone bosses with their pockets
// (no plate below: the pocket must fit into the boss alone)
module pcb_mounts(h = pcb_boss_h, wall = pcb_boss_wall, extra = pcb_pocket_extra) {{
    hh = pcb_boss_h_for(h, 0, pcb_min_floor, extra);
    if (hh > h) echo(str("WARNING: pcb_mounts: boss raised from ", h, " to ", hh, " mm to fit the insert pockets"));
    difference() {{
        pcb_mount_bosses(hh, wall);
        pcb_mount_pockets(hh, extra);
    }}
}}

// transparent board for previewing the placement: use as %pcb_ghost()
module pcb_ghost(h = pcb_boss_h_for()) {{
    translate([0, 0, h]) linear_extrude(pcb_thickness) difference() {{
        polygon(pcb_outline);
        for (m = pcb_holes) translate([m[1], m[2]]) circle(d = m[3], $fn = 24);
    }}
}}

// 3D model of the populated board exported by kicad-cli (file = path of the
// STL, relative to the including file), aligned to pcb_holes; bottom of the
// board at z = h (on top of the bosses)
module pcb_model(file, h = pcb_boss_h_for()) {{
    translate([-pcb_origin_kicad[0], pcb_origin_kicad[1], h]) import(file, convexity = 4);
}}

// children() = the part to mount the PCB on; pos = where the board origin goes
// (z = top face of that part), rot = rotation about Z in degrees,
// plate_t = thickness of that part below the bosses (for the floor check)
module pcb_add_mounts(pos = [0, 0, 0], rot = 0, h = pcb_boss_h, wall = pcb_boss_wall,
                      through = false, ghost = true, plate_t = pcb_plate_t,
                      min_floor = pcb_min_floor, extra = pcb_pocket_extra) {{
    hh = through ? h : pcb_boss_h_for(h, plate_t, min_floor, extra);
    if (hh > h) echo(str("WARNING: pcb_add_mounts: boss raised from ", h, " to ", hh,
                         " mm so the insert pockets keep ", min_floor, " mm of floor"));
    echo(str("pcb_add_mounts: boss ", hh, " mm, pocket depth ", pcb_pocket_depth_max(extra),
             " mm, floor below pocket ", hh + plate_t - pcb_pocket_depth_max(extra), " mm"));
    difference() {{
        union() {{
            children();
            translate(pos) rotate([0, 0, rot]) pcb_mount_bosses(hh, wall);
        }}
        translate(pos) rotate([0, 0, rot]) pcb_mount_pockets(hh, extra, through = through);
    }}
    if (ghost) translate(pos) rotate([0, 0, rot]) %pcb_ghost(hh);
}}
"""
    Path(path).write_text(text)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    here = Path(__file__).resolve().parent
    ap.add_argument("pcb", type=Path, nargs="?",
                    default=here.parents[1] / "circuits" / "plane_pcb" / "plane_pcb.kicad_pcb",
                    help="KiCad board (default: hardware/circuits/plane_pcb/plane_pcb.kicad_pcb)")
    ap.add_argument("-o", "--out", type=Path, default=here.parent / "plane_pcb_mounts.generated.scad")
    ap.add_argument("--origin", choices=["center", "min", "aux", "grid"], default="center",
                    help="board outline centre (default), lower-left corner, or KiCad aux/grid origin")
    ap.add_argument("--boss-h", type=float, default=5.0, help="standoff height under the PCB (mm)")
    ap.add_argument("--boss-wall", type=float, default=2.0, help="boss wall around the insert (mm)")
    ap.add_argument("--insert-len", type=float, default=None,
                    help="heat-set insert length for every hole (mm), e.g. 5 or 6; "
                         "default: table value (M3: 6, fits 5 and 6 mm inserts)")
    ap.add_argument("--insert-d", type=float, default=None,
                    help="insert hole diameter for every hole (mm); default: table value (M3: 4.0)")
    ap.add_argument("--pocket-extra", type=float, default=0.8,
                    help="pocket depth beyond the insert length, room for displaced plastic (mm)")
    ap.add_argument("--plate-t", type=float, default=3.0,
                    help="thickness of the plate the bosses stand on (mm), for the floor check")
    ap.add_argument("--min-floor", type=float, default=1.0,
                    help="minimum material left below the pocket bottom (mm)")
    ap.add_argument("--refs", help="comma separated footprint references to use instead of auto detection")
    ap.add_argument("--all-holes", action="store_true", help="also take every NPTH hole of other footprints")
    a = ap.parse_args()

    board = parse_sexpr(a.pcb.read_text())
    if board[0] != "kicad_pcb":
        raise SystemExit("not a KiCad PCB file")

    holes = find_holes(board, a.refs.split(",") if a.refs else None, a.all_holes)
    if not holes:
        raise SystemExit("no mounting holes found (try --refs or --all-holes)")

    segs = edge_segments(board)
    if not segs:
        raise SystemExit("no Edge.Cuts outline found")
    pts = [p for s in segs for p in s]
    bbox = ((min(p[0] for p in pts), min(p[1] for p in pts)), (max(p[0] for p in pts), max(p[1] for p in pts)))
    outline = chain_outline(segs)
    if outline is None:
        print("warning: Edge.Cuts is not one closed loop, using its bounding box as outline", file=sys.stderr)
        (x0, y0), (x1, y1) = bbox
        outline = [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]

    setup = child(board, "setup")
    if a.origin == "center":
        origin = ((bbox[0][0] + bbox[1][0]) / 2, (bbox[0][1] + bbox[1][1]) / 2)
    elif a.origin == "min":   # lower-left corner after flipping Y
        origin = (bbox[0][0], bbox[1][1])
    else:
        node = child(setup, "aux_axis_origin" if a.origin == "aux" else "grid_origin") if setup else None
        origin = tuple(floats(node)) if node else (0.0, 0.0)
        if not node:
            print(f"warning: no {a.origin} origin set in the board, using KiCad 0,0", file=sys.stderr)

    general = child(board, "general")
    thick = child(general, "thickness") if general else None
    thickness = floats(thick)[0] if thick else 1.6

    for v, name in ((a.insert_len, "--insert-len"), (a.insert_d, "--insert-d")):
        if v is not None and v <= 0:
            raise SystemExit(f"{name} must be positive")
    for h in holes:
        h["insert"] = insert_for(h, a.insert_d, a.insert_len)

    depth_max = max(h["insert"][1] for h in holes) + a.pocket_extra
    boss_h = max(a.boss_h, depth_max + a.min_floor - a.plate_t)
    if boss_h > a.boss_h + 1e-9:
        print(f"WARNING: pocket depth {depth_max:g} mm + {a.min_floor:g} mm floor does not fit into "
              f"boss {a.boss_h:g} + plate {a.plate_t:g} mm, boss raised to {boss_h:g} mm", file=sys.stderr)
    for h in holes:
        d = h["insert"][0]
        if d <= h["drill"]:
            print(f"WARNING: {h['ref']}: insert hole {d} mm is not larger than the PCB drill {h['drill']} mm",
                  file=sys.stderr)
    if a.boss_wall < 1.6:
        print(f"WARNING: boss wall {a.boss_wall:g} mm is thin for heat-set inserts (>= 1.6-2 mm recommended)",
              file=sys.stderr)

    write_scad(a.out, a.pcb.name, holes, outline, bbox, a.origin, origin, thickness, boss_h, a.boss_wall,
               a.boss_h, a.pocket_extra, a.plate_t, a.min_floor)

    print(f"board {bbox[1][0] - bbox[0][0]:.2f} x {bbox[1][1] - bbox[0][1]:.2f} mm, origin {a.origin}")
    for h in holes:
        x, y = h["x"] - origin[0], -(h["y"] - origin[1])
        s = screw_for_drill(h["drill"])
        d, l = h["insert"]
        print(f"  {h['ref']:>6}  x={x:8.2f}  y={y:8.2f}  drill {h['drill']} -> {s} insert "
              f"hole {d:g} x {l:g}, pocket depth {l + a.pocket_extra:g}")
    print(f"boss {boss_h:g} mm high, {max(h['insert'][0] for h in holes) + 2 * a.boss_wall:g} mm dia "
          f"(wall {a.boss_wall:g}); on a {a.plate_t:g} mm plate {boss_h + a.plate_t - depth_max:g} mm "
          f"stays below the deepest pocket")
    print("wrote", a.out)


if __name__ == "__main__":
    main()
