# Camera

Drives the OV camera of the Seeed XIAO ESP32S3 Sense (`Camera.{hpp,cpp}`) and
calculates which patch of ground a picture shows
(`GroundIntersectionBoundingBox.{hpp,cpp}`). The ground patch is sent back to
the flight controller as the four corners of `ScanResult::area`.

## Configuration (Kconfig)

| Option                | Default           | Meaning                                                         |
|-----------------------|-------------------|-----------------------------------------------------------------|
| `CAMERA_MODULE`       | XIAO OV2640       | Fitted camera module; selects sensor, capture size and lens FOV |
| `CAMERA_JPEG_QUALITY` | 16                | JPEG compression 0–63, lower is better quality and larger files |
| `CAMERA_MAX_DISTANCE` | 20                | Meters; ground corners farther away than this are clamped       |

The mount tilt (degrees the camera is tilted forward from looking straight down) is not configured
here: the flight controller sends it with every scan in `ScanRequest::cameraMountTiltDeg`
(flight controller Kconfig option `CAMERA_MOUNT_TILT`).

### Camera modules

The properties of each module live in `cameraModule` in `Camera.hpp`, not in Kconfig, because
they come as a set: the sensor, the capture size and the lens FOV.

| Module                    | Sensor | Capture size      | Diagonal FOV         |
|---------------------------|--------|-------------------|----------------------|
| XIAO ESP32S3 Sense OV2640 | OV2640 | UXGA 1600x1200    | 90°                  |
| OV5640                    | OV5640 | QSXGA 2560x1920   | 120°                 |

`Camera::init()` checks the sensor ID reported over SCCB against the selected module and fails
if they differ, since a wrong FOV would silently give a wrong ground footprint. The capture size
must use the whole sensor (4:3 on both sensors). On the OV5640, 16:9 sizes crop the sensor and
no longer match the lens FOV.

To add a module: add a `CAMERA_MODULE_*` entry to the Kconfig choice and a matching
`cameraModule` block in `Camera.hpp`.

## Ground footprint: what the camera sees

`Camera::getFrustumCorners(request)` returns the four ground coordinates
(lat/lon) the image corners show, in image order
**top-left, top-right, bottom-right, bottom-left** (top of image = towards
the nose). Inputs come from the `ScanRequest` the flight controller sends:
position, height above ground, heading, roll and pitch.

### The idea in one sentence

Every image corner is a ray that leaves the camera. We figure out in which
direction that ray points in the real world and where it hits the ground.
This is the flat-earth target geolocation method for small UAVs [8], [1, ch. 13],
applied to the four image corners instead of a single target pixel; the same
direct georeferencing of whole images from pose and mounting is used in
current UAS practice [9].

```
            camera
              *
             /|\
            / | \        each corner of the image
           /  |  \       is one ray leaving the camera
          /   |h  \
         /    |    \
  ------x-----+-----x------  ground
     corner         corner
```

### Conventions

- **World frame: North-East-Down (NED).** x points north, y east, z down,
  the usual frame for aircraft [1, ch. 2].
- **Body frame: Forward-Right-Down.** x out of the nose, y out of the right
  wing, z out of the belly [1, ch. 2].
- **Angles (degrees):** heading clockwise from north, pitch positive nose up,
  roll positive right wing down [1, ch. 2].
- The ground is assumed to be **flat**, lying `heightAboveGround` below
  the camera.

### Step 1: field of view → corner directions

In the pinhole camera model [2, ch. 6], a point at image position
$(u, v)$ (measured from the image center, scaled so the image edge sits at
$\tan(\text{half FOV})$) lies on the ray $(u, v, 1)$. So we only need the
tangent of half the FOV in both directions.

The module's `diagonalFovDeg` is the diagonal FOV, which is how lens datasheets usually give
it [3]. The image diagonal is split into width and height with Pythagoras.
Because the tangent scales linearly across the flat sensor, we can split
the tangent the same way:

$$
d = \sqrt{w^2 + h^2}, \qquad
\tan\tfrac{\alpha_h}{2} = \tan\tfrac{\alpha_d}{2} \cdot \frac{w}{d}, \qquad
\tan\tfrac{\alpha_v}{2} = \tan\tfrac{\alpha_d}{2} \cdot \frac{h}{d}
$$

For a camera looking straight down, the four corner rays in the body frame
are then

$$
\vec r = \left(\pm\tan\tfrac{\alpha_v}{2},\ \pm\tan\tfrac{\alpha_h}{2},\ 1\right)
\quad\text{(forward, right, down)}
$$

i.e. "for every meter down, the corner is this many meters forward and this
many meters to the side".

### Step 2: rotate the ray into the world

A rotation turns a direction without changing its length. Each of the
three basic rotations spins the vector around one axis [1, ch. 2], [4]:

$$
R_x(\phi) = \begin{pmatrix}1&0&0\\0&\cos\phi&-\sin\phi\\0&\sin\phi&\cos\phi\end{pmatrix},\quad
R_y(\theta) = \begin{pmatrix}\cos\theta&0&\sin\theta\\0&1&0\\-\sin\theta&0&\cos\theta\end{pmatrix},\quad
R_z(\psi) = \begin{pmatrix}\cos\psi&-\sin\psi&0\\\sin\psi&\cos\psi&0\\0&0&1\end{pmatrix}
$$

They are applied from the inside out: first how the camera sits in the
plane, then how the plane sits in the world:

$$
\vec r_{\text{world}} =
R_z(\text{heading}) \cdot R_y(\text{pitch}) \cdot R_x(\text{roll}) \cdot
R_y(\text{mount tilt}) \cdot \vec r
$$

This is the standard yaw-pitch-roll (3-2-1) order used for aircraft [1, ch. 2], [4].
In code each rotation is a GLM quaternion (`glm::angleAxis` around the
right axis for mount tilt and pitch, forward for roll, down for heading),
multiplied in the same order in `cornerRayInWorld`. `glm::angleAxis`
follows the right-hand rule, which gives exactly the matrices above.

**Why the mount tilt is a pitch rotation:** tilting the camera forward
turns its straight-down ray towards the nose, around the right-wing axis.
That is exactly what raising the nose does, so it uses the same rotation.
(When the nose goes up, the belly turns to face forward.)

### Step 3: where does the ray hit the ground?

The camera sits $h$ meters above the ground. The ray
$\vec r_{\text{world}} = (n, e, d)$ goes $d$ meters down per step, so it
needs $t = h / d$ steps to reach the ground [5], [8]:

$$
t = \frac{h}{d}, \qquad
\Delta_{\text{north}} = t \cdot n, \qquad
\Delta_{\text{east}} = t \cdot e
$$

If $d \le 0$ the ray points at or above the horizon and never hits the
ground. If the hit is farther away than `CAMERA_MAX_DISTANCE`, it would
stretch the quad into something huge and meaningless. In both cases the
corner is placed at `CAMERA_MAX_DISTANCE` in the ray's horizontal direction
(`intersectGround`).

### Step 4: meters → latitude/longitude

For the short distances here (tens of meters), the earth can be treated as
flat around the plane (equirectangular approximation [6]). One radian of
latitude is one earth radius $R$ long; lines of longitude get closer
together towards the poles by $\cos(\text{lat})$:

$$
\Delta\text{lat} = \frac{\Delta_{\text{north}}}{R} \cdot \frac{180}{\pi}, \qquad
\Delta\text{lon} = \frac{\Delta_{\text{east}}}{R \cos(\text{lat})} \cdot \frac{180}{\pi}, \qquad
R = 6\,371\,000\ \text{m}\ [7]
$$

The error of this approximation is far below GPS accuracy at these
distances.

### Worked example

Height $h = 10$ m, diagonal FOV $90°$, 640×480, level flight, heading north,
mount tilt $0°$:

- $d = 800$, $\tan 45° = 1$ → $\tan\frac{\alpha_h}{2} = 0.8$, $\tan\frac{\alpha_v}{2} = 0.6$
- top-left ray: $(0.6, -0.8, 1)$, no rotation needed
- $t = 10 / 1 = 10$ → hit $6$ m north, $8$ m west

So the camera sees a 12 m × 16 m rectangle. With heading $90°$ the same
rectangle turns to face east. With $30°$ mount tilt it moves forward and
becomes a trapezoid that is wider at the far edge (the far corners get
clamped to 20 m).

### Limitations

- **Flat ground.** Hills or slopes shift the real footprint.
- **No lens distortion.** A wide-angle lens bends straight lines near the
  image edges. Correcting this would need camera calibration [2, ch. 7].
- **Sign conventions of the IMU.** The math expects the conventions above.
  If `Gyroscope::getGroundAngle` reports pitch or roll with the opposite
  sign, flip it before building the `ScanRequest`.
- **Timing.** Attitude and position are taken when the request was sent,
  not at the exact moment the shutter fires.

## Sources

1. R. W. Beard, T. W. McLain, *Small Unmanned Aircraft: Theory and
   Practice*, Princeton University Press, 2012. Ch. 2 (coordinate frames,
   NED, rotation matrices, Euler angles) and ch. 13 (camera models and
   geolocation of points seen by an onboard camera).
2. R. Hartley, A. Zisserman, *Multiple View Geometry in Computer Vision*,
   2nd ed., Cambridge University Press, 2004. Ch. 6 (pinhole camera
   model), ch. 7 (calibration, lens distortion).
3. Wikipedia, "Angle of view": <https://en.wikipedia.org/wiki/Angle_of_view>
   (horizontal, vertical and diagonal FOV and their relation to sensor size).
4. J. Diebel, *Representing Attitude: Euler Angles, Unit Quaternions, and
   Rotation Vectors*, Stanford University, 2006.
5. Wikipedia, "Line–plane intersection":
   <https://en.wikipedia.org/wiki/Line%E2%80%93plane_intersection>
6. C. Veness, "Calculate distance, bearing and more between
   Latitude/Longitude points" (section "Equirectangular approximation"),
   Movable Type Scripts: <https://www.movable-type.co.uk/scripts/latlong.html>
7. H. Moritz, "Geodetic Reference System 1980", *Journal of Geodesy* 74,
   2000, pp. 128–133 (mean earth radius $R_1 = 6\,371\,008.8$ m).
8. D. B. Barber, J. D. Redding, T. W. McLain, R. W. Beard, C. N. Taylor,
   "Vision-based Target Geo-location using a Fixed-wing Miniature Air
   Vehicle", *Journal of Intelligent and Robotic Systems* 47(4), 2006,
   pp. 361–382. <https://doi.org/10.1007/s10846-006-9088-7>
   (ray through an image pixel rotated from camera to NED frame and
   intersected with flat ground; earlier version: J. D. Redding et al.,
   *Proc. American Control Conference*, 2006, pp. 2862–2867,
   <https://doi.org/10.1109/ACC.2006.1657153>).
9. C. A. M. Correia, F. A. A. Andrade, A. Sivertsen, I. P. Guedes,
   M. F. Pinto, A. G. Manhães, D. B. Haddad, "Comprehensive Direct
   Georeferencing of Aerial Images for Unmanned Aerial Systems
   Applications", *Sensors* 22(2), 604, 2022.
   <https://doi.org/10.3390/s22020604> (direct georeferencing of UAV
   images from camera parameters, mounting and attitude).
