// Camera mount for a bare OV5640 module (24-pin FPC) with a heatsink on its back
//
// Two printed parts:
//   base   - sits on the plane skin; two tunnels for zip ties (any width up
//            to tie_w) run across it, two cheeks carry the pivot
//   cradle - holds the module by its lens barrel ("neck"): the barrel goes
//            through a split collar, the square body butts against the
//            collar's underside. The back of the module (sensor PCB /
//            stiffener) stays completely free for a stick-on heatsink, the
//            FPC leaves on the rear (-x) side.
//
// Hardware (M3 only):
//   3x M3 heat-set insert (insert_d hole, insert_l long)
//   2x M3x6 pivot screw   - through each cheek into an insert in the cradle
//                           arm; tightening clamps the tilt angle
//   1x M3x8 pinch screw   - closes the split collar around the lens barrel
//   heatsink (hs_w x hs_w x hs_h) stuck on the module back with thermal tape
// The echo at the end of a render prints the exact lengths that fit.
//
// Assembly: melt the three inserts in with a soldering iron first (two from
// the outside of the cradle arms, one from the +y face of the collar lug),
// then slide the module barrel-first into the collar, tighten the pinch
// screw, stick on the heatsink, then put the cradle between the cheeks.
//
// Frame: the base's mating face is z = 0, the plane is below it (z < 0).
// Mounted under the fuselage, +z therefore points down. The pivot axis is y
// (span-wise), +x is the flight direction. tilt = 0 looks straight away from
// the skin (straight down); positive tilt turns the camera forward, like
// CAMERA_MOUNT_TILT in vision_controller/components/camera.
//
// Angle scale: the cradle arms carry ticks every 10 deg (long ticks at
// 0/30/60); the tick that lines up with the pointer on the cheek is the
// current tilt.
//
//   openscad -D 'part="base"'   -o base.stl   camera_mount.scad
//   openscad -D 'part="cradle"' -o cradle.stl camera_mount.scad
//   part = "assembly" shows both at angle `tilt` with a dummy camera.

part = "assembly";   // assembly | base | cradle | print (both, laid out)
tilt = 30;           // assembly preview only [deg]

/* [Camera module (common OV5640 24-pin, 8.5 mm body)] */
barrel_d   = 7.0;    // lens barrel ("neck") diameter
barrel_h   = 3.0;    // barrel height above the square body
cam_w      = 8.5;    // square body (lens holder) width
body_h     = 4.5;    // square body height
pcb_t      = 1.0;    // sensor PCB / FPC + stiffener under the body
fpc_w      = 7.0;    // FPC tail width near the module (preview only)
barrel_fit = 0.2;    // collar hole = barrel_d + barrel_fit
cam_fit    = 0.4;    // body to arm clearance (total)

/* [Heatsink] */
hs_w   = 9.0;        // square footprint
hs_h   = 5.0;        // height incl. fins
hs_clr = 0.6;        // heatsink to arm clearance (total), keep some air

/* [Tilt range the base must clear] */
tilt_min = -5;
tilt_max = 65;

/* [M3 hardware] */
m3_clear = 3.3;      // clearance hole
insert_d = 4.0;      // hole for the heat-set insert
insert_l = 4.0;      // insert length
head_d   = 5.8;      // screw head (with some margin)

/* [Zip ties] */
tie_w = 5.2;   // tunnel width: takes 2.5 / 3.6 / 4.8 mm ties
tie_h = 2.0;   // tunnel height (ties are 1.0-1.5 mm thick)

/* [Skin] */
skin_radius = 0;  // 0 = flat; otherwise the fuselage radius across the
                  // tie direction, the underside is made concave to match

/* [Structure] */
collar_t     = 2.2;   // collar plate, thinner than barrel_h so the lens is proud
collar_wall  = 0.9;   // collar plate overhang past the body in x
collar_clamp = true;  // false: plain barrel hole for glue, no slit / lug
slit_w       = 0.8;   // collar slit
lug_wall     = 1.0;   // material around the pinch insert
arm_floor    = 0.8;   // material behind the pivot insert
boss_wall    = 1.6;   // material around the pivot insert
cheek_t      = 3.0;
cheek_r      = 3.6;   // rounded cheek top around the pivot
side_gap     = 0.2;   // per side between cradle and cheek
swing_clr    = 0.6;   // cradle / camera / heatsink to base clearance
fpc_clr      = 0.3;   // min. gap between the FPC and the collar lug above it
plate_t      = 4.0;
tie_roof     = 1.0;   // material above the tie tunnels
tie_margin   = 1.5;   // material outboard of the tunnels

tick_depth = 0.4;
tick_w     = 0.5;
pointer_h  = 1.0;   // pointer tip above the cheek top

$fn = 64;
eps = 0.01;

// ---------------------------------------------------------------- derived
// Cradle frame: origin on the pivot axis, camera looks along +z. The pivot
// sits in the middle of the heatsink + PCB + body stack.
stack_h    = hs_h + pcb_t + body_h;
body_bot   = stack_h / 2 - body_h;
body_top   = body_bot + body_h;
pcb_bot    = body_bot - pcb_t;
hs_bot     = pcb_bot - hs_h;
collar_top = body_top + collar_t;
lens_top   = body_top + barrel_h;

gap_in   = max(cam_w + cam_fit, hs_w + hs_clr);  // between the arms
arm_t    = insert_l + arm_floor;
cr_w     = gap_in + 2 * arm_t;                    // cradle width along y
collar_hx = cam_w / 2 + collar_wall;              // collar / arm half length in x
boss_r   = insert_d / 2 + boss_wall;

// pinch lug on the -x side, above the FPC; its screw head must clear the arms
lug_w   = gap_in - 0.4;
lug_h   = insert_d + 2 * lug_wall;
lug_z0  = collar_top - lug_h;
pinch_z = collar_top - lug_h / 2;
pinch_x = -(collar_hx + 0.4 + head_d / 2);
lug_x1  = pinch_x - insert_d / 2 - lug_wall;      // outer (-x) end
lug_in  = -(collar_hx + 0.4);                     // inner end below the collar

// lowest point of the swinging parts (cradle frame profile in x-z) over the
// tilt range -> pivot height. rotate([0, t, 0]): z' = -x sin t + z cos t
swing_pts = concat(
    [[-hs_w / 2, hs_bot], [hs_w / 2, hs_bot],
     [-collar_hx, collar_top], [collar_hx, collar_top],
     [-collar_hx, 0], [collar_hx, 0]],
    collar_clamp ? [[lug_x1, lug_z0], [lug_x1, collar_top]] : []);
lowest = min(-boss_r,
             min([for (t = [tilt_min : 1 : tilt_max], p = swing_pts)
                      -p[0] * sin(t) + p[1] * cos(t)]));

gap_w    = cr_w + 2 * side_gap;               // between the cheeks
base_w   = gap_w + 2 * cheek_t;               // along y
cheek_l  = 2 * (cheek_r + 2.6);               // cheek foot along x
tie_x    = cheek_l / 2 + 1 + tie_w / 2;       // tunnel centres at +-tie_x
base_l   = 2 * (tie_x + tie_w / 2 + tie_margin);

sag      = skin_radius > 0
           ? skin_radius - sqrt(pow(skin_radius, 2) - pow(base_w / 2, 2)) : 0;
pivot_z  = plate_t + swing_clr - lowest;
tie_z0   = plate_t - tie_roof - tie_h;

// screw lengths (standard M3 lengths, never longer than the insert allows)
function m3_len(max_l) = max([for (l = [4, 5, 6, 8, 10, 12, 14, 16]) if (l <= max_l) l]);
pivot_screw = m3_len(cheek_t + side_gap + insert_l);
pinch_screw = m3_len(lug_w / 2 - slit_w / 2 + slit_w + min(insert_l, lug_w / 2 - slit_w / 2));

assert(tie_z0 >= 0.6, "plate_t too thin for the tie tunnels");
assert(collar_t < barrel_h, "collar_t must be below barrel_h, the lens has to stay proud");
assert(lug_w / 2 - slit_w / 2 >= insert_l - 0.01, "collar lug too narrow for the pinch insert");
assert(!collar_clamp || lug_z0 - body_bot >= fpc_clr, "collar lug sits on the FPC: lower insert_d / lug_wall");
assert(cheek_r + 2.0 < collar_hx / sin(60), "angle scale does not fit on the arms");

echo(str("CAMERA MOUNT base ", base_l, " x ", base_w, " mm, pivot ",
         pivot_z, " mm above the skin, lens top ", pivot_z + lens_top,
         " mm (at tilt 0), pivot screws 2x M3x", pivot_screw,
         collar_clamp ? str(", pinch screw M3x", pinch_screw) : ""));

// ------------------------------------------------------------------ parts
module rounded_box(l, w, h, r = 1.5) {
    linear_extrude(h)
        offset(r) offset(-r) square([l, w], center = true);
}

module base() {
    difference() {
        union() {
            // plate (extended down by the sagitta for a concave underside)
            translate([0, 0, -sag]) rounded_box(base_l, base_w, plate_t + sag);
            // cheeks
            for (s = [-1, 1])
                translate([0, s * (gap_w + cheek_t) / 2, 0])
                    rotate([90, 0, 0])
                        linear_extrude(cheek_t, center = true)
                            hull() {
                                translate([-cheek_l / 2, plate_t - eps])
                                    square([cheek_l, eps]);
                                translate([0, pivot_z]) circle(cheek_r);
                            }
            // pointer tips on the cheek tops (zero mark for the scale)
            for (s = [-1, 1])
                translate([0, s * (gap_w + cheek_t) / 2, 0])
                    rotate([90, 0, 0])
                        linear_extrude(cheek_t, center = true)
                            polygon([[-1.2, pivot_z + cheek_r - 0.6],
                                     [ 1.2, pivot_z + cheek_r - 0.6],
                                     [ 0,   pivot_z + cheek_r + pointer_h]]);
        }
        // concave underside
        if (skin_radius > 0)
            translate([0, 0, -skin_radius])
                rotate([0, 90, 0])
                    cylinder(r = skin_radius, h = base_l + 2, center = true,
                             $fn = 360);
        // zip tie tunnels across the base (along y)
        for (s = [-1, 1])
            translate([s * tie_x - tie_w / 2, -base_w / 2 - 1, tie_z0])
                cube([tie_w, base_w + 2, tie_h]);
        // pivot screw clearance holes
        translate([0, 0, pivot_z]) rotate([90, 0, 0])
            cylinder(d = m3_clear, h = base_w + 2, center = true);
    }
}

// side profile of one arm (x-z), extruded along y
module arm_profile() {
    hull() {
        circle(boss_r);
        translate([-collar_hx, 0]) square([2 * collar_hx, collar_top]);
    }
}

module cradle() {
    difference() {
        union() {
            // arms
            for (s = [-1, 1])
                translate([0, s * (gap_in / 2 + arm_t / 2), 0])
                    rotate([90, 0, 0])
                        linear_extrude(arm_t, center = true) arm_profile();
            // collar plate across the arms
            translate([-collar_hx, -cr_w / 2, body_top])
                cube([2 * collar_hx, cr_w, collar_t]);
            // pinch lug on the -x side
            if (collar_clamp) {
                translate([lug_x1, -lug_w / 2, body_top])
                    cube([-lug_x1, lug_w, collar_t]);
                translate([lug_x1, -lug_w / 2, lug_z0])
                    cube([lug_in - lug_x1, lug_w, collar_top - lug_z0]);
            }
        }
        // barrel hole
        translate([0, 0, body_top - 1])
            cylinder(d = barrel_d + barrel_fit, h = collar_t + 2);
        if (collar_clamp) {
            // slit from the barrel to the lug end
            translate([lug_x1 - 1, -slit_w / 2, lug_z0 - 1])
                cube([-lug_x1 + 1, slit_w, collar_top - lug_z0 + 2]);
            // pinch screw: clearance on -y, insert from the +y face
            translate([pinch_x, 0, pinch_z]) rotate([90, 0, 0])
                cylinder(d = m3_clear, h = lug_w + 2, center = true);
            translate([pinch_x, lug_w / 2 + eps, pinch_z]) rotate([90, 0, 0])
                cylinder(d = insert_d, h = insert_l + eps);
        }
        // pivot inserts from the outside of each arm
        for (s = [-1, 1])
            translate([0, s * (cr_w / 2 + eps), 0])
                rotate([s * 90, 0, 0])
                    cylinder(d = insert_d, h = insert_l + eps);
        // angle scale on both arms: tick for angle a sits at -a, so it
        // points straight up when the cradle is tilted by a
        for (a = [0 : 10 : 60], s = [-1, 1]) {
            long = (a % 30 == 0);
            rotate([0, -a, 0])
                translate([-tick_w / 2,
                           s > 0 ? cr_w / 2 - tick_depth : -cr_w / 2 - eps,
                           cheek_r + 0.4])
                    cube([tick_w, tick_depth + eps, long ? 1.6 : 0.8]);
        }
    }
}

module camera_dummy() {
    // lens barrel + glass
    color("black") translate([0, 0, body_top]) cylinder(d = barrel_d, h = barrel_h);
    color("lightblue") translate([0, 0, lens_top - 0.1])
        cylinder(d = barrel_d - 2.2, h = 0.2);
    // square body (lens holder)
    color("dimgray") translate([-cam_w / 2, -cam_w / 2, body_bot])
        cube([cam_w, cam_w, body_h]);
    // sensor PCB / stiffener and FPC tail to the rear
    color("darkgreen") translate([-cam_w / 2, -cam_w / 2, pcb_bot])
        cube([cam_w, cam_w, pcb_t]);
    color("orange") translate([-cam_w / 2 - 15, -fpc_w / 2, pcb_bot])
        cube([15 + 1, fpc_w, 0.2]);
    // heatsink with fins along x
    color("silver") translate([0, 0, pcb_bot]) {
        translate([-hs_w / 2, -hs_w / 2, -1]) cube([hs_w, hs_w, 1]);
        n = 5;
        for (i = [0 : n - 1])
            translate([-hs_w / 2, -hs_w / 2 + i * (hs_w - 0.8) / (n - 1), -hs_h])
                cube([hs_w, 0.8, hs_h - 1 + eps]);
    }
}

module screws() {
    color("silver") {
        // pivot screws, heads on the cheeks
        for (s = [-1, 1])
            rotate([s * 90, 0, 0]) {
                translate([0, 0, -base_w / 2 - 2]) cylinder(d = 5.5, h = 2);
                translate([0, 0, -base_w / 2]) cylinder(d = 3, h = pivot_screw);
            }
        // pinch screw, head on the -y face of the lug
        if (collar_clamp)
            translate([pinch_x, 0, pinch_z]) rotate([-90, 0, 0]) {
                translate([0, 0, -lug_w / 2 - 2]) cylinder(d = 5.5, h = 2);
                translate([0, 0, -lug_w / 2]) cylinder(d = 3, h = pinch_screw);
            }
    }
}

// ------------------------------------------------------------------ output
if (part == "base") {
    translate([0, 0, sag]) base();
} else if (part == "cradle") {
    // printed collar face down: arms grow upward, holes bridge, no supports
    translate([0, 0, collar_top]) rotate([180, 0, 0]) cradle();
} else if (part == "print") {
    translate([0, 0, sag]) base();
    translate([0, base_w / 2 + cr_w / 2 + 4, collar_top]) rotate([180, 0, 0]) cradle();
} else {
    color("lightsteelblue") base();
    translate([0, 0, pivot_z]) rotate([0, tilt, 0]) {
        color("khaki") cradle();
        camera_dummy();
        screws();
    }
}
