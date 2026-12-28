// Camera mount for a bare OV5640 module (24-pin FPC) with a heatsink on its back
//
// Printed parts:
//   base     - sits on the plane skin; two tunnels for zip ties (any width up
//              to tie_w) run across it in open grooves on top, two cheeks
//              carry the pivot; the plate is an arch of constant thickness
//              whose underside matches the fuselage (skin_radius)
//   cradle_a - -y half of the cradle (pinch screw head side, front tongue)
//   cradle_b - +y half of the cradle (pinch insert, front pocket)
//
// The cradle is split down the middle (y = 0) and closes around the lens
// barrel ("neck") like a pillow block, so the lens never has to come off:
// lay the module into one half, close the other. The square body butts
// against the underside of the collar, the back of the module stays free for
// a stick-on heatsink, the FPC leaves under the rear bridge (-x).
// At the front the halves touch and a tongue keys them together (the hinge);
// at the rear they are 'split_g' apart and one pinch screw across the split
// pulls them together, squeezing the neck between them.
//
// Hardware (M3 only, every screw screw_l long, ~7 mm):
//   3x M3 heat-set insert (insert_d hole, insert_l long)
//   2x pivot screw - through each cheek into an insert in the cradle arm;
//                    tightening clamps the tilt angle
//   1x pinch screw - head sunk in cradle_a, insert in cradle_b's split face
//   heatsink (hs_w x hs_w x hs_h) stuck on the module back with thermal tape
//
// Assembly: melt the inserts in with a soldering iron (one in each arm's
// outer face at the pivot, one in cradle_b's split face at the rear). Stick
// the heatsink on the module, lay it into cradle_a (neck in the half hole,
// FPC out under the rear bridge), close cradle_b over it, tighten the pinch
// screw. Then put the cradle between the cheeks with the two pivot screws.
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
//   openscad -D 'part="cradle"' -o cradle.stl camera_mount.scad  (both halves)
//   part = "assembly" shows everything at angle `tilt` with a dummy camera.

part = "assembly";   // assembly | base | cradle | cradle_a | cradle_b | print
tilt = 30;           // assembly preview only [deg]

/* [Camera module (common OV5640 24-pin, 8.5 mm body)] */
barrel_d    = 7.0;   // lens barrel ("neck") diameter
barrel_h    = 3.0;   // neck height between the square body and the lens head
lens_head_d = 8.0;   // lens head above the neck (preview / clearance only)
lens_head_h = 2.5;
cam_w       = 8.5;   // square body (lens holder) width
body_h      = 4.5;   // square body height
pcb_t       = 1.0;   // sensor PCB / FPC + stiffener under the body
fpc_w       = 7.0;   // FPC tail width near the module (preview only)
barrel_fit  = 0.1;   // neck hole = barrel_d + barrel_fit, before 'squeeze'
cam_fit     = 0.4;   // body to arm clearance (total)

/* [Heatsink] */
hs_w   = 9.0;        // square footprint
hs_h   = 5.0;        // height incl. fins
hs_clr = 0.6;        // heatsink to arm clearance (total), keep some air

/* [Tilt range the base must clear] */
tilt_min = -5;
tilt_max = 65;

/* [M3 hardware] */
screw_l  = 7.0;      // length of the M3 screws you have (all three)
m3_clear = 3.3;      // clearance hole
insert_d = 4.0;      // hole for the heat-set insert (M3 x 5.7, OD 4.6)
insert_l = 5.7;      // insert length
hole_xtra = 0.3;     // insert holes this much deeper, room for melt
tip_room = 0.5;      // screw tip stops this far short of the insert's end
cheek_min = 3.0;     // the pivot screws engage less rather than thin the cheeks
head_d   = 5.8;      // screw head (with some margin)
head_h   = 3.0;

/* [Zip ties] */
tie_w = 5.2;   // groove width: takes 2.5 / 3.6 / 4.8 mm ties
tie_h = 2.0;   // groove depth (ties are 1.0-1.5 mm thick)

/* [Skin] */
skin_radius = 60; // 0 = flat; otherwise the fuselage radius across the
                  // tie direction, the underside is made concave to match

/* [Structure] */
collar_t     = 2.2;   // collar plate, thinner than barrel_h so the lens is proud
collar_wall  = 0.9;   // arm overhang past the body in x
front_x      = 7.0;   // front face of the cradle (front wall = hinge)
squeeze      = 1.2;   // halves sit this much closer together: the neck hole
                      // is this much narrower across the split (more = tighter)
split_g      = 1.0;   // gap between the halves at the rear, the clamp travel
tongue_l     = 2.0;   // front key, cradle_a into cradle_b
key_clr      = 0.15;
lug_wall     = 1.0;   // material around the pinch insert / counterbore
arm_floor    = 0.8;   // material behind the pivot insert
boss_wall    = 1.6;   // material around the pivot insert
side_gap     = 0.2;   // per side between cradle and cheek
cheek_r      = 3.6;   // rounded cheek top around the pivot
swing_clr    = 0.6;   // cradle / camera / heatsink to base clearance
fpc_clr      = 0.5;   // min. gap between the FPC and the rear bridge
plate_t      = 4.0;
tie_floor    = 1.2;   // min. material under the tie grooves
tie_margin   = 1.5;   // material outboard of the grooves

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
lens_top   = body_top + barrel_h + lens_head_h;

gap_in    = max(cam_w + cam_fit, hs_w + hs_clr);  // between the arms
arm_t     = insert_l + hole_xtra + arm_floor;
cr_w      = gap_in + 2 * arm_t;                   // cradle width along y
collar_hx = cam_w / 2 + collar_wall;              // arm half length in x
hole_d    = barrel_d + barrel_fit;
front_x0  = cam_w / 2 + cam_fit / 2 + 0.1;        // front wall inner face
rear_x0   = -front_x0;                            // rear bridge inner face
boss_r    = insert_d / 2 + boss_wall;

// screws: the tip ends tip_room short of the insert's far end, or less
// deep when the screw would otherwise need too thin a cheek
engage  = min(insert_l - tip_room, screw_l - side_gap - cheek_min);
cheek_t = screw_l - side_gap - engage;            // pivot screw sets the cheek

// pinch screw across the rear bridge, its counterbore clears the scale
pinch_x = -(collar_hx + 0.4 + head_d / 2);
pinch_z = collar_top - 0.6 - head_d / 2;           // high, clear of the FPC
lug_h   = max(insert_d, head_d) + 2 * lug_wall;
lug_z0  = collar_top - lug_h;                     // arm lugs
lug_x1  = pinch_x - head_d / 2 - lug_wall;        // rear (-x) end
rear_z0 = max(lug_z0, pcb_bot + 0.2 + fpc_clr);   // bridge bottom over the FPC
pinch_seat = split_g / 2 + engage - screw_l;      // head seat (y, in cradle_a)

// lowest point of the swinging parts (cradle frame profile in x-z) over the
// tilt range -> pivot height. rotate([0, t, 0]): z' = -x sin t + z cos t
swing_pts = [[-hs_w / 2, hs_bot], [hs_w / 2, hs_bot],
             [front_x, collar_top], [front_x, body_bot],
             [collar_hx, 0], [-collar_hx, 0],
             [lug_x1, lug_z0], [lug_x1, collar_top]];
lowest = min(-boss_r,
             min([for (t = [tilt_min : 1 : tilt_max], p = swing_pts)
                      -p[0] * sin(t) + p[1] * cos(t)]));

gap_w    = cr_w + 2 * side_gap;               // between the cheeks
base_w   = gap_w + 2 * cheek_t;               // along y
cheek_l  = 2 * (cheek_r + 2.6);               // cheek foot along x
tie_x    = cheek_l / 2 + 1 + tie_w / 2;       // groove centres at +-tie_x
base_l   = 2 * (tie_x + tie_w / 2 + tie_margin);

sag      = skin_radius > 0
           ? skin_radius - sqrt(pow(skin_radius, 2) - pow(base_w / 2, 2)) : 0;
pivot_z  = plate_t + swing_clr - lowest;

assert(plate_t - tie_h >= tie_floor, "plate_t too thin for the tie grooves");
assert(collar_t < barrel_h, "collar_t must be below barrel_h, the lens head has to clear the plate");
assert(cheek_t >= 2.4, "screw_l too short: cheeks would get thinner than 2.4 mm");
assert(pinch_seat < -split_g / 2 - 1.5, "screw_l too short for the pinch screw");
assert(-cr_w / 2 + 0.8 < pinch_seat, "screw_l too long for the pinch screw");
assert(pinch_x + head_d / 2 < -collar_hx, "pinch counterbore would cut the angle scale");
assert(pinch_z - head_d / 2 - rear_z0 >= 0.5, "pinch counterbore breaks into the FPC passage");
assert(rear_z0 - (pcb_bot + 0.2) >= fpc_clr - eps, "rear bridge sits on the FPC");
assert(cheek_r + 2.0 < collar_hx / sin(60), "angle scale does not fit on the arms");

// clamp travel at the camera (x = 0): the halves turn about the front edge
close_0 = split_g * front_x / (front_x - pinch_x);
echo(str("CLAMP neck hole ", hole_d - squeeze, " mm across the split, closes ",
         close_0, " mm more: grips necks down to ",
         hole_d - squeeze - close_0, " mm"));

echo(str("CAMERA MOUNT base ", base_l, " x ", base_w, " mm, pivot ",
         pivot_z, " mm above the skin, lens top ", pivot_z + lens_top,
         " mm (at tilt 0), 3x M3x", screw_l, " (", engage,
         " mm in the inserts), cheeks ", cheek_t, " mm"));

// ------------------------------------------------------------------ parts
module rounded_box(l, w, h, r = 1.5) {
    linear_extrude(h)
        offset(r) offset(-r) square([l, w], center = true);
}

// everything below the plate's top surface lowered by d: a cylinder around
// the fuselage axis (along x) for a curved plate, a half space for a flat one
module below_top(d) {
    if (skin_radius > 0)
        translate([0, 0, -skin_radius]) rotate([0, 90, 0])
            cylinder(r = skin_radius + plate_t - d, h = base_l + 2, center = true,
                     $fn = 720);
    else
        translate([-base_l, -base_w, -50]) cube([2 * base_l, 2 * base_w, 50 + plate_t - d]);
}

// the skin itself (everything below the underside)
module skin() {
    if (skin_radius > 0)
        translate([0, 0, -skin_radius]) rotate([0, 90, 0])
            cylinder(r = skin_radius, h = base_l + 2, center = true, $fn = 720);
    else
        translate([-base_l, -base_w, -50]) cube([2 * base_l, 2 * base_w, 50]);
}

module base() {
    difference() {
        union() {
            // plate: arch between the skin and the curved top
            intersection() {
                translate([0, 0, -sag - 1]) rounded_box(base_l, base_w, plate_t + sag + 2);
                below_top(0);
            }
            // cheeks (their feet reach into the plate where the arch drops)
            for (s = [-1, 1])
                translate([0, s * (gap_w + cheek_t) / 2, 0])
                    rotate([90, 0, 0])
                        linear_extrude(cheek_t, center = true)
                            hull() {
                                translate([-cheek_l / 2, -sag])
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
        // underside matches the skin
        skin();
        // open zip tie grooves on top, across the base (along y), following
        // the arch
        for (s = [-1, 1])
            difference() {
                translate([s * tie_x - tie_w / 2, -base_w / 2 - 1, -sag - 1])
                    cube([tie_w, base_w + 2, plate_t + sag + 2]);
                below_top(tie_h);
            }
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
    // rear lug carrying the pinch screw
    translate([lug_x1, lug_z0]) square([-lug_x1, lug_h]);
}

// the whole cradle before it is split; it is 'squeeze' wider than the
// final cradle, cradle_half() cuts that slice out of the middle
cr_ww = cr_w + squeeze;
module cradle_whole() {
    difference() {
        union() {
            // arms
            for (s = [-1, 1])
                translate([0, s * ((gap_in + squeeze) / 2 + arm_t / 2), 0])
                    rotate([90, 0, 0])
                        linear_extrude(arm_t, center = true) arm_profile();
            // collar plate
            translate([lug_x1, -cr_ww / 2, body_top])
                cube([front_x - lug_x1, cr_ww, collar_t]);
            // front wall (hinge) in front of the body
            translate([front_x0, -cr_ww / 2, body_bot])
                cube([front_x - front_x0, cr_ww, collar_top - body_bot]);
            // rear bridge over the FPC, carries the pinch screw
            translate([lug_x1, -cr_ww / 2, rear_z0])
                cube([rear_x0 - lug_x1, cr_ww, collar_top - rear_z0]);
        }
        // neck hole
        translate([0, 0, body_top - 1]) cylinder(d = hole_d, h = collar_t + 2);
        // pivot inserts from the outside of each arm
        for (s = [-1, 1])
            translate([0, s * (cr_ww / 2 + eps), 0])
                rotate([s * 90, 0, 0])
                    cylinder(d = insert_d, h = insert_l + hole_xtra + eps);
        // angle scale on both arms: tick for angle a sits at -a, so it
        // points straight up when the cradle is tilted by a
        for (a = [0 : 10 : 60], s = [-1, 1]) {
            long = (a % 30 == 0);
            rotate([0, -a, 0])
                translate([-tick_w / 2,
                           s > 0 ? cr_ww / 2 - tick_depth : -cr_ww / 2 - eps,
                           cheek_r + 0.4])
                    cube([tick_w, tick_depth + eps, long ? 1.6 : 0.8]);
        }
    }
}

// front key: tongue on cradle_a (y < 0) reaching into cradle_b
module tongue(grow = 0) {
    translate([front_x0 + 0.6 - grow, -eps - grow, body_bot + 1 - grow])
        cube([front_x - front_x0 - 1.2 + 2 * grow, tongue_l + eps + 2 * grow,
              collar_top - body_bot - 2 + 2 * grow]);
}

// s = -1: cradle_a, s = +1: cradle_b
module cradle_half(s) {
    big = 50;
    difference() {
        union() {
            // this side of the whole cradle without the middle 'squeeze'
            // slice, moved in by squeeze / 2 so the front faces meet at y = 0
            translate([0, -s * squeeze / 2, 0]) difference() {
                intersection() {
                    cradle_whole();
                    translate([-big, s > 0 ? squeeze / 2 : -big, -big])
                        cube([2 * big, big - squeeze / 2, 2 * big]);
                }
                // rear split gap (the front stays closed: the hinge)
                translate([-big, -squeeze / 2 - split_g / 2, -big])
                    cube([big + front_x0, squeeze + split_g, 2 * big]);
            }
            if (s < 0) tongue();
        }
        if (s > 0) tongue(key_clr);
        // pinch screw
        translate([pinch_x, 0, pinch_z]) rotate([-90, 0, 0])
            if (s < 0) {
                translate([0, 0, pinch_seat])
                    cylinder(d = m3_clear, h = -pinch_seat + 1);
                translate([0, 0, -cr_w / 2 - 1])
                    cylinder(d = head_d, h = pinch_seat + cr_w / 2 + 1);
            } else {
                translate([0, 0, split_g / 2 - eps])
                    cylinder(d = insert_d, h = insert_l + hole_xtra + eps);
            }
    }
}

module camera_dummy() {
    // lens neck + head + glass
    color("black") translate([0, 0, body_top]) {
        cylinder(d = barrel_d, h = barrel_h);
        translate([0, 0, barrel_h]) cylinder(d = lens_head_d, h = lens_head_h);
    }
    color("lightblue") translate([0, 0, lens_top - 0.1])
        cylinder(d = lens_head_d - 2.5, h = 0.2);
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
                translate([0, 0, -base_w / 2 - head_h]) cylinder(d = 5.5, h = head_h);
                translate([0, 0, -base_w / 2]) cylinder(d = 3, h = screw_l);
            }
        // pinch screw, head sunk in cradle_a
        translate([pinch_x, pinch_seat, pinch_z]) rotate([-90, 0, 0]) {
            translate([0, 0, -head_h]) cylinder(d = 5.5, h = head_h);
            cylinder(d = 3, h = screw_l);
        }
    }
}

// print orientation: outer arm face on the bed, split face up
module cradle_a_print() { translate([0, 0, cr_w / 2]) rotate([ 90, 0, 0]) cradle_half(-1); }
module cradle_b_print() { translate([0, 0, cr_w / 2]) rotate([-90, 0, 0]) cradle_half( 1); }
module cradle_print() {
    cradle_a_print();
    translate([0, collar_top + boss_r + 4, 0]) cradle_b_print();
}

// ------------------------------------------------------------------ output
// The base prints on its two long edges; with a curved plate (skin_radius > 0)
// the arch under it needs support (sag mm high, "support on build plate only").
if (part == "base") {
    translate([0, 0, sag]) base();
} else if (part == "cradle") {
    cradle_print();
} else if (part == "cradle_a") {
    cradle_a_print();
} else if (part == "cradle_b") {
    cradle_b_print();
} else if (part == "print") {
    translate([0, 0, sag]) base();
    translate([0, base_w / 2 + collar_top + 4, 0]) cradle_print();
} else if (part == "assembly") {
    color("lightsteelblue") base();
    translate([0, 0, pivot_z]) rotate([0, tilt, 0]) {
        color("khaki") cradle_half(-1);
        color("darkkhaki") cradle_half(1);
        camera_dummy();
        screws();
    }
}
