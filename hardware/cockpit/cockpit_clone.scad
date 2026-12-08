// Cockpit canopy – simplified parametric clone of model_prep/cleaned/cockpit_clean.stl
//
// Derived from the 3D scan by fitting each cross-section (cut perpendicular to
// the long axis) with a superellipse half-dome standing on a flat base:
//     (|y| / w)^n + ((z - z0) / (z_top - z0))^n = 1,   z >= z0
// The fit residual is ~0.3-0.5 mm rms over x = 26..340 mm.
//
// Coordinates (same as the cleaned STL):
//   X  long axis, narrow nose tab at X = 0, rear end at X ~ 357
//   Y  width, symmetric about Y = 0
//   Z  up, the flat inner/mounting face lies at Z ~ 9, the keel and nose tab
//      hang below it
//
// Features:
//   body      lofted superellipse sections (stations table below)
//   bevel     45 deg rear end face, plane z = x - 317
//   nose_tab  locating pin at the front, X 0..~40
//   nose chamfer  beside the pin the front underside rises at 45 deg
//             toward the nose
//   keel      trapezoidal rib along the underside, X ~96..326
//   cross_rib full-width block at X 210..232 on the underside (in the scan
//             this is where the scissors propped the part up)
//
// Two-part version (for electronics inside), select with `part`:
//   shell     the body hollowed out to wall_t, open at the bottom (z = base_z)
//   floor     a plate that drops into the shell opening from below, flush with
//             the base plane; its top face (z = base_z + floor_t) is a flat
//             mounting floor. Everything below the base plane (pin underside,
//             keel, cross rib) belongs to the floor, and so does the 45 deg
//             rear end wall (bevel): the shell is open at the back and ends in
//             a plane parallel to the bevel, a lip on the inside of the rear
//             wall locates it. The plate's front edge is vertical so it can be
//             pushed in straight from below. Snap bumps on the plate sides
//             click into dimples in the shell (or glue it).
//   tab       (nose_tab_mode = "separate") the nose tab as its own part with a
//             slot; a tongue at the front of the floor slides into it, so the
//             floor has a flat bottom. Assembly: slide the tab onto the tongue,
//             optionally lock it with a piece of 1.75 mm filament through the
//             pin hole, then push floor + tab up into the shell (the tab goes
//             into a pocket in the shell's nose).
//
// Print segments (Bambu A1 mini, 180 mm cube): shell and floor are cut along X
// (shell_cuts / floor_cuts, staggered so the seams don't line up).
//   shell     each segment (except the last) carries a thin sleeve at its rear
//             end that slides into the next segment: aligns them and gives a
//             large glue surface. The sleeve starts above the floor plate and
//             has a constant section, so the next segment slides straight on.
//   floor     dovetails across the width at each cut, glue them.
// Select one with `segment` (0 = whole part). `make stl` exports all of them
// in print orientation to stl/.

/* [Part] */
// "solid" = original one-piece clone, "assembly", "exploded", "shell", "floor",
// "tab" (only with nose_tab_mode = "separate")
part = "exploded";
// segment of "shell" / "floor" to render: 0 = whole part, 1..n = print segment
segment = 0;
// print orientation: shell opening down on z = 0, tab bottom on z = 0; the
// floor stays upright (rear wall + PCB bosses on top), it needs supports under
// anything below its base (pin halves in "split"/"floor" mode, cross rib, keel)
print_orientation = true;

/* [Split] */
wall_t      = 2.0;    // shell wall thickness
floor_t     = 3.0;    // floor plate thickness above the base plane
clearance   = 0.2;    // gap between floor plate edge and shell wall
snaps       = true;   // snap bumps on the floor, dimples in the shell
snap_x      = [60, 140, 220, 285];   // snap positions along X (both sides)
snap_r      = 1.2;    // bump sphere radius
snap_depth  = 0.5;    // how far the bump reaches into the shell wall
// nose tab:
//   "split"    split at the base plane, top half on the shell, bottom on the floor
//   "floor"    the whole tab on the floor, the shell gets a pocket for it
//   "separate" own part with a slot for a tongue on the floor (flat floor bottom)
nose_tab_mode = "separate";
tongue_x0   = 10;     // front end of the floor tongue (inside the tab)
tongue_t    = 2.0;    // tongue thickness (from the base plane up)
tab_side_wall = 2.0;  // tab wall beside the slot
tab_pin     = true;   // vertical hole through tab + tongue for a filament pin
tab_pin_d   = 1.9;    // hole diameter (1.75 mm filament)
tab_pin_x   = 18;
rear_lip    = true;   // locating lip on the inside of the floor's rear wall
rear_lip_len = 4;     // how far the lip reaches into the shell
rear_lip_t   = 1.5;   // lip thickness

/* [Print segments] */
shell_cuts  = [120, 240];    // X positions where the shell is cut
floor_cuts  = [130, 275];    // X positions where the floor is cut
sleeve_len  = 8;             // how far the sleeve reaches into the next segment
sleeve_t    = 1.6;           // sleeve thickness
dovetail_y  = [-25, 0, 25];  // dovetail positions across the floor
dovetail_neck = 8;
dovetail_head = 12;
dovetail_len  = 8;
dovetail_clearance = 0.15;

/* [PCB] */
// heat-insert bosses for the plane PCB (plane_pcb_mounts.generated.scad,
// regenerate with `make mounts`)
pcb_mount = true;
pcb_pos   = [215, 0];   // board centre on the floor
pcb_rot   = 90;         // rotation about Z

/* [Features] */
show_body      = true;
show_nose_tab  = true;
show_keel      = false;
show_cross_rib = false;
// overlay the original scan (debug, model_prep/cleaned/cockpit_clean.stl)
show_scan      = false;

/* [Shape] */
// superellipse exponent of the cross-sections (2 = ellipse, larger = boxier)
n = 1.85;
// points per half cross-section
seg = 48;
// rear bevel: removes everything with z < x - bevel_x0
bevel_x0 = 317;
// base plane (flat inner / mounting face)
base_z = 9;
// front underside chamfer beside the pin: rises toward the nose at this
// angle and meets the base plane at x = nose_chamfer_x
nose_chamfer_angle = 45;
nose_chamfer_x     = 24;
// fillet between the pin and the nose chamfer
nose_fillet        = true;

/* [Keel] */
keel_top_hw    = 17;   // half width where it meets the base
keel_bottom_hw = 7;    // half width at its bottom face
// [x, bottom z]
keel_profile = [
    [ 96, 9.4],
    [108, 2.5],
    [200, 2.5],
    [300, 4.0],
    [312, 5.0],
    [326, 8.0],
];

// Body stations: [x, half width w, base z0, top z]
// fitted from the scan with n = 1.85; the first and last rows are hand-made
// closing / overrun sections (the bevel trims the rear).
stations = [
    [  9.0,  8.0,  9.0, 22.0],
    [ 13.0, 13.0,  9.0, 25.5],
    [ 16.0, 20.1,  9.0, 28.5],
    [ 19.0, 24.4,  9.0, 28.7],
    [ 22.0, 28.2,  9.0, 29.0],
    [ 26.0, 30.5,  9.0, 29.9],
    [ 32.0, 31.6,  9.0, 31.7],
    [ 40.0, 33.2,  9.0, 33.9],
    [ 55.0, 35.7,  9.0, 37.6],
    [ 70.0, 37.8,  9.0, 41.3],
    [ 90.0, 39.8,  9.0, 46.0],
    [110.0, 41.2,  9.0, 50.3],
    [130.0, 42.9,  9.0, 53.9],
    [150.0, 44.1,  9.0, 57.2],
    [170.0, 45.0,  9.0, 59.9],
    [190.0, 45.9,  9.0, 61.3],
    [210.0, 46.2,  9.0, 62.2],
    [230.0, 46.1,  9.0, 62.1],
    [250.0, 45.4,  9.0, 61.3],
    [270.0, 44.4,  9.0, 59.2],
    [290.0, 42.8,  9.0, 56.5],
    [305.0, 41.3,  9.3, 53.8],
    [325.0, 39.2, 10.5, 49.4],
    [340.0, 37.4, 11.0, 46.0],
    [362.0, 33.0, 11.0, 38.2],
];

// ---------------------------------------------------------------- body loft
function sgn(v) = v < 0 ? -1 : 1;

// one cross-section as a ring of seg+1 points, from +w over the top to -w;
// the flat base closes the ring implicitly. drop > 0 extends the section
// straight down by that amount (used for the open-bottom cavity)
function section(s, drop = 0) =
    let (x = s[0], w = s[1], z0 = s[2], h = s[3] - s[2], e = 2 / n)
    concat(
        [for (i = [0 : seg])
            let (a = 180 * i / seg, c = cos(a), sn = sin(a))
            [x, w * sgn(c) * pow(abs(c), e), z0 + h * pow(abs(sn), e)]],
        drop > 0 ? [[x, -w, z0 - drop], [x, w, z0 - drop]] : []);

module loft(st, drop = 0) {
    m = len(section(st[0], drop));
    k = len(st);
    pts = [for (s = st) each section(s, drop)];
    sides = [for (j = [0 : k - 2], i = [0 : m - 1])
        let (a = j * m + i, b = j * m + (i + 1) % m)
        [a, a + m, b + m, b]];
    front = [for (i = [0 : m - 1]) i];
    back  = [for (i = [m - 1 : -1 : 0]) (k - 1) * m + i];
    polyhedron(points = pts, faces = concat(sides, [front, back]), convexity = 4);
}

// off > 0 moves the cut plane inward (into the part) by that distance
module bevel_cut(off = 0) {
    // half space z < x - bevel_x0  (45 deg plane)
    translate([bevel_x0, 0, 0]) rotate([0, 45, 0])
        translate([-off, -100, -300]) cube([300, 200, 600]);
}

module nose_chamfer_cut(off = 0) {
    // half space below the plane through (nose_chamfer_x, base_z) that rises
    // toward the nose (-X) at nose_chamfer_angle
    translate([nose_chamfer_x, 0, base_z]) rotate([0, 90 + nose_chamfer_angle, 0])
        translate([-off, -100, -300]) cube([300, 200, 600]);
}

// ---------------------------------------------------------------- details
module nose_tab() {
    // pin: rounded tab, ~18 mm wide, z 3.5..13.5 at the very front, stepping
    // up at x ~ 9 into the body's front face and blending into the underside
    nose_low_tab();
    hull() {   // upper part, vertical front face at x = 9
        for (s = [-1, 1]) translate([11, s * 7, 4]) cylinder(r = 2, h = 20, $fn = 24);
        translate([24, -9, 4]) cube([1, 18, 10]);
    }
    if (nose_fillet) for (s = [-1, 1]) mirror([0, s < 0 ? 1 : 0, 0]) nose_fillet_side();
}

// the protruding tab itself; g grows it on all sides (pocket clearance)
module nose_low_tab(g = 0) {
    hull() {
        for (s = [-1, 1]) translate([4, s * 5, 3.5 - g]) cylinder(r = 4 + g, h = 10 + 2 * g, $fn = 32);
        translate([24 - g, -9 - g, 4 - g]) cube([1 + 2 * g, 18 + 2 * g, 10 + 2 * g]);
        translate([40 - g, -9 - g, 8 - g]) cube([1 + 2 * g, 18 + 2 * g, 6 + 2 * g]);
    }
}

// x/z profile (in the XZ plane) extruded 0.01 mm in Y at position y
module xz_slice(y, pts) {
    translate([0, y, 0]) rotate([90, 0, 0]) linear_extrude(0.01, center = true) polygon(pts);
}

// blends the pin side (|y| = 9) into the 45 deg nose chamfer (|y| ~ 14)
module nose_fillet_side() {
    hull() {
        // at the pin side: steep front at x ~ 12, then a shallow underside
        xz_slice(8.5, [[11.5, 25], [11.5, 12], [16, 10.5], [22, 9], [24, 9], [24, 27]]);
        // where it has merged into the chamfer surface z = base_z + (x_b - x)
        xz_slice(14, [[15, base_z + nose_chamfer_x - 15], [nose_chamfer_x, base_z],
                      [nose_chamfer_x, 26], [15, 23.5]]);
    }
}

module keel_slice(x, zb) {
    translate([x, 0, 0]) rotate([90, 0, 90]) linear_extrude(0.01)
        polygon([[-keel_top_hw, 9.5], [keel_top_hw, 9.5],
                 [keel_bottom_hw, zb], [-keel_bottom_hw, zb]]);
}

module keel() {
    for (i = [0 : len(keel_profile) - 2])
        hull() {
            keel_slice(keel_profile[i][0], keel_profile[i][1]);
            keel_slice(keel_profile[i + 1][0], keel_profile[i + 1][1]);
        }
}

module cross_rib() {
    hull() {
        translate([210, -35, 1]) cube([22, 70, 8.5]);
        translate([206, -39, 9]) cube([30, 78, 0.5]);
    }
}

// ---------------------------------------------------------------- one piece
module cockpit_solid() {
    union() {
        difference() {
            union() {
                if (show_body)      loft(stations);
                if (show_keel)      keel();
                if (show_cross_rib) cross_rib();
            }
            bevel_cut();
            nose_chamfer_cut();   // does not touch the pin
        }
        if (show_nose_tab) nose_tab();
    }
}

// ---------------------------------------------------------------- split
function col(i) = [for (s = stations) [s[0], s[i]]];
function w_at(x)   = lookup(x, col(1));
function top_at(x) = lookup(x, col(3));

// stations of the body shrunk by off: width and height reduced by off, also
// taking the neighbours at x +- off into account so the wall stays ~off thick
// where the body changes quickly along X (nose, rear)
function inner_stations(off) = [
    for (s = stations)
        let (x  = s[0],
             w  = min(w_at(x - off), w_at(x), w_at(x + off)) - off,
             zt = min(top_at(x - off), top_at(x), top_at(x + off)) - off)
        if (w > 1 && zt - s[2] > 1) [x, w, s[2], zt]];

// inside of the shell (off = wall_t), open to below the base plane;
// rear = false: not closed by the rear bevel (runs out through the back)
module cavity(off, rear = true) {
    difference() {
        loft(inner_stations(off), drop = 30);
        if (rear) bevel_cut(off * sqrt(2));
        nose_chamfer_cut(off * sqrt(2));
    }
}

// slab between the outer bevel plane and the plane moved inward by d
module rear_zone(d) {
    intersection() {
        cockpit_solid();
        bevel_cut(d);
    }
}

// half width of the shrunk section at (x, z)
function inner_hw(off, x, z) =
    let (st = inner_stations(off),
         w  = lookup(x, [for (s = st) [s[0], s[1]]]),
         z0 = lookup(x, [for (s = st) [s[0], s[2]]]),
         zt = lookup(x, [for (s = st) [s[0], s[3]]]))
    w * pow(1 - pow((z - z0) / (zt - z0), n), 1 / n);

module snap_spheres(r_add = 0) {
    z = base_z + floor_t / 2;
    for (x = snap_x, s = [-1, 1]) {
        y = inner_hw(wall_t, x, z) + snap_depth - snap_r;
        translate([x, s * y, z]) sphere(r = snap_r + r_add, $fn = 24);
    }
}

module shell() {
    difference() {
        cockpit_solid();
        cavity(wall_t, rear = false);
        bevel_cut(wall_t + clearance);   // rear wall belongs to the floor
        if (nose_tab_mode != "split" && show_nose_tab) nose_low_tab(clearance);   // tab pocket
        translate([-50, -100, base_z - 100]) cube([500, 200, 100]);  // below base
        if (snaps) snap_spheres(0.15);
    }
}

// everything that hangs below the base plane (the body itself sits on it),
// plus its overlap with the floor plate
module below_base() {
    intersection() {
        union() {
            difference() {
                union() {
                    if (show_keel)      keel();
                    if (show_cross_rib) cross_rib();
                }
                bevel_cut();
                nose_chamfer_cut();
            }
            if (show_nose_tab && nose_tab_mode != "separate") nose_tab();
        }
        union() {
            translate([-50, -100, base_z - 100]) cube([500, 200, 100]);
            // reach up into the floor plate so the parts fuse with it
            intersection() {
                cavity(wall_t + clearance, rear = false);
                translate([floor_front_x(), -100, base_z - 1]) cube([500, 200, floor_t + 1]);
            }
        }
    }
}

// x where the cavity's nose chamfer plane (moved inward by (wall_t+clearance)
// * sqrt(2), see cavity()) crosses the base plane
function floor_front_x() =
    nose_chamfer_x + (wall_t + clearance) * sqrt(2) / sin(nose_chamfer_angle);

module floor_plate() {
    union() {
        intersection() {   // plate inside the shell opening
            cockpit_solid();
            cavity(wall_t + clearance, rear = false);
            // vertical front edge where the shell's inner nose chamfer meets the
            // base plane, so the plate can be pushed in straight from below
            translate([floor_front_x(), -100, base_z]) cube([500, 200, floor_t]);
        }
        intersection() {   // 45 deg rear end wall
            rear_zone(wall_t);
            translate([-50, -100, base_z]) cube([500, 200, 100]);
        }
        if (rear_lip) intersection() {   // lip reaching into the shell
            cockpit_solid();
            difference() {
                cavity(wall_t + clearance, rear = false);
                cavity(wall_t + clearance + rear_lip_t, rear = false);
            }
            bevel_cut(wall_t + rear_lip_len);
            translate([-50, -100, base_z]) cube([500, 200, 100]);
        }
        below_base();
        if (nose_tab_mode == "floor" && show_nose_tab) difference() {
            nose_low_tab();
            // keep the mounting floor flat where the tab reaches into the cavity
            intersection() {
                cavity(wall_t, rear = false);
                translate([-50, -100, base_z + floor_t]) cube([500, 200, 100]);
            }
        }
        if (snaps) intersection() {   // keep the bumps' inner halves inside the plate
            snap_spheres();
            translate([-50, -100, base_z]) cube([500, 200, floor_t]);
        }
        if (nose_tab_mode == "separate" && show_nose_tab) difference() {
            tongue();
            if (tab_pin) tab_pin_hole();
        }
    }
}

// ---------------------------------------------------------------- separate tab
function tongue_hw() = 9 - tab_side_wall - clearance;

// floor extension reaching forward into the tab's slot
module tongue() {
    translate([tongue_x0, -tongue_hw(), base_z])
        cube([floor_front_x() + 0.5 - tongue_x0, 2 * tongue_hw(), tongue_t]);
}

module tab_pin_hole() {
    translate([tab_pin_x, 0, -1]) cylinder(d = tab_pin_d, h = 40, $fn = 16);
}

module nose_tab_part() {
    difference() {
        intersection() {
            nose_low_tab();
            // ends just in front of the floor plate
            translate([-50, -100, -50]) cube([50 + floor_front_x() - clearance, 200, 100]);
        }
        // slot for the tongue, open to the back
        translate([tongue_x0 - clearance, -tongue_hw() - clearance, base_z - clearance])
            cube([100, 2 * (tongue_hw() + clearance), tongue_t + 2 * clearance]);
        if (tab_pin) tab_pin_hole();
    }
}

// ---------------------------------------------------------------- PCB bosses
include <plane_pcb_mounts.generated.scad>

module floor_full() {
    if (pcb_mount)
        pcb_add_mounts(pos = [pcb_pos[0], pcb_pos[1], base_z + floor_t], rot = pcb_rot,
                       ghost = false) floor_plate();
    else floor_plate();
}

// ---------------------------------------------------------------- segments
module x_slab(a, b) { translate([a, -100, -100]) cube([b - a, 200, 300]); }

function seg_bounds(cuts, i) = let (c = concat([-50], cuts, [500])) [c[i - 1], c[i]];

// section of cavity(off) at x as a station [x, w, z0, top]
function cavity_sec(off, x) =
    let (st = inner_stations(off))
    [x, lookup(x, [for (s = st) [s[0], s[1]]]), lookup(x, [for (s = st) [s[0], s[2]]]),
        lookup(x, [for (s = st) [s[0], s[3]]])];

// sleeve at the shell cut x: fused to the segment in front of the cut, reaching
// sleeve_len into the next one with the smallest section found over that length
module shell_sleeve(x) {
    o  = wall_t + clearance;
    a  = cavity_sec(o, x);
    b  = cavity_sec(o, x + sleeve_len);
    w  = min(a[1], b[1]);
    zt = min(a[3], b[3]);
    z0 = a[2];
    intersection() {
        difference() {
            union() {
                // reaches 0.1 mm into the wall so it fuses as a volume
                intersection() { cavity(wall_t - 0.1, rear = false); x_slab(x - sleeve_len, x); }
                // starts 0.5 mm inside the band so the two overlap as volumes
                loft([[x - 0.5, w, z0, zt], [x + sleeve_len, w, z0, zt]]);
            }
            loft([[x - sleeve_len - 1, w - sleeve_t, z0, zt - sleeve_t],
                  [x + sleeve_len + 1, w - sleeve_t, z0, zt - sleeve_t]]);
        }
        // above the floor plate so the floor still slides in from below
        translate([-50, -100, base_z + floor_t + clearance]) cube([500, 200, 100]);
    }
}

module shell_segment(i) {
    n = len(shell_cuts) + 1;
    r = seg_bounds(shell_cuts, i);
    union() {
        intersection() { shell(); x_slab(r[0], r[1]); }
        if (i < n) shell_sleeve(r[1]);
    }
}

module dovetail_2d(x, grow = 0) {
    for (y = dovetail_y) translate([x, y]) offset(delta = grow)
        polygon([[-1, -dovetail_neck / 2], [dovetail_len, -dovetail_head / 2],
                 [dovetail_len, dovetail_head / 2], [-1, dovetail_neck / 2]]);
}

module floor_segment(i) {
    n = len(floor_cuts) + 1;
    r = seg_bounds(floor_cuts, i);
    difference() {
        union() {
            intersection() { floor_full(); x_slab(r[0], r[1]); }
            if (i < n) intersection() {   // dovetails into the next segment
                floor_plate();
                translate([0, 0, base_z]) linear_extrude(floor_t) dovetail_2d(r[1]);
            }
        }
        if (i > 1)   // sockets for the dovetails of the previous segment
            translate([0, 0, base_z - 0.01]) linear_extrude(floor_t + 0.02)
                dovetail_2d(r[0], dovetail_clearance);
    }
}

// lowest point of the floor (things hanging below the base plane)
function floor_lowest() =
    show_cross_rib ? 1 : show_keel ? 2.5 :
    (show_nose_tab && nose_tab_mode != "separate") ? 3.5 : base_z;

module shell_placed() {
    r = seg_bounds(shell_cuts, max(segment, 1));
    if (print_orientation)
        translate([segment > 0 ? -max(r[0], 0) : 0, 0, -base_z])
            if (segment > 0) shell_segment(segment); else shell();
    else if (segment > 0) shell_segment(segment); else shell();
}

module floor_placed() {
    r = seg_bounds(floor_cuts, max(segment, 1));
    if (print_orientation)
        translate([segment > 0 ? -max(r[0], 0) : 0, 0, -floor_lowest()])
            if (segment > 0) floor_segment(segment); else floor_full();
    else if (segment > 0) floor_segment(segment); else floor_full();
}

module tab_placed() {
    if (print_orientation) translate([0, 0, -3.5]) nose_tab_part();   // bottom on z = 0
    else nose_tab_part();
}

with_tab = nose_tab_mode == "separate" && show_nose_tab;

if (part == "solid")     cockpit_solid();
if (part == "shell")     shell_placed();
if (part == "floor")     floor_placed();
if (part == "tab" && with_tab) tab_placed();
if (part == "assembly") {
    color("lightgray", 0.6) shell(); color("orange") floor_full();
    if (with_tab) color("steelblue") nose_tab_part();
    if (pcb_mount) translate([pcb_pos[0], pcb_pos[1], base_z + floor_t]) rotate([0, 0, pcb_rot])
        color("green", 0.5) pcb_ghost();
}
if (part == "exploded") {   // all print segments, pulled apart
    for (i = [1 : len(shell_cuts) + 1])
        translate([20 * (i - 1), 0, 60]) color("lightgray") shell_segment(i);
    for (i = [1 : len(floor_cuts) + 1])
        translate([20 * (i - 1), 0, 0]) color("orange") floor_segment(i);
    if (with_tab) translate([-30, 0, -15]) color("steelblue") nose_tab_part();
}
// segment counts for the Makefile
if (part == "info")
    echo(str("SEGMENTS ", len(shell_cuts) + 1, " ", len(floor_cuts) + 1, " TAB ", with_tab ? 1 : 0));

if (show_scan)
    %import("model_prep/cleaned/cockpit_clean.stl");
