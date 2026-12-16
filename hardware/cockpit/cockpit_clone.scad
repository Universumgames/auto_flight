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
//   On the aircraft the nose tab end (X = 0) points to the TAIL, the 45 deg end
//   to the aircraft's nose ("front"/"nose"/"rear" in this file mean the part)
//   Z  up, the flat inner/mounting face lies at Z ~ 9, the keel and nose tab
//      hang below it
//
// Features:
//   body      lofted superellipse sections (stations table below)
//   bevel     45 deg rear end face, plane z = x - 317
//   nose_tab  locating pin at the front, X 0..~40
//   nose chamfer  beside the pin the front underside rises at 45 deg as a
//             cone (round seen from above)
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
// "cap", "tab" (only with nose_tab_mode = "separate"), "pcb" (board model)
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
skin_cuts    = [118, 221];   // panel seams along X (put an arch under each)
skin_dx      = 2;      // sampling step along X for the unrolled outline
skin_notch   = 1.5;    // centre line notch size (0 = none)

/* [Arches] */
arch_x    = [52, 85, 118, 221, 262, 303];   // positions, kept clear of the PCB
arch_t    = 3.0;       // thickness along X (glue face for the skin)
arch_w    = 4.0;       // band width (inward from the skin)
// top of the inner opening (the floor prints upright, arches standing):
//   "bridge"   follows the curve while it is steeper than arch_crown_angle, then a flat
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
// "bridge": the opening follows the curve until it is this flat (degrees from
// horizontal), then bridges across. 45 = no steep overhang but a heavy crown,
// smaller = lighter crown with a steeper overhang (35 saves ~3 g in total)
arch_crown_angle = 35;

/* [Floor and cap] */
wall_t      = 2.0;    // cap wall around the floor plate pocket
floor_t     = 3.0;    // floor plate thickness above the base plane
clearance   = 0.2;    // fit clearance (cap pocket, tab slot)
nose_cap_x  = 47;     // the cap covers x < nose_cap_x
// nose tab:
//   "split"    split at the base plane, top half on the cap, bottom on the floor
//   "floor"    the whole tab on the floor, the cap gets a pocket for it
//   "separate" own part with a slot for a tongue on the floor (flat floor bottom)
nose_tab_mode = "separate";
tongue_x0   = 10;     // front end of the floor tongue (inside the tab)
tongue_t    = 2.0;    // tongue thickness (from the base plane up)
tab_side_wall = 2.0;  // tab wall beside the slot
tab_pin     = true;   // vertical hole through cap + tab + tongue for a filament pin
tab_pin_d   = 1.9;    // hole diameter (1.75 mm filament)
tab_pin_x   = 18;
// nose tab size (measured on the real part)
tab_len     = 11;     // how far it sticks out in front of the nose overhang
                      // (the top edge of the 45 deg chamfer face)
tab_h       = 10;     // height (bottom at tab_z0)
tab_w       = 18;     // width
tab_drop    = 4;      // its flat underside lies this far below the base plane
tab_flat    = 26;     // length of the flat underside from the tab front
tab_taper   = 13;     // behind it the underside rises back to the base plane
                      // within this length (this wedge lies under the floor
                      // plate, it belongs to the tab part)
tab_tip_drop = 1.5;   // the top is this much lower at the front tip (slight
                      // slope down from the nose overhang to the tip)

/* [Cross rib bracket] */
// separate glue-on bracket for the underside of floor 2 (like the scan's
// cross rib): seen from the front a bar across with a leg at each end.
// Slit-shaped pins on its top face reach up through matching slots in the
// floor plate (flush with its top), so it is located and glued in the slots.
bracket_w     = 75;    // outside width (across the plane)
bracket_h     = 9;     // total height below the floor (keep under 10)
bracket_arm   = 21;    // width of each leg
bracket_len   = 18;    // length along the plane
bracket_bar_t = 4;     // thickness of the bar between the legs
bracket_r     = 1.5;   // rounding of the outer edges
// position: its centre this far in front of the rear bend (where the 45 deg
// rear bevel starts, x ~ 327.6), measured on the real part
bracket_from_rear = 115;
bracket_pins  = true;
bracket_pin_y = [-22, 0, 22];  // pin positions across (clear of the PCB bosses)
bracket_pin_w = 2.4;   // pin width across; along X it runs the full bracket_len
bracket_pin_h = floor_t - 0.2;   // pin height (ends just under the plate top)
bracket_pin_clear = 0.15;  // slot clearance per side

/* [Antennas] */
// LoRa: SMA bulkhead (threaded antenna connector) through the arch at
// lora_arch, hole along X. The antenna screws on behind it and points away
// from the board (lora_dir = +1; -1 = toward the nose tab), the pigtail goes
// back to the board. Arches the antenna passes get a notch.
lora_mount   = true;
lora_arch    = 221;    // arch it goes through (one of arch_x)
lora_dir     = 1;      // +1 = away from the nose tab, -1 = toward it
lora_y       = 28;     // beside the Heltec, over the strip of the board without parts
lora_z       = 26;     // hole centre height (the antenna passes under the crown of
                       // the next arch, so that needs no notch)
lora_hole_d  = 6.5;    // 6.2 mm thread + clearance (as the base station case)
lora_pad_d   = 14;     // pad around the hole (nut / washer face)
lora_pad_t   = 4;      // pad thickness along X (= thread grip)
lora_pillar_w = 8;     // pillar that carries the pad, from the plate to the arch crown
lora_ant_d   = 10;     // antenna diameter (notches, preview)
lora_ant_len = 64;     // antenna incl. its SMA nut, from the pad face (56 + 8)
lora_notch_clear = 1.5;   // notch clearance around the antenna
// GPS: cradle on the floor plate for a ceramic block antenna on a cable,
// lying flat. Open at the cable end; fix it with a drop of glue or tape.
gps_mount    = false;
gps_x        = 95;     // block centre (between two arches,
gps_y        = 0;      // on the other side of the board than the LoRa antenna)
gps_rot      = 90;     // 0 = long side along X; 90 = across, cable end at +y
gps_size     = [19, 6, 6];   // block length, width, height
gps_clear    = 0.3;    // fit clearance per side
gps_wall     = 1.6;    // cradle wall thickness
gps_wall_h   = 4;      // wall height above the plate

/* [Floor segments] */
floor_cuts  = [108, 227];    // X positions where the floor is cut
dovetail_y  = [-25, 0, 25];  // dovetail positions across the floor
dovetail_neck = 8;
dovetail_head = 12;
dovetail_len  = 8;
dovetail_clearance = 0.15;

/* [Floor windows] */
// openings that turn the plate into a light frame (they also pass the cables).
// The plate stays solid under arches, bosses, bracket, floor joints and
// the GPS cradle
floor_windows = true;
window_edge   = 8;     // band along the skin (glue face)
window_spar   = 7;     // spar along the centre line
window_rib    = 7;     // ribs across, under every arch and at window_rib_x
window_rib_x  = [127, 141, 176];   // extra ribs (carry the PCB bosses)
window_r      = 5;     // corner radius
rear_wall_t   = 1.2;   // thickness of the 45 deg rear end wall

/* [PCB] */
// heat-insert bosses for the plane PCB (plane_pcb_mounts.generated.scad,
// regenerate with `make mounts`)
pcb_mount = true;
// as close to the nose tab as the canopy allows: the corner of the magnetometer
// module has ~0.5 mm to the skin; the sideways offset balances the two sides
pcb_pos   = [169, 2.25];   // board centre on the floor
pcb_rot   = 90;        // rotation about Z (90 = LoRa end away from the tab); the
                       // firmware's sensor axes depend on it: Gyroscope.cpp,
                       // Magnetometer.cpp
// height of the bosses = gap below the board (its pins stick out ~1.8 mm). Low, as
// the canopy gets narrower upward: every mm lower lets the board sit ~6 mm closer
// to the nose tab. The insert holes go through the plate (plate + boss = 6 mm, the
// insert length).
pcb_boss  = 3;
// populated board in the assembly views (`make pcb3d` exports it from KiCad),
// otherwise a flat outline
show_pcb_model = true;
pcb_model_file = "stl/plane_pcb.stl";
// extra rectangular cable openings through the plate, centred across it (off:
// the floor windows do this job)
cable_cutout   = false;
cable_cutout_x = [[110, 126]];   // x ranges
cable_cutout_w = 60;           // width across (plate is ~88 mm wide there)
cable_cutout_r = 5;            // corner radius

/* [Features] */
show_body      = true;
show_nose_tab  = true;
show_keel      = false;
show_cross_rib = false;  // built-in rib; the glue-on part = "bracket" replaces it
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
tab_z0 = base_z - tab_drop;   // bottom of the nose tab (see tab_drop)
// overall width at the widest point (scan: 92.4)
width_max     = 94;
// width at the rear bend, where the 45 deg bevel meets the base (scan: ~78)
rear_width    = 73;
// height of the highest point (x ~ 210) above the base plane (scan: 53.2)
height_max    = 50;
rear_taper_x0 = 250;   // the rear narrowing starts here
// underside width at the front, where the arc of the nose chamfer meets the
// sides (x = nose_chamfer_x + nose_arc_depth)
front_width    = 60;
// height of the top above the base at that front bend (scan: ~19.2 after
// height_max scaling)
front_height   = 20;
// height of the 45 deg nose chamfer face (the overhang) above the base edge
// at the centre line (scan: ~13.9)
nose_overhang  = 16;
front_taper_x0 = 55;   // the front widening / raising starts here
// length of the 45 deg rear bevel face along the centre line (scan: ~41.6)
bevel_len     = 35;
rear_top_x0   = 290;   // the top starts to be lowered here (a station x)
// front underside chamfer beside the pin: part of an upright cone (round seen
// from above, nose_chamfer_angle seen from the side). On the centre line it
// meets the base plane at x = nose_chamfer_x; its base circle has radius
// nose_cone_r, derived from front_width and nose_arc_depth
nose_chamfer_angle = 55;
nose_chamfer_x     = 24;
// how far behind the centre line bend (nose_chamfer_x) the arc meets the
// sides, 0 = straight edge across; sets the cone radius
nose_arc_depth     = 0;
nose_cone_r = nose_arc_depth <= 0 ? 0
    : (pow(nose_arc_depth, 2) + pow(front_width / 2, 2)) / (2 * nose_arc_depth);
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
// The widths are corrected to the real part by `stations` below
// (width_max, rear_width).
stations_scan = [
    [  4.0,  6.0,  9.0, 22.0],   // closing section (cut away by the chamfer)
    [  9.0,  8.0,  9.0, 22.0],
    [ 11.0, 10.5,  9.0, 23.75],  // interpolated (finer nose)
    [ 13.0, 13.0,  9.0, 25.5],
    [ 14.5, 16.55, 9.0, 27.0],   // interpolated
    [ 16.0, 20.1,  9.0, 28.5],
    [ 17.5, 22.25, 9.0, 28.6],   // interpolated
    [ 19.0, 24.4,  9.0, 28.7],
    [ 20.5, 26.3,  9.0, 28.85],  // interpolated
    [ 22.0, 28.2,  9.0, 29.0],
    [ 24.0, 29.35, 9.0, 29.45],  // interpolated, = nose_chamfer_x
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

// measured on the real part (the scan is ~3 % narrow, its rear too wide):
// all half widths are scaled so the widest point is width_max, and from
// rear_taper_x0 back they are narrowed linearly so the body is rear_width
// wide at the rear bend (where the 45 deg bevel meets the body base)
function _col(t, i) = [for (s = t) [s[0], s[i]]];
_k  = width_max / (2 * max([for (s = stations_scan) s[1]]));
_xb = let (z = _col(stations_scan, 2),
           x1 = bevel_x0 + lookup(bevel_x0 + base_z, z),
           x2 = bevel_x0 + lookup(x1, z))
      bevel_x0 + lookup(x2, z);                          // rear bend x
_cb = _k * lookup(_xb, _col(stations_scan, 1)) - rear_width / 2;
// the top is lowered linearly from rear_top_x0 back so the 45 deg bevel face
// is bevel_len long (centre line, from the rear bend up to the top edge)
_xe = _xb + bevel_len / sqrt(2);                         // top edge x
// heights above the base scaled so the highest point is height_max
_kh = height_max / (max([for (s = stations_scan) s[3]]) - base_z);
function _top(t) = base_z + _kh * (t - base_z);
_dt = _top(lookup(_xe, _col(stations_scan, 3))) - (_xe - bevel_x0);
// from front_taper_x0 forward the half widths are widened linearly (constant
// in front of the nose chamfer) so the underside is front_width wide where
// the nose chamfer meets the base (x = nose_chamfer_x)
function _fr(x) = min(1, max(0, (front_taper_x0 - x) / (front_taper_x0 - nose_chamfer_x)));
_xc = nose_chamfer_x + max(0, nose_arc_depth);    // where the arc meets the sides
_cf = (front_width / 2 - _k * lookup(_xc, _col(stations_scan, 1)))
      / lookup(_xc, [for (s = stations_scan) [s[0], _fr(s[0])]]);
// same profile for the height: the top at the nose chamfer bend is
// front_height above the base
_ch = (base_z + front_height - lookup(nose_chamfer_x, [for (s = stations_scan) [s[0], _top(s[3])]]))
      / lookup(nose_chamfer_x, [for (s = stations_scan) [s[0], _fr(s[0])]]);
// in front of the bend the top follows a smooth curve (quarter sine, level
// at the bend) from the top edge of the chamfer face (nose_overhang above
// the base, x = _xo) to front_height at the bend, so the chamfer face is
// nose_overhang high and the nose ends without a step
_xo = nose_chamfer_x - nose_overhang / tan(nose_chamfer_angle);
function _nose_line(x) =
    let (t = max(-1, (x - _xo) / (nose_chamfer_x - _xo)))
    base_z + nose_overhang + (front_height - nose_overhang) * sin(90 * t);
stations = [for (s = stations_scan)
    [s[0], _k * s[1] + _cf * _fr(s[0]) - (s[0] > rear_taper_x0
                        ? _cb * (s[0] - rear_taper_x0) / (_xb - rear_taper_x0) : 0),
     s[2], (s[0] < nose_chamfer_x ? _nose_line(s[0]) : _top(s[3]) + _ch * _fr(s[0])) - (s[0] > rear_top_x0
                   ? _dt * (s[0] - rear_top_x0) / (_xe - rear_top_x0) : 0)]];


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

// off > 0 moves the cut surface inward (into the part) by that distance
module nose_chamfer_cut(off = 0) {
    if (nose_cone_r <= 0) {
        // half space below the plane through (nose_chamfer_x, base_z) that
        // rises toward the nose (-X) at nose_chamfer_angle
        translate([nose_chamfer_x, 0, base_z]) rotate([0, 90 + nose_chamfer_angle, 0])
            translate([-off, -100, -300]) cube([300, 200, 600]);
    } else {
        // in front of the cone axis: everything outside the upright cone
        // z - base_z >= (dist to axis - nose_cone_r) * tan(angle)
        t  = tan(nose_chamfer_angle);
        xa = nose_chamfer_x + nose_cone_r;
        h  = 300;
        difference() {
            translate([xa - 500, -250, -200]) cube([500, 500, 600]);
            translate([xa, 0, base_z - nose_cone_r * t + off / cos(nose_chamfer_angle)])
                cylinder(r1 = 0, r2 = h / t, h = h, $fn = 180);
        }
    }
}

// height of the chamfer surface above the base plane at (x, y) (<= 0: none)
function nose_chamfer_h(x, y) = nose_cone_r <= 0
    ? (nose_chamfer_x - x) * tan(nose_chamfer_angle)
    : x >= nose_chamfer_x + nose_cone_r ? 0
    : (norm([x - nose_chamfer_x - nose_cone_r, y]) - nose_cone_r) * tan(nose_chamfer_angle);

// ---------------------------------------------------------------- details
module nose_tab() {
    // pin: rounded tab, tab_w wide, tab_h tall, tab_len in front of the overhang, stepping
    // up at x ~ 9 into the body's front face and blending into the underside
    nose_low_tab();
    hull() {   // upper part, vertical front face at x = 9
        for (s = [-1, 1]) translate([11, s * (tab_w / 2 - 2), tab_z0 + 0.5]) cylinder(r = 2, h = 20, $fn = 24);
        translate([24, -tab_w / 2, tab_z0 + 0.5]) cube([1, tab_w, tab_h]);
    }
    if (nose_fillet) for (s = [-1, 1]) mirror([0, s < 0 ? 1 : 0, 0]) nose_fillet_side();
}

// front end of the tab: tab_len in front of the overhang's top edge
function tab_x0() = _xo - tab_len;

// the protruding tab itself; g grows it on all sides (pocket clearance)
module nose_low_tab(g = 0) {
    hull() {
        for (s = [-1, 1]) translate([tab_x0() + 4, s * (tab_w / 2 - 4), tab_z0 - g])
            cylinder(r = 4 + g, h = tab_h - tab_tip_drop + 2 * g, $fn = 32);
        // full height again where the tab enters the nose (top edge of the
        // chamfer face), so the top slopes down only in front of it
        translate([_xo - g, -tab_w / 2 - g, tab_z0 - g])
            cube([0.01, tab_w + 2 * g, tab_h + 2 * g]);
        // end of the flat underside
        translate([tab_x0() + tab_flat - 1 - g, -tab_w / 2 - g, tab_z0 - g])
            cube([1 + 2 * g, tab_w + 2 * g, tab_h + 2 * g]);
        // underside back on the base plane
        translate([tab_x0() + tab_flat + tab_taper - 0.01 + g, -tab_w / 2 - g, base_z - g])
            cube([0.01, tab_w + 2 * g, tab_z0 + tab_h - base_z + 2 * g]);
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
        xz_slice(tab_w / 2 - 0.5, [[11.5, 25], [11.5, 12], [16, 10.5], [22, 9], [24, 9], [24, 27]]);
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
// tab = false leaves out the solid-version pin (upper block, fillets)
module cockpit_solid(tab = true) {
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
        if (show_nose_tab && tab) nose_tab();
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
    // where the opening's slope reaches arch_crown_angle: maximum of
    // z + |y| * tan(angle)
    k  = [for (p = pin) p[1] + abs(p[0]) * tan(arch_crown_angle)];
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
            rear_zone(rear_wall_t);
            skin_inner();
            above(base_z);
        }
        for (x = arch_x) arch(x);
        if (lora_mount) lora_pad();
        if (gps_mount) gps_frame();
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

// ---------------------------------------------------------------- antennas
// teardrop shape in the arch plane (y, z), point up: the floor prints
// upright, so holes through an arch need no support
module teardrop2d(r, down = false) {
    hull() {
        circle(r = r, $fn = 32);
        translate([0, (down ? -1 : 1) * r * sqrt(2)]) square(0.01, center = true);
    }
}

module lora_hole() {
    translate([lora_arch - lora_pad_t / 2 - 1, lora_y, lora_z]) rotate([90, 0, 90])
        linear_extrude(lora_pad_t + 2) teardrop2d(lora_hole_d / 2);
}

// pad around the hole on a pillar from the plate up to the crown of the arch, so
// it prints without supports (pointed bottom: 45 deg from pillar to pad)
module lora_pad() {
    intersection() {
        translate([lora_arch - arch_t / 2, lora_y - lora_pillar_w / 2, base_z + 1])
            cube([arch_t, lora_pillar_w, top_at(lora_arch) - base_z - 3]);
        skin_inner();
        cockpit_solid();
    }
    intersection() {
        translate([lora_arch - lora_pad_t / 2, lora_y, lora_z]) rotate([90, 0, 90])
            linear_extrude(lora_pad_t) hull() {
                teardrop2d(lora_pad_d / 2, down = true);
                circle(r = lora_pad_d / 2, $fn = 48);
            }
        skin_inner();
    }
}

// x range the antenna occupies
function lora_ant_x() = lora_dir < 0
    ? [lora_arch - lora_pad_t / 2 - lora_ant_len, lora_arch - lora_pad_t / 2]
    : [lora_arch + lora_pad_t / 2, lora_arch + lora_pad_t / 2 + lora_ant_len];

// notches in the arches the antenna passes through (open to the opening
// below, pointed top)
module lora_notches() {
    r = lora_ant_d / 2 + lora_notch_clear;
    xr = lora_ant_x();
    for (a = arch_x) if (a != lora_arch && a + arch_t / 2 > xr[0] && a - arch_t / 2 < xr[1])
        translate([a - arch_t / 2 - 1, lora_y, lora_z]) rotate([90, 0, 90])
            linear_extrude(arch_t + 2) hull() {
                teardrop2d(r);
                translate([-r, base_z + floor_t + 1 - lora_z]) square([2 * r, 0.01]);   // not into the plate
            }
}

// antenna screwed on (preview)
module lora_antenna() {
    xr = lora_ant_x();
    translate([xr[0], lora_y, lora_z]) rotate([0, 90, 0])
        cylinder(d = lora_ant_d, h = lora_ant_len, $fn = 24);
}

function gps_in() = [gps_size[0] + 2 * gps_clear, gps_size[1] + 2 * gps_clear];

// U channel: two side walls and an end wall, open at the cable end (+X
// before gps_rot)
module gps_frame() {
    i = gps_in();
    translate([gps_x, gps_y, base_z + floor_t - 0.01]) rotate(gps_rot)
        difference() {
            translate([-i[0] / 2 - gps_wall, -i[1] / 2 - gps_wall, 0])
                cube([i[0] + gps_wall, i[1] + 2 * gps_wall, gps_wall_h]);
            translate([-i[0] / 2, -i[1] / 2, -1]) cube([i[0] + 1, i[1], gps_wall_h + 2]);
        }
}

// the block in its cradle (preview)
module gps_patch() {
    translate([gps_x, gps_y, base_z + floor_t]) rotate(gps_rot)
        translate([-gps_size[0] / 2, -gps_size[1] / 2, 0]) cube(gps_size);
}

// ---------------------------------------------------------------- nose cap
module nose_cap() {
    lap0 = nose_cap_x - skin_overlap;
    difference() {
        intersection() {
            union() {
                intersection() { cockpit_solid(tab = false); x_slab(-50, lap0); }
                // lap zone: recessed by skin_t so the first panel lies flush
                intersection() { cockpit_solid(tab = false); skin_inner(); x_slab(lap0 - 1, nose_cap_x); }
            }
            above(base_z);
        }
        // pocket for the front of the floor plate
        intersection() {
            cavity(wall_t, rear = false);
            translate([-50, -100, base_z - 1]) cube([500, 200, floor_t + clearance + 1]);
        }
        if (nose_tab_mode != "split" && show_nose_tab) nose_low_tab(clearance);   // tab pocket
        // same pin hole as tab and tongue: one filament piece locks all three
        if (nose_tab_mode == "separate" && show_nose_tab && tab_pin) tab_pin_hole();
    }
}

// ---------------------------------------------------------------- separate tab
function tongue_hw() = tab_w / 2 - tab_side_wall - clearance;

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
            union() {
                // above the base it ends just in front of the floor plate,
                // below it (the tapered underside) it runs on under the plate
                translate([-50, -100, -50]) cube([50 + floor_front_x() - clearance, 200, 100]);
                translate([-50, -100, -50]) cube([500, 200, 50 + base_z]);
            }
        }
        // slot for the tongue, open to the back
        translate([tongue_x0 - clearance, -tongue_hw() - clearance, base_z - clearance])
            cube([100, 2 * (tongue_hw() + clearance), tongue_t + 2 * clearance]);
        if (tab_pin) tab_pin_hole();
    }
}

// ---------------------------------------------------------------- skin
// lower edge of the skin at x: base plane, rear bevel, nose chamfer
function z_min(x) = max(base_z, x - bevel_x0, base_z + nose_chamfer_h(x, w_at(x)));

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
                       plate_t = floor_t, h = pcb_boss, through = true, ghost = false) floor_plate();
    else floor_plate();
}

// round both convex and concave corners of a 2D shape by r
module round2d(r) {
    offset(r = r, $fn = 32) offset(delta = -r)
        offset(r = -r, $fn = 32) offset(delta = r) children();
}

// ---------------------------------------------------------------- floor windows
// plan view of the plate behind the cap pocket, edge moved inward by inset
module plate_2d(inset = 0) {
    xs = [for (x = [floor_front_x() : 4 : _xb]) x];
    polygon(concat([for (x = xs) [x, w_at(x) - inset]],
                   [for (i = [len(xs) - 1 : -1 : 0]) [xs[i], -w_at(xs[i]) + inset]]));
}
module keep_band(x, w) { translate([x - w / 2, -100]) square([w, 200]); }
// areas that stay solid
module window_keep() {
    for (x = arch_x) keep_band(x, max(window_rib, arch_t + 4));
    for (x = window_rib_x) keep_band(x, window_rib);
    for (c = floor_cuts) translate([c - 5, -100]) square([10 + dovetail_len, 200]);
    keep_band(bracket_x(), bracket_len + 4);
    translate([0, -100]) square([nose_cap_x + 1, 200]);
    translate([_xb - 8, -100]) square([100, 200]);
    translate([0, -window_spar / 2]) square([400, window_spar]);
    if (gps_mount) translate([gps_x, gps_y]) rotate(gps_rot)
        square([gps_size[0] + 8, gps_size[1] + 2 * gps_wall + 4], center = true);
    if (pcb_mount) translate(pcb_pos) rotate(pcb_rot) for (h = pcb_holes)
        translate([h[1], h[2]]) circle(d = pcb_boss_d_max + 5, $fn = 32);
}
module floor_windows_cut() {
    translate([0, 0, base_z - 1]) linear_extrude(floor_t + 1.01)
        offset(r = window_r, $fn = 32) offset(delta = -window_r)
            difference() { plate_2d(window_edge); window_keep(); }
}

module floor_full() {
    difference() {
        floor_with_mounts();
        if (floor_windows) floor_windows_cut();
        if (cable_cutout) for (r = cable_cutout_x)
            translate([0, 0, base_z - 1]) linear_extrude(floor_t + 1.01)
                round2d(cable_cutout_r)
                    translate([r[0], -cable_cutout_w / 2]) square([r[1] - r[0], cable_cutout_w]);
        if (lora_mount) { lora_hole(); lora_notches(); }
        if (bracket_pins) bracket_slots();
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
    (show_nose_tab && nose_tab_mode != "separate") ? tab_z0 : base_z;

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
    // printed on its side (the side profile has no overhangs)
    if (print_orientation) translate([0, 0, tab_w / 2]) rotate([90, 0, 0]) nose_tab_part();
    else nose_tab_part();
}

module pcb_placed() {
    translate([pcb_pos[0], pcb_pos[1], base_z + floor_t]) rotate([0, 0, pcb_rot])
        if (show_pcb_model) color("darkgreen") pcb_model(pcb_model_file, h = pcb_boss);
        else color("green", 0.5) pcb_ghost(h = pcb_boss);
}
if (part == "pcb") pcb_placed();

with_tab = nose_tab_mode == "separate" && show_nose_tab;

// ---------------------------------------------------------------- bracket
function bracket_x() = _xb - bracket_from_rear;   // centre

// in place under the floor: x around bracket_x(), top face on the base plane
module bracket() {
    translate([bracket_x() - bracket_len / 2, 0, base_z]) rotate([90, 0, 90])
        linear_extrude(bracket_len) bracket_profile();
}

// front view (y across, z up, top at 0)
module bracket_profile() {
    w = bracket_w / 2;
    a = min(bracket_arm, w);
    r = bracket_r;
    offset(r = r, $fn = 24) offset(delta = -r) union() {
        translate([-w, -bracket_bar_t]) square([bracket_w, bracket_bar_t]);   // bar
        for (s = [-1, 1]) translate([s > 0 ? w - a : -w, -bracket_h]) square([a, bracket_h]);
    }
    // keep the glue face flat and full width
    translate([-w + r, -r]) square([bracket_w - 2 * r, r]);
    if (bracket_pins) for (y = bracket_pin_y)   // pins up into the floor
        translate([y - bracket_pin_w / 2, -0.01]) square([bracket_pin_w, bracket_pin_h + 0.01]);
}

// slots in the floor plate for the pins
module bracket_slots() {
    c = bracket_pin_clear;
    for (y = bracket_pin_y)
        translate([bracket_x() - bracket_len / 2 - c, y - bracket_pin_w / 2 - c, base_z - 1])
            cube([bracket_len + 2 * c, bracket_pin_w + 2 * c, floor_t + 1.01]);
}

module bracket_placed() {
    // printed on its side (the profile flat on the bed): pins and legs need
    // no support
    if (print_orientation) linear_extrude(bracket_len) bracket_profile();
    else bracket();
}

if (part == "bracket") bracket_placed();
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
    color("steelblue") bracket();
    if (pcb_mount) pcb_placed();
    if (lora_mount) color("dimgray") lora_antenna();
    if (gps_mount) color("wheat") gps_patch();
}
if (part == "exploded") {   // floor segments, cap, tab; skin panels wrapped above
    for (i = [1 : len(floor_cuts) + 1])
        translate([20 * (i - 1), 0, 0]) color("orange") floor_segment(i);
    translate([-20, 0, 30]) color("tan") nose_cap();
    for (i = [1 : n_panels()])
        translate([20 * (i - 1), 0, 40]) color("lightgray", 0.6) skin_3d(i);
    if (with_tab) translate([-40, 0, -15]) color("steelblue") nose_tab_part();
    translate([20, 0, -15]) color("steelblue") bracket();
    if (pcb_mount) {   // on floor segment that holds it
        k = len([for (c = floor_cuts) if (c < pcb_pos[0]) c]);
        translate([20 * k, 0, 0]) pcb_placed();
    }
}
// piece counts for the Makefile
if (part == "info")
    echo(str("SEGMENTS ", n_panels(), " ", len(floor_cuts) + 1, " TAB ", with_tab ? 1 : 0));

if (show_scan)
    %import("model_prep/cleaned/cockpit_clean.stl");
