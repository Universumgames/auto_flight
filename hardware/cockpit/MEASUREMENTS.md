# Cockpit – measurements of the real part

Measured by hand on the real cockpit / fuselage. The 3D scan
(`model_prep/cleaned/cockpit_clean.stl`) deviates from these, so
`cockpit_clone.scad` corrects the fitted scan sections (`stations_scan`) to
match them (`[Shape]` section).

| Measurement | Real part | Scan fit | Parameter in `cockpit_clone.scad` |
|---|---|---|---|
| Overall width at the widest point (x ≈ 210) | **95.5 mm** | 92.4 mm | `width_max = 95.5` |
| Width at the rear bend (where the 45° rear bevel meets the base) | **74 mm** | ~78 mm | `rear_width = 74` |
| Underside width at the nose end, where the arc of the 45° nose chamfer meets the sides | **62 mm** | ~67 mm at x = 34 | `front_width = 62` |
| How far behind the centre-line bend (x = 24) the arc meets the sides | *not measured yet* (default 10 mm) | – | `nose_arc_depth = 10` |
| Height of the nose end above the flat base, directly above the nose chamfer bend (x ≈ 24, not counting the 45° chamfer) | **20 mm** | ~20.4 mm (19.2 after the height scaling) | `front_height = 20` |
| Height of the 45° nose chamfer face (the overhang), from the straight base edge at x ≈ 24 up, not counting the nose tab | **16 mm** | ~13.9 mm | `nose_overhang = 16` |
| Nose tab: how far it sticks out in front of the nose overhang (top edge of the chamfer face, x ≈ 8) | **11 mm** | 8 mm | `tab_len = 11` |
| Nose tab height | **10 mm** | 10 mm (10.5 at the rear end) | `tab_h = 10` |
| Nose tab width | **18 mm** | 18 mm | `tab_w = 18` |
| Nose tab: length of its flat underside (from its front) | **26 mm** | ~27 mm | `tab_flat = 26` |
| Nose tab: depth of its underside below the straight base edge | **4 mm** | 5.5 mm | `tab_drop = 4` |
| Nose tab: length over which the underside rises back into the base | **13 mm** | ~16 mm | `tab_taper = 13` |
| Height of the highest point (x ≈ 210 mm from the nose tab edge) above the flat base | **50 mm** | 53.2 mm | `height_max = 50` |
| Length of the 45° rear bevel face (centre line, rear bend to top edge) | **35 mm** | ~41.6 mm | `bevel_len = 35` |

How the model applies them:

- **Width:** all half widths are scaled by 95.5 / 92.4, so the nose is
  about 3 % wider too. From `rear_taper_x0` (250) back, the sides narrow
  linearly to `rear_width` at the bend (x ≈ 327.6). From `front_taper_x0`
  (55) forward, they widen linearly to `front_width` at the nose chamfer
  (x = 24); in front of that the widening stays constant.
- **Height:** all heights above the base plane (z = 9) are scaled by
  50 / 53.2, so the nose and the rear get about 6 % lower too. From
  `front_taper_x0` (55) forward, the top is then raised linearly to
  `front_height` at the nose chamfer bend (x = 24); in front of that the
  raise stays constant.
- **Nose overhang:** in front of the bend the top is at least the straight
  line from 16 mm (x = 8, the top edge of the chamfer face) to 20 mm
  (x = 24), so the chamfer face ends 16 mm above the base edge.
- **Bevel length:** from `rear_top_x0` (290) back, the top is lowered
  linearly. The bevel face then runs from x ≈ 327.6 (z ≈ 10.6) to x ≈ 352.3
  (z ≈ 35.3), and the overall length goes from ~357 to ~352.3 mm.
- **Nose tab:** its front is at x = 8 − 11 = −3 (it was at x = 0). Its
  underside is flat at z = 5 (`tab_z0` = base 9 − 4) up to x = 23, then
  rises to the base plane at x = 36; the top is at z = 15. The rising
  wedge reaches under the floor plate (which starts at x ≈ 28.4) and is
  part of the tab print, so the floor keeps its flat bottom.

- **Nose chamfer shape:** the 45° face is part of an upright 45° cone, so it is
  round seen from above and 45° seen from the side. On the centre line it
  meets the base at x = 24, and the arc meets the sides `nose_arc_depth`
  further back (x = 34), where the body is `front_width` = 62 mm wide. The
  cone radius follows from those two values (53 mm). The nose sides are
  narrowed from x = 55 forward to reach the 62 mm (the scan is ~67 mm
  there).

Not yet measured / taken from the scan: everything else (the shape of the
height and width profiles between the measured points, the length of the tab behind the overhang, base plane height).
