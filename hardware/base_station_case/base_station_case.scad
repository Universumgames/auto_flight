// Base station case for the plane PCB (Heltec WiFi LoRa 32 V4 on sockets)
//
// Box that fits the board closely, with heat-set insert bosses on the floor,
// a snap-on lid with a window over the Heltec OLED, a USB-C opening at the Heltec's port and an SMA bulkhead hole
// (u.FL -> SMA pigtail) for the LoRa antenna in the wall opposite the USB-C.
//
// Mounting holes and port positions come from the board file; regenerate
// them with `make` (see Makefile) after changing the PCB:
//   plane_pcb_mounts.generated.scad  holes + bosses  (../cockpit/scripts/pcb_mounts.py)
//   plane_pcb_ports.generated.scad   USB-C / u.FL / OLED (scripts/pcb_ports.py)
//
// Frame: origin = centre of the inner cavity, z = 0 at the underside of the
// floor. The USB-C port faces -X.
//
//   part = "assembly"  case + lid (raised, transparent) + PCB model (make pcb3d)
//   part = "base" / "lid"   single pieces (print_orientation = true for STL)
//   part = "info"      only echo the dimensions

include <plane_pcb_mounts.generated.scad>
include <plane_pcb_ports.generated.scad>

/* [Part] */
part = "assembly";          // [assembly, base, lid, info]
print_orientation = false;
lid_lift = 15;              // assembly view: lid raised by this much
show_pcb = true;            // assembly view: PCB model (needs `make pcb3d`)

/* [Shell] */
wall      = 2.4;
floor_t   = 3;              // keep equal to FLOOR_T in the Makefile
clear_usb = 1.0;            // board edge to inner wall on the USB-C side (-X)
clear     = 2.5;            // board edge to inner wall on the other sides
corner_r  = 4;              // outer corner radius
headroom  = 19;             // free height above the PCB top (tallest part: ~16.5 mm, Heltec USB-C)
min_above_cut = 2;          // wall material kept above the USB-C opening

/* [USB-C] */
usb_plug_w = 12.5;          // opening for the plug overmould (the receptacle
usb_plug_h = 7.5;           // mouth is ~4.7 mm behind the outer face)
usb_plug_r = 3;

/* [Antenna (SMA bulkhead, +X wall)] */
sma_d    = 6.6;             // 1/4"-36 thread + clearance
sma_flat = 0;               // > 0: double-D anti-rotation flats (distance across flats, e.g. 5.9)
sma_y    = -28;             // board frame; clear zone next to the u.FL (y = -23.4)
sma_z    = 8.5;             // centre above the PCB top (nut stays above the H6 screw head)
sma_nut  = 9.2;             // nut across corners, only for the clearance check

/* [Display window (lid)] */
// window over the OLED, placed in the lid's top view (USB-C side = left):
// display_corner = distance of the window's bottom-left corner from the
// outer left (-X) and bottom (-Y) edges of the case, display_win = its size
// (x, y). Both are measured on the narrow side of the bevel (lid underside).
display_corner  = [18, 18];
display_win     = [33, 18];
display_r       = 1;
display_chamfer = 1.5;      // outward bevel at the top face for a wider viewing angle

/* [Lid] */
lid_t     = 2;
skirt_h   = 6;
skirt_t   = 1.6;
tol       = 0.25;           // gap per side between skirt and wall
snap_bead = 0.5;            // bead height on the skirt (groove in the wall is a bit deeper)
slit_w    = 1.2;            // flex slits in the skirt
notch_w   = 12;             // pry notch in the base rim (+Y side)

$fn = 48;

// ------------------------------------------------------------ derived
inner = [pcb_size[0] + clear_usb + clear, pcb_size[1] + 2 * clear];
outer = inner + [2 * wall, 2 * wall];
inner_r = max(corner_r - wall, 0.5);

// board origin (mounts frame) relative to the cavity centre
board = [-inner[0] / 2 + clear_usb - pcb_bbox[0][0],
         -inner[1] / 2 + clear - pcb_bbox[0][1]];

boss_h  = pcb_boss_h_for(pcb_boss_h_requested, floor_t);   // raised for long inserts
pcb_bot = floor_t + boss_h;
pcb_top = pcb_bot + pcb_thickness;

usb  = pcb_port("usb_c");
ipex = pcb_port("ipex_lora");
usb_pos = [board[0] + usb[2], board[1] + usb[3], pcb_top + usb[4]];
usb_cut_top = usb_pos[2] + usb_plug_h / 2;

wall_h = max(pcb_top + headroom, usb_cut_top + min_above_cut);
groove_z = wall_h - skirt_h / 2;

sma_pos = [inner[0] / 2, board[1] + sma_y, pcb_top + sma_z];

disp = pcb_display("oled");
disp_pos = [board[0] + disp[2], board[1] + disp[3], pcb_top + disp[4]];

echo(str("CASE outer ", outer[0], " x ", outer[1], " x ", wall_h + lid_t, " mm (base ", wall_h,
         ", lid ", lid_t, "), inner ", inner[0], " x ", inner[1]));
echo(str("CASE boss ", boss_h, " mm, PCB bottom z = ", pcb_bot, ", top z = ", pcb_top,
         ", clearance to the lid ", wall_h - pcb_top, " mm above the PCB top"));
echo(str("CASE USB-C centre ", usb_pos, ", facing ", usb[5], " deg; mouth ",
         usb_pos[0] + inner[0] / 2 + wall, " mm behind the outer face"));
echo(str("CASE OLED centre ", disp_pos, ", gap glass to lid underside ", wall_h - disp_pos[2], " mm"));
echo(str("CASE SMA centre ", sma_pos, ", u.FL at ", [board[0] + ipex[2], board[1] + ipex[3]]));
if (usb[5] != 180)
    echo("WARNING: USB-C does not face -X; clear_usb is applied on the -X side");
if (sma_pos[2] + sma_nut / 2 > wall_h - skirt_h)
    echo("WARNING: SMA nut reaches the lid skirt, lower sma_z or raise headroom");

// ------------------------------------------------------------ helpers
// rounded rectangle centred at the origin
module rrect(size, r) {
    rr = min(r, min(size[0], size[1]) / 2 - 0.01);
    offset(r = rr) square([size[0] - 2 * rr, size[1] - 2 * rr], center = true);
}

// ring sticking out of the rounded rectangle (size, r) with a triangular
// profile: depth at z = zc, zero at zc +- half_h (stacked slices)
module tri_ring(size, r, zc, depth, half_h, n = 8) {
    dz = 2 * half_h / n;
    for (i = [0 : n - 1]) {
        zm = -half_h + (i + 0.5) * dz;
        d = depth * (1 - abs(zm) / half_h);
        translate([0, 0, zc + zm - dz / 2]) linear_extrude(dz + 0.001) difference() {
            offset(delta = d) rrect(size, r);
            offset(delta = -0.2) rrect(size, r);
        }
    }
}

// opening through the wall at a port: profile w x h, from `start` mm behind
// the mouth outward for `len` mm, along the port direction
module port_cut(pos, dir, w, h, r, start = 1, len = 30) {
    translate(pos) rotate([0, 0, dir]) translate([-start, 0, 0])
        rotate([0, 90, 0]) linear_extrude(len + start)
            rotate([0, 0, 90]) rrect([w, h], r);
}

module usb_cut(grow = 0, start = 1) {
    port_cut(usb_pos, usb[5], usb_plug_w + 2 * grow, usb_plug_h + 2 * grow, usb_plug_r + grow, start);
}

// window through the lid plate over the display, bevelled outward
module display_window() {
    translate([-outer[0] / 2 + display_corner[0] + display_win[0] / 2,
               -outer[1] / 2 + display_corner[1] + display_win[1] / 2, wall_h - 0.01])
        hull() {
            linear_extrude(0.01) rrect(display_win, display_r);
            translate([0, 0, lid_t + 0.01]) linear_extrude(0.01)
                offset(delta = display_chamfer) rrect(display_win, display_r);
        }
}

module sma_hole() {
    translate(sma_pos) rotate([0, 90, 0]) translate([0, 0, -1])
        linear_extrude(wall + 2) intersection() {
            circle(d = sma_d);
            if (sma_flat > 0) square([sma_d + 1, sma_flat], center = true);
        }
}

// ------------------------------------------------------------ base
module shell() {
    difference() {
        linear_extrude(wall_h) rrect(outer, corner_r);
        translate([0, 0, floor_t]) linear_extrude(wall_h) rrect(inner, inner_r);
    }
}

module base() {
    difference() {
        pcb_add_mounts(pos = [board[0], board[1], floor_t], h = pcb_boss_h_requested,
                       plate_t = floor_t, ghost = false) shell();
        usb_cut();
        sma_hole();
        // snap groove around the inside, matches the bead on the lid skirt
        tri_ring(inner, inner_r, groove_z, snap_bead + 0.15, snap_bead * 1.5 + 0.3);
        // pry notch in the outer top edge
        translate([0, outer[1] / 2, wall_h])
            cube([notch_w, wall * 1.2, 3], center = true);
    }
}

// ------------------------------------------------------------ lid
skirt_out = inner - [2 * tol, 2 * tol];
skirt_in  = skirt_out - [2 * skirt_t, 2 * skirt_t];
skirt_r   = max(inner_r - tol, 0.5);

module lid() {
    // built in its mounted position: plate on top of the wall (z = wall_h)
    difference() {
        union() {
            translate([0, 0, wall_h]) linear_extrude(lid_t) rrect(outer, corner_r);
            translate([0, 0, wall_h - skirt_h]) linear_extrude(skirt_h + 0.01) difference() {
                rrect(skirt_out, skirt_r);
                rrect(skirt_in, max(skirt_r - skirt_t, 0.3));
            }
            // snap bead, sits in the groove of the base
            tri_ring(skirt_out, skirt_r, groove_z, snap_bead, snap_bead * 1.5);
        }
        // lead-in step at the skirt foot so it finds the opening easily
        translate([0, 0, wall_h - skirt_h - 0.01]) linear_extrude(1) difference() {
            offset(delta = 1) rrect(skirt_out, skirt_r);
            offset(delta = -0.5) rrect(skirt_out, skirt_r);
        }
        display_window();
        // skirt clear of the USB-C plug opening
        usb_cut(grow = 1, start = 6);
        // flex slits near the corners (each side becomes a springy flap)
        for (sx = [-1, 1], sy = [-1, 1]) {
            // slits in the X walls (run along Y)
            translate([sx * skirt_out[0] / 2, sy * (skirt_out[1] / 2 - skirt_r - 6), wall_h - skirt_h - 0.01])
                linear_extrude(skirt_h - 1) square([4 * skirt_t, slit_w], center = true);
            // slits in the Y walls
            translate([sx * (skirt_out[0] / 2 - skirt_r - 6), sy * skirt_out[1] / 2, wall_h - skirt_h - 0.01])
                linear_extrude(skirt_h - 1) square([slit_w, 4 * skirt_t], center = true);
        }
    }
}

// ------------------------------------------------------------ output
if (part == "info") {
    // dimensions are echoed above
} else if (part == "base") {
    base();
} else if (part == "lid") {
    if (print_orientation)
        translate([0, 0, wall_h + lid_t]) rotate([180, 0, 0]) lid();
    else
        lid();
} else {
    base();
    translate([0, 0, lid_lift]) %lid();
    if (show_pcb)
        translate([board[0], board[1], floor_t])
            color("green", 0.8) pcb_model("plane_pcb.generated.stl", boss_h);
}
