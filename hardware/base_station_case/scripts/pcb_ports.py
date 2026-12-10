"""Extract the positions of connector openings (USB-C, antenna socket) and
displays (OLED) of
modules placed on a KiCad PCB and write them as an OpenSCAD library.

Companion to ../../cockpit/scripts/pcb_mounts.py: it uses that script's KiCad
parser and the same coordinate frame (millimetres, X right, Y up = KiCad Y
flipped, origin selectable with --origin, default the board outline centre),
so the generated file can be used together with the mounts library.

The connector geometry is not stored in the board file, only the module's
footprint position/rotation and its 3D model z offset (= socket height). The
positions on the module itself come from the PORTS table below, which mirrors
circuits/tools/gen_3d_models.py (keep the two in sync).

Z values in the output are measured up from the TOP face of the main PCB.

usage:
  python pcb_ports.py [BOARD.kicad_pcb] [-o OUT.scad] [--origin center|min|aux|grid]

No third-party dependencies.
"""
import argparse
import datetime
import importlib.util
import math
from pathlib import Path

HERE = Path(__file__).resolve().parent
MOUNTS_SCRIPT = HERE.parents[1] / "cockpit" / "scripts" / "pcb_mounts.py"

_spec = importlib.util.spec_from_file_location("pcb_mounts", MOUNTS_SCRIPT)
pm = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(pm)

MODULE_PCB_T = 1.6

# footprint library id -> ports in footprint coordinates (KiCad: Y down) on
# the module, z measured from the module's bottom face:
#   name: (x, y) of the opening (mouth) centre, z of its centre,
#         facing direction (unit vector, footprint coordinates), width, height
# values from gen_3d_models.py::heltec_v4():
#   USB-C box centre (-24.92 + 3.4, 0), 7.4 long (x) x 9.0 wide x 3.2 high on
#   the top face -> mouth at x = -21.52 - 3.7 = -25.22, facing -x
#   IPEX_LoRa box (25.2, 0), 2.6 x 2.6 x 1.25 on the top face
PORTS = {
    "auto_flight:Heltec_WiFi_LoRa_32_V4": {
        "usb_c":     {"pos": (-25.22, 0.0), "z": MODULE_PCB_T + 3.2 / 2, "dir": (-1, 0), "w": 9.0, "h": 3.2},
        "ipex_lora": {"pos": (25.2, 0.0), "z": MODULE_PCB_T + 1.25 / 2, "dir": (0, -1), "w": 2.6, "h": 1.25},
    },
}

# footprint library id -> displays (face up) in footprint coordinates:
#   name: centre (x, y), z of the top face above the module bottom, size along
#   the footprint's x and y. From gen_3d_models.py::heltec_v4(): OLED_glass box
#   (0.5, 0), 26.7 x 19.3, 1.4 thick on the 0.8 mm foam on the top face
DISPLAYS = {
    "auto_flight:Heltec_WiFi_LoRa_32_V4": {
        "oled": {"pos": (0.5, 0.0), "z": MODULE_PCB_T + 0.8 + 1.4, "size": (26.7, 19.3)},
    },
}


def model_z_offset(fp):
    """z offset of the footprint's first 3D model (the socket height for the
    plug-in modules), 0 if it has none."""
    m = pm.child(fp, "model")
    if m is None:
        return 0.0
    off = pm.child(m, "offset")
    xyz = pm.child(off, "xyz") if off else None
    return pm.floats(xyz)[2] if xyz else 0.0


def find_ports(board):
    found, displays = [], []
    for fp in pm.children(board, "footprint") + pm.children(board, "module"):
        lib = fp[1] if isinstance(fp[1], str) else ""
        if lib not in PORTS and lib not in DISPLAYS:
            continue
        ref = pm.footprint_ref(fp)
        at = pm.floats(pm.child(fp, "at"))
        rot = at[2] if len(at) > 2 else 0.0
        zoff = model_z_offset(fp)
        for name, d in DISPLAYS.get(lib, {}).items():
            x, y = pm.pad_world(at, d["pos"])
            displays.append({"name": name, "ref": ref, "x": x, "y": y, "z": zoff + d["z"],
                             "rot": rot, "sx": d["size"][0], "sy": d["size"][1]})
        for name, p in PORTS.get(lib, {}).items():
            x, y = pm.pad_world(at, p["pos"])
            # direction: rotate only (no translation)
            dx, dy = pm.pad_world([0.0, 0.0, rot], p["dir"])
            found.append({"name": name, "ref": ref, "lib": lib, "x": x, "y": y,
                          "z": zoff + p["z"], "dx": dx, "dy": dy, "w": p["w"], "h": p["h"]})
    return found, displays


def board_origin(board, which):
    segs = pm.edge_segments(board)
    if not segs:
        raise SystemExit("no Edge.Cuts outline found")
    pts = [q for s in segs for q in s]
    (x0, y0), (x1, y1) = (min(q[0] for q in pts), min(q[1] for q in pts)), \
                         (max(q[0] for q in pts), max(q[1] for q in pts))
    if which == "center":
        return ((x0 + x1) / 2, (y0 + y1) / 2)
    if which == "min":
        return (x0, y1)
    setup = pm.child(board, "setup")
    node = pm.child(setup, "aux_axis_origin" if which == "aux" else "grid_origin") if setup else None
    return tuple(pm.floats(node)) if node else (0.0, 0.0)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("pcb", type=Path, nargs="?",
                    default=HERE.parents[1] / "circuits" / "plane_pcb" / "plane_pcb.kicad_pcb")
    ap.add_argument("-o", "--out", type=Path, default=HERE.parent / "plane_pcb_ports.generated.scad")
    ap.add_argument("--origin", choices=["center", "min", "aux", "grid"], default="center",
                    help="must match the --origin used for the mounts library")
    a = ap.parse_args()

    board = pm.parse_sexpr(a.pcb.read_text())
    if board[0] != "kicad_pcb":
        raise SystemExit("not a KiCad PCB file")
    ports, displays = find_ports(board)
    if not ports:
        raise SystemExit(f"no footprint with known ports found (known: {', '.join(PORTS)})")
    ox, oy = board_origin(board, a.origin)
    fmt = pm.fmt

    rows = []
    for p in ports:
        x, y = p["x"] - ox, -(p["y"] - oy)
        ang = math.degrees(math.atan2(-p["dy"], p["dx"])) % 360
        p.update(sx=x, sy=y, ang=ang)
        rows.append(f'    ["{p["name"]}", "{p["ref"]}", {fmt(x)}, {fmt(y)}, {fmt(p["z"])}, '
                    f'{fmt(ang)}, {fmt(p["w"])}, {fmt(p["h"])}],')

    drows = []
    for d in displays:
        x, y = d["x"] - ox, -(d["y"] - oy)
        d.update(px=x, py=y)
        # KiCad rotation is CCW on screen, which stays CCW after the Y flip
        drows.append(f'    ["{d["name"]}", "{d["ref"]}", {fmt(x)}, {fmt(y)}, {fmt(d["z"])}, '
                     f'{fmt(d["rot"])}, {fmt(d["sx"])}, {fmt(d["sy"])}],')

    text = f"""// GENERATED by scripts/pcb_ports.py - do not edit, re-run the script instead.
//   source : {a.pcb.name}
//   date   : {datetime.date.today().isoformat()}
//   origin : {a.origin}  (KiCad {fmt(ox)}, {fmt(oy)}), same frame as the mounts library
//
// Connector openings of the modules on the PCB. Units mm, X right, Y up
// (KiCad Y flipped); z = height of the opening centre above the TOP face of
// the main PCB; dir = direction the opening faces (degrees from +X, CCW);
// w x h = connector size across that direction (horizontal x vertical).
// x, y = centre of the connector mouth (its outer face).

// ports: [name, ref, x, y, z above pcb top, dir, w, h]
pcb_ports = [
{chr(10).join(rows)}
];

// the port record with that name (first match), undef if missing
function pcb_port(name) = [for (p = pcb_ports) if (p[0] == name) p][0];

// displays facing up: [name, ref, x, y, z of the top face above pcb top,
// rotation about Z (deg), size along the rotated x, y]
pcb_displays = [
{chr(10).join(drows)}
];

function pcb_display(name) = [for (d = pcb_displays) if (d[0] == name) d][0];
"""
    a.out.write_text(text)
    for p in ports:
        print(f"  {p['ref']:>6} {p['name']:<10} x={p['sx']:8.2f}  y={p['sy']:8.2f}  "
              f"z={p['z']:6.2f} above pcb top, facing {p['ang']:g} deg")
    for d in displays:
        print(f"  {d['ref']:>6} {d['name']:<10} x={d['px']:8.2f}  y={d['py']:8.2f}  "
              f"top z={d['z']:6.2f} above pcb top, {d['sx']:g} x {d['sy']:g}, rot {d['rot']:g} deg")
    print("wrote", a.out)


if __name__ == "__main__":
    main()
