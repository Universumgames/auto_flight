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
// Built version (for electronics inside), select with `part`:
//   floor     flat mounting plate (top face z = base_z + floor_t) with the
//             45 deg rear end wall, the PCB heat-insert bosses and arches
//             (formers) standing on it. The arches' outer edge is the inside
//             of the skin, they give the skin its shape.
//   skin      the canopy as flat panels, skin_t thick (one layer), printed
//             flat on the bed and bent over the arches. Each panel is the
//             unrolled body surface: exact across (arc length of every
//             cross-section), along X it follows the length of the surface
//             lines, so it wraps on without stretching. Neighbouring panels
//             simply overlap by skin_overlap (glue the lap onto the arch that
//             sits under every seam). A small notch marks the top centre line
//             at both ends of every panel.
//   cap       the nose (too pointed for a bent skin), printed solid; it sits
//             on the front of the floor plate, its rear end is recessed by
//             skin_t so the first panel laps on flush.
//   tab       (nose_tab_mode = "separate") the nose tab as its own part with a
//             slot; a tongue at the front of the floor slides into it, so the
//             floor has a flat bottom; lock it with 1.75 mm filament through
//             the pin hole.
//
// Print segments (Bambu A1 mini, 180 mm cube): the floor is cut along X at
// floor_cuts with dovetails across the width (glue them), the skin is split
// into panels at skin_cuts. Select one with `segment` (0 = whole part).
// `make stl` exports every piece in print orientation to stl/.
//
// Assembly: tab onto the tongue; glue the floor segments; glue the cap onto
// the plate front; wrap the panels front to back, glue along the plate edges,
// arches, rear wall and the laps.

/* [Part] */
// "solid" = original one-piece clone, "assembly", "exploded", "floor", "skin",
// "cap", "tab" (only with nose_tab_mode = "separate")
part = "exploded";
// segment of "floor" / "skin" to render: 0 = whole part, 1..n = print segment
segment = 0;
// print orientation: skin panels flat on z = 0, cap and tab bottom on z = 0;
// the floor stays upright (arches, rear wall, PCB bosses on top), it needs
// supports under anything below its base (pin halves in "split"/"floor" mode,
// cross rib, keel)
print_orientation = true;

/* [Skin] */
skin_t       = 0.2;    // panel thickness (one 0.2 mm layer)
skin_overlap = 10;     // lap length at the seams and onto the cap
skin_cuts    = [120, 265];   // panel seams along X (put an arch under each)
skin_dx      = 2;      // sampling step along X for the unrolled outline
skin_notch   = 1.5;    // centre line notch size (0 = none)

/* [Arches] */
arch_x    = [45, 80, 120, 160, 265, 300];   // positions, kept clear of the PCB
arch_t    = 2.4;       // thickness along X (glue face for the skin)
arch_w    = 3.0;       // band width (inward from the skin)
// top of the inner opening (the floor prints upright, arches standing):
//   "bridge"   follows the curve while it is steeper than 45 deg, then a flat
//              bridge across, eased into the sides by arch_fillet (no
//              supports, lightest printable option; a curved top can't stay
//              inside the dome and above 45 deg, so a short flat centre stays)
//   "pointed"  two 45 deg lines from the top (no bridge, but much heavier)
//   "round"    plain round opening (flat overhang at the top)
arch_top = "bridge";
// radius easing the reinforcement into the sides (capped at 0.45 x the
// opening half width); the upper ~0.7 x radius of each fillet is a shallow
// curved overhang that runs into the bridge, 0 = sharp corners
arch_fillet = 30;

/* [Floor and cap] */
wall_t      = 2.0;    // cap wall around the floor plate pocket, rear wall
floor_t     = 3.0;    // floor plate thickness above the base plane
clearance   = 0.2;    // fit clearance (cap pocket, tab slot)
nose_cap_x  = 40;     // the cap covers x < nose_cap_x
// nose tab:
//   "split"    split at the base plane, top half on the cap, bottom on the floor
//   "floor"    the whole tab on the floor, the cap gets a pocket for it
//   "separate" own part with a slot for a tongue on the floor (flat floor bottom)
nose_tab_mode = "separate";
tongue_x0   = 10;     // front end of the floor tongue (inside the tab)
tongue_t    = 2.0;    // tongue thickness (from the base plane up)
tab_side_wall = 2.0;  // tab wall beside the slot
tab_pin     = true;   // vertical hole through tab + tongue for a filament pin
tab_pin_d   = 1.9;    // hole diameter (1.75 mm filament)
tab_pin_x   = 18;

/* [Floor segments] */
floor_cuts  = [130, 275];    // X positions where the floor is cut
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
// cable opening through the plate in front of the board (between the floor
// joint at x = 130 and the board's front bosses), centred across the plate
cable_cutout   = true;
cable_cutout_x = [141, 165];   // x range
cable_cutout_w = 60;           // width across (plate is ~88 mm wide there)
cable_cutout_r = 5;            // corner radius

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


// ---------------------------------------------------------------- helpers
function col(i) = [for (s = stations) [s[0], s[i]]];
function w_at(x)   = lookup(x, col(1));
function z0_at(x)  = lookup(x, col(2));
function top_at(x) = lookup(x, col(3));
function st_at(x)  = [x, w_at(x), z0_at(x), top_at(x)];

function cumsum(v) = [for (i = 0, s = 0; i <= len(v); s = s + (i < len(v) ? v[i] : 0), i = i + 1) s];

module x_slab(a, b) { translate([a, -100, -100]) cube([b - a, 200, 300]); }
module above(z)     { translate([-50, -100, z]) cube([500, 200, 200]); }

function seg_bounds(cuts, i) = let (c = concat([-50], cuts, [500])) [c[i - 1], c[i]];

// stations of the body shrunk by off: width and height reduced by off, also
// taking the neighbours at x +- off into account so the wall stays ~off thick
// where the body changes quickly along X (nose, rear)
function inner_stations(off) = [
    for (s = stations)
        let (x  = s[0],
             w  = min(w_at(x - off), w_at(x), w_at(x + off)) - off,
             zt = min(top_at(x - off), top_at(x), top_at(x + off)) - off)
        if (w > 1 && zt - s[2] > 1) [x, w, s[2], zt]];

// section of inner_stations(off) at x as a station [x, w, z0, top]
function cavity_sec(off, x) =
    let (st = inner_stations(off))
    [x, lookup(x, [for (s = st) [s[0], s[1]]]), lookup(x, [for (s = st) [s[0], s[2]]]),
        lookup(x, [for (s = st) [s[0], s[3]]])];

// body shrunk by off, open to below the base plane;
// rear = false: not closed by the rear bevel (runs out through the back)
module cavity(off, rear = true) {
    difference() {
        loft(inner_stations(off), drop = 30);
        if (rear) bevel_cut(off * sqrt(2));
        nose_chamfer_cut(off * sqrt(2));
    }
}

// the inside of the skin (the body shrunk by skin_t)
module skin_inner() { cavity(skin_t, rear = false); }

// slab between the outer bevel plane and the plane moved inward by d
module rear_zone(d) {
    intersection() {
        cockpit_solid();
        bevel_cut(d);
    }
}

// ---------------------------------------------------------------- floor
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
                plate_outline();
                translate([-50, -100, base_z - 1]) cube([500, 200, floor_t + 1]);
            }
        }
    }
}

// x where the cap pocket's nose chamfer plane (moved inward by
// (wall_t + clearance) * sqrt(2), see cavity()) crosses the base plane
function floor_front_x() =
    nose_chamfer_x + (wall_t + clearance) * sqrt(2) / sin(nose_chamfer_angle);

// plan shape of the plate (as a tall prism-like volume): inside the cap pocket
// in front of nose_cap_x, right under the skin behind it
module plate_outline() {
    intersection() {
        cockpit_solid();
        union() {
            intersection() {
                cavity(wall_t + clearance, rear = false);
                x_slab(floor_front_x(), nose_cap_x + clearance + 0.5);
            }
            intersection() { skin_inner(); x_slab(nose_cap_x + clearance, 500); }
        }
    }
}

// one arch: outer edge = inside of the skin (smallest section over its
// thickness), band arch_w wide, top of the opening per arch_top
function sec2d(s) = [for (p = section(s)) [p[1], p[2]]];

module arch(x) {
    a  = cavity_sec(skin_t, x - arch_t / 2);
    b  = cavity_sec(skin_t, x + arch_t / 2);
    // 0.05 mm inside the skin so it never coincides with the plate edge
    so = [x, min(a[1], b[1]) - 0.05, max(a[2], b[2]), min(a[3], b[3]) - 0.05];
    si = [x, so[1] - arch_w, so[2], so[3] - arch_w];
    pin = sec2d(si);
    // where the opening's slope reaches 45 deg: maximum of z + |y|
    k  = [for (p = pin) p[1] + abs(p[0])];
    zb = pin[search(max(k), k)[0]][1];
    intersection() {
        translate([x - arch_t / 2, 0, 0]) rotate([90, 0, 90]) linear_extrude(arch_t)
            difference() {
                polygon(sec2d(so));
                // rounds the corners where the top meets the sides; the
                // opening reaches far below the plate so only those corners
                // are affected
                fr = arch_top == "round" ? 0 : min(arch_fillet, 0.45 * si[1]);
                offset(r = fr, $fn = 48) offset(delta = -fr) intersection() {
                    polygon(concat(pin, [[-si[1], si[2] - 40], [si[1], si[2] - 40]]));
                    if (arch_top == "bridge")
                        translate([-300, -300]) square([600, zb + 300]);
                    if (arch_top == "pointed")
                        polygon([[-300, si[3] - 300], [0, si[3]], [300, si[3] - 300]]);
                }
            }
        cockpit_solid();
        above(base_z + 1);   // foot inside the plate (fuses cleanly)
    }
}

module floor_plate() {
    union() {
        intersection() {   // the plate
            plate_outline();
            translate([-50, -100, base_z]) cube([500, 200, floor_t]);
        }
        intersection() {   // 45 deg rear end wall, the skin ends on its edge
            rear_zone(wall_t);
            skin_inner();
            above(base_z);
        }
        for (x = arch_x) arch(x);
        below_base();
        if (nose_tab_mode == "floor" && show_nose_tab) difference() {
            nose_low_tab();
            // keep the mounting floor flat where the tab reaches into the cap pocket
            intersection() {
                cavity(wall_t, rear = false);
                above(base_z + floor_t);
            }
        }
        if (nose_tab_mode == "separate" && show_nose_tab) difference() {
            tongue();
            if (tab_pin) tab_pin_hole();
        }
    }
}

// ---------------------------------------------------------------- nose cap
module nose_cap() {
    lap0 = nose_cap_x - skin_overlap;
    difference() {
        intersection() {
            union() {
                intersection() { cockpit_solid(); x_slab(-50, lap0); }
                // lap zone: recessed by skin_t so the first panel lies flush
                intersection() { cockpit_solid(); skin_inner(); x_slab(lap0 - 1, nose_cap_x); }
            }
            above(base_z);
        }
        // pocket for the front of the floor plate
        intersection() {
            cavity(wall_t, rear = false);
            translate([-50, -100, base_z - 1]) cube([500, 200, floor_t + clearance + 1]);
        }
        if (nose_tab_mode != "split" && show_nose_tab) nose_low_tab(clearance);   // tab pocket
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

// ---------------------------------------------------------------- skin
// lower edge of the skin at x: base plane, rear bevel, nose chamfer
function z_min(x) = max(base_z, x - bevel_x0,
                        base_z + (nose_chamfer_x - x) * tan(nose_chamfer_angle));

function n_panels() = len(skin_cuts) + 1;

// x range of panel i (with the laps)
function skin_bounds(i) = [
    i == 1 ? nose_cap_x - skin_overlap : skin_cuts[i - 2] - skin_overlap / 2,
    i == n_panels() ? stations[len(stations) - 1][0] : skin_cuts[i - 1] + skin_overlap / 2];

// unrolled outline of panel i in the plane: u along the body (length of each
// surface line of constant section index), v across (arc length from the top)
function skin_outline(i) =
    let (r  = skin_bounds(i),
         K  = ceil((r[1] - r[0]) / skin_dx),
         xs = [for (k = [0 : K]) let (x = r[0] + (r[1] - r[0]) * k / K)
                   if (top_at(x) - z_min(x) > 0.2) x],
         m  = len(xs),
         P  = [for (x = xs) section(st_at(x))],
         D  = [for (k = [0 : m - 2]) [for (j = [0 : seg]) norm(P[k + 1][j] - P[k][j])]],
         U  = [for (k = 0, u = [for (j = [0 : seg]) 0]; k < m;
                    u = k < m - 1 ? u + D[k] : u, k = k + 1) u],
         V  = [for (k = [0 : m - 1])
                   let (s = cumsum([for (j = [0 : seg - 1]) norm(P[k][j + 1] - P[k][j])]))
                   [for (j = [0 : seg]) s[j] - s[seg] / 2]],
         // right-hand edge point of every row: where the section crosses z_min
         E  = [for (k = [0 : m - 1])
                   let (zm = z_min(xs[k]),
                        j  = [for (q = [0 : seg / 2]) if (P[k][q][2] >= zm) q][0],
                        t  = j == 0 ? 1 : (zm - P[k][j - 1][2]) / (P[k][j][2] - P[k][j - 1][2]),
                        a  = j == 0 ? 0 : j - 1)
                   [[U[k][a] + t * (U[k][j] - U[k][a]), V[k][a] + t * (V[k][j] - V[k][a])], j]],
         jl = E[m - 1][1],
         back = [for (j = [jl == 0 ? 1 : jl : seg - (jl == 0 ? 1 : jl)]) [U[m - 1][j], V[m - 1][j]]])
    [concat([for (k = [0 : m - 1]) E[k][0]], back,
            [for (k = [m - 1 : -1 : 0]) [E[k][0][0], -E[k][0][1]]]),
     U[m - 1][seg / 2]];   // length of the top centre line

module skin_flat(i) {
    o = skin_outline(i);
    linear_extrude(skin_t) difference() {
        polygon(o[0]);
        if (skin_notch > 0) for (u = [0, o[1]])
            translate([u, 0]) rotate(45) square(skin_notch, center = true);
    }
}

// the panel wrapped onto the body (for the assembly views)
module skin_3d(i) {
    r = skin_bounds(i);
    difference() {
        intersection() { cockpit_solid(); x_slab(r[0], r[1]); above(base_z); }
        skin_inner();
        bevel_cut();
    }
}

// ---------------------------------------------------------------- PCB bosses
include <plane_pcb_mounts.generated.scad>

module floor_with_mounts() {
    if (pcb_mount)
        pcb_add_mounts(pos = [pcb_pos[0], pcb_pos[1], base_z + floor_t], rot = pcb_rot,
                       plate_t = floor_t, ghost = false) floor_plate();
    else floor_plate();
}

// round both convex and concave corners of a 2D shape by r
module round2d(r) {
    offset(r = r, $fn = 32) offset(delta = -r)
        offset(r = -r, $fn = 32) offset(delta = r) children();
}

module floor_full() {
    difference() {
        floor_with_mounts();
        if (cable_cutout)
            translate([0, 0, base_z - 1]) linear_extrude(floor_t + 1.01)
                round2d(cable_cutout_r)
                    translate([cable_cutout_x[0], -cable_cutout_w / 2])
                        square([cable_cutout_x[1] - cable_cutout_x[0], cable_cutout_w]);
    }
}

// ---------------------------------------------------------------- floor segments
module dovetail_2d(x, grow = 0) {
    for (y = dovetail_y) translate([x, y]) offset(delta = grow)
        polygon([[-1, -dovetail_neck / 2], [dovetail_len, -dovetail_head / 2],
                 [dovetail_len, dovetail_head / 2], [-1, dovetail_neck / 2]]);
}

module floor_segment(i) {
    nseg = len(floor_cuts) + 1;
    r = seg_bounds(floor_cuts, i);
    difference() {
        union() {
            intersection() { floor_full(); x_slab(r[0], r[1]); }
            if (i < nseg) intersection() {   // dovetails into the next segment
                plate_outline();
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

// ---------------------------------------------------------------- placement
module skin_placed() {
    if (print_orientation) {
        if (segment > 0) skin_flat(segment);
        else for (i = [1 : n_panels()]) translate([0, 170 * (i - 1), 0]) skin_flat(i);
    } else {
        if (segment > 0) skin_3d(segment);
        else for (i = [1 : n_panels()]) skin_3d(i);
    }
}

module floor_placed() {
    r = seg_bounds(floor_cuts, max(segment, 1));
    if (print_orientation)
        translate([segment > 0 ? -max(r[0], 0) : 0, 0, -floor_lowest()])
            if (segment > 0) floor_segment(segment); else floor_full();
    else if (segment > 0) floor_segment(segment); else floor_full();
}

module cap_placed() {
    if (print_orientation) translate([0, 0, -base_z]) nose_cap(); else nose_cap();
}

module tab_placed() {
    if (print_orientation) translate([0, 0, -3.5]) nose_tab_part();   // bottom on z = 0
    else nose_tab_part();
}

with_tab = nose_tab_mode == "separate" && show_nose_tab;

if (part == "solid") cockpit_solid();
if (part == "floor") floor_placed();
if (part == "skin")  skin_placed();
if (part == "cap")   cap_placed();
if (part == "tab" && with_tab) tab_placed();
if (part == "assembly") {
    color("orange") floor_full();
    color("tan") nose_cap();
    for (i = [1 : n_panels()]) color(i % 2 ? "lightgray" : "silver", 0.5) skin_3d(i);
    if (with_tab) color("steelblue") nose_tab_part();
    if (pcb_mount) translate([pcb_pos[0], pcb_pos[1], base_z + floor_t]) rotate([0, 0, pcb_rot])
        color("green", 0.5) pcb_ghost();
}
if (part == "exploded") {   // floor segments, cap, tab; skin panels wrapped above
    for (i = [1 : len(floor_cuts) + 1])
        translate([20 * (i - 1), 0, 0]) color("orange") floor_segment(i);
    translate([-20, 0, 30]) color("tan") nose_cap();
    for (i = [1 : n_panels()])
        translate([20 * (i - 1), 0, 40]) color("lightgray", 0.6) skin_3d(i);
    if (with_tab) translate([-40, 0, -15]) color("steelblue") nose_tab_part();
}
// piece counts for the Makefile
if (part == "info")
    echo(str("SEGMENTS ", n_panels(), " ", len(floor_cuts) + 1, " TAB ", with_tab ? 1 : 0));

if (show_scan)
    %import("model_prep/cleaned/cockpit_clean.stl");
