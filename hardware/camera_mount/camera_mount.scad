// Camera mount for a bare OV5640 module with flex cable
//
// Two printed parts:
//   base   - sits on the plane skin; two tunnels for zip ties (any width up
//            to tie_w) run across it, two cheeks carry the pivot
//   cradle - the camera module is glued into its pocket; it pivots between
//            the cheeks on an M2 screw (M2x20 + nut, nut trap in the +y cheek)
//            and is clamped at any angle by tightening the screw
//
// Frame: the base's mating face is z = 0, the plane is below it (z < 0).
// Mounted under the fuselage, +z therefore points down. The pivot axis is y
// (span-wise), +x is the flight direction. tilt = 0 looks straight away from
// the skin (straight down); positive tilt turns the camera forward, like
// CAMERA_MOUNT_TILT in vision_controller/components/camera.
//
// Angle scale: the cradle sides carry ticks every 10 deg (long ticks at
// 0/30/60); the tick that lines up with the vertical line on the cheek is the
// current tilt.
//
// The flex cable leaves the pocket through the open rear (-x) side.
//
//   openscad -D 'part="base"'   -o base.stl   camera_mount.scad
//   openscad -D 'part="cradle"' -o cradle.stl camera_mount.scad
//   part = "assembly" shows both at angle `tilt` with a dummy camera.

part = "assembly";   // assembly | base | cradle | print (both, laid out)
tilt = 30;           // assembly preview only [deg]

/* [Camera module] */
cam_w         = 8.5;   // square base of the module (lens holder footprint)
cam_fit       = 0.3;   // clearance for the glue pocket
pocket_depth  = 1.5;   // how deep the module sits in the pocket
cam_h_preview = 6;     // module height, only for the preview dummy

/* [Zip ties] */
tie_w = 5.2;   // tunnel width: takes 2.5 / 3.6 / 4.8 mm ties
tie_h = 2.0;   // tunnel height (ties are 1.0-1.5 mm thick)

/* [Skin] */
skin_radius = 0;  // 0 = flat; otherwise the fuselage radius across the
                  // tie direction, the underside is made concave to match

/* [Structure] */
wall       = 1.2;   // pocket side walls
floor_t    = 3.0;   // material between pivot hole and pocket floor
pivot_d    = 2.3;   // M2 clearance (also fits 1.75 mm filament as pin)
nut_af     = 4.0;   // M2 nut across flats
nut_h      = 1.6;
cheek_t    = 3.0;
cheek_r    = 3.4;   // rounded cheek top around the pivot
side_gap   = 0.2;   // per side between cradle and cheek
swing_clr  = 0.6;   // cradle to base clearance at any angle
plate_t    = 4.0;
tie_roof   = 1.0;   // material above the tie tunnels
tie_margin = 1.5;   // material outboard of the tunnels

tick_depth = 0.4;
tick_w     = 0.5;
pointer_h  = 1.0;   // pointer tip above the cheek top

$fn = 64;
eps = 0.01;

// ---------------------------------------------------------------- derived
pocket   = cam_w + cam_fit;
cr_l     = pocket + 2 * wall;                 // cradle size along x
cr_w     = pocket + 2 * wall;                 // cradle size along y
pocket_z = pivot_d / 2 + floor_t;             // pocket floor above pivot
cr_top   = pocket_z + pocket_depth;           // cradle top above pivot
cr_r     = sqrt(pow(cr_l / 2, 2) + pow(cr_top, 2)); // swing radius

gap_w    = cr_w + 2 * side_gap;               // between the cheeks
base_w   = gap_w + 2 * cheek_t;               // along y
cheek_l  = 2 * (cheek_r + 2.6);               // cheek foot along x
tie_x    = cheek_l / 2 + 1 + tie_w / 2;       // tunnel centres at +-tie_x
base_l   = 2 * (tie_x + tie_w / 2 + tie_margin);

sag      = skin_radius > 0
           ? skin_radius - sqrt(pow(skin_radius, 2) - pow(base_w / 2, 2)) : 0;
pivot_z  = plate_t + cr_r + swing_clr;
tie_z0   = plate_t - tie_roof - tie_h;

assert(tie_z0 >= 0.6, "plate_t too thin for the tie tunnels");

echo(str("CAMERA MOUNT base ", base_l, " x ", base_w, " mm, pivot ",
         pivot_z, " mm above the skin, cradle top ", pivot_z + cr_top,
         " mm, screw M2x", ceil((base_w + 2) / 2) * 2));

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
        // pivot hole
        translate([0, 0, pivot_z]) rotate([90, 0, 0])
            cylinder(d = pivot_d, h = base_w + 2, center = true);
        // nut trap on the +y cheek
        translate([0, base_w / 2 - nut_h, pivot_z]) rotate([-90, 0, 0])
            cylinder(d = (nut_af + 0.3) / cos(30), h = nut_h + 1, $fn = 6);
    }
}

module cradle() {
    difference() {
        // side profile: box rounded around the pivot so it swings freely
        rotate([90, 0, 0])
            linear_extrude(cr_w, center = true)
                intersection() {
                    translate([-cr_l / 2, -cr_r]) square([cr_l, cr_r + cr_top]);
                    circle(cr_r);
                }
        // glue pocket, open to the rear (-x) for the flex cable
        translate([-pocket / 2 - wall - 1, -pocket / 2, pocket_z])
            cube([pocket + wall + 1, pocket, pocket_depth + 1]);
        // pivot hole
        rotate([90, 0, 0])
            cylinder(d = pivot_d, h = cr_w + 2, center = true);
        // angle scale on both sides: tick for angle a sits at -a, so it
        // points straight up when the cradle is tilted by a
        for (a = [0 : 10 : 60], s = [-1, 1]) {
            long = (a % 30 == 0);
            rotate([0, -a, 0])
                translate([-tick_w / 2,
                           s > 0 ? cr_w / 2 - tick_depth : -cr_w / 2 - eps,
                           cheek_r + 0.4])
                    cube([tick_w, tick_depth + eps,
                          (long ? cr_top - 0.4 : cheek_r + 1.2) - cheek_r]);
        }
    }
}

module camera_dummy() {
    color("dimgray") translate([-cam_w / 2, -cam_w / 2, pocket_z])
        cube([cam_w, cam_w, cam_h_preview]);
    color("black") translate([0, 0, pocket_z + cam_h_preview])
        cylinder(d = 7, h = 3);
    color("orange") translate([-cam_w / 2 - 15, -3.5, pocket_z])
        cube([15, 7, 0.2]);
}

// ------------------------------------------------------------------ output
if (part == "base") {
    translate([0, 0, sag]) base();
} else if (part == "cradle") {
    // printed lying on its side: pivot hole vertical, no supports
    translate([0, 0, cr_w / 2]) rotate([90, 0, 0]) cradle();
} else if (part == "print") {
    translate([0, 0, sag]) base();
    translate([0, base_w / 2 + cr_r + 4, cr_w / 2]) rotate([90, 0, 0]) cradle();
} else {
    color("lightsteelblue") base();
    translate([0, 0, pivot_z]) rotate([0, tilt, 0]) {
        color("khaki") cradle();
        camera_dummy();
    }
    // pivot screw
    color("silver") translate([0, -base_w / 2 - 1.2, pivot_z])
        rotate([-90, 0, 0]) cylinder(d = 2, h = 20);
}
