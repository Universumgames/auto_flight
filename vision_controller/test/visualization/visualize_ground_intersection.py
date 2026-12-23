#!/usr/bin/env python3
"""
Interactive 3D view of GroundIntersectionBoundingBox: camera, the four corner rays and where
they hit the ground, with sliders for camera mount tilt, FOV, heading, roll, pitch, height and
the max ground distance.

The corners are computed by the real C++ code (components/camera/GroundIntersectionBoundingBox.cpp),
loaded through the vision_controller_viz shared library, so build the native suite first:

    make test_vision_controller            # from the repo root, or:
    cd vision_controller && cmake -S . -B build_native && cmake --build build_native -j

Usage (from vision_controller/):
    python3 test/visualization/visualize_ground_intersection.py [--lat 50.1 --lon 8.6]
        [--width 640 --height 480] [--tilt 30 --fov 90 ...] [--snapshot out.png] [--lib PATH]

Axes: x = east, y = north, z = up, in metres relative to the point below the plane.
Corner rays whose ground hit lies beyond the max distance (or that never reach the ground) are
clamped by the implementation; they are drawn dashed in red.

Coordinate stores lat/lon as float, which only resolves ~0.5 m at real-world latitudes. The
geometry (metres) is therefore computed with the plane at lat/lon 0/0, where floats are precise,
and the lat/lon labels with a second call at --lat/--lon.
"""

import argparse
import ctypes
import math
import pathlib
import sys

import matplotlib.pyplot as plt
import numpy as np
from matplotlib.widgets import Button, Slider

EARTH_RADIUS_M = 6371000.0
CORNER_NAMES = ["TL", "TR", "BR", "BL"]
CORNER_COLORS = ["tab:blue", "tab:orange", "tab:green", "tab:purple"]


def default_library_path():
    build_dir = pathlib.Path(__file__).resolve().parents[2] / "build_native"
    for name in ("libvision_controller_viz.dylib", "libvision_controller_viz.so", "vision_controller_viz.dll"):
        if (build_dir / name).exists():
            return build_dir / name
    return build_dir / "libvision_controller_viz.dylib"


class GroundCorners:
    """ctypes wrapper around gib_calculate_ground_corners (test/visualization/ground_intersection_viz.cpp)"""

    def __init__(self, path):
        lib = ctypes.CDLL(str(path))
        self._fn = lib.gib_calculate_ground_corners
        d = ctypes.c_double
        self._fn.argtypes = [d, d, d, d, d, d, d, ctypes.c_int, ctypes.c_int, d, d, ctypes.POINTER(d)]
        self._fn.restype = ctypes.c_int

    def lat_lon(self, lat, lon, p):
        out = (ctypes.c_double * 8)()
        self._fn(lat, lon, p["height"], p["heading"], p["roll"], p["pitch"], p["fov"],
                 p["width"], p["image_height"], p["tilt"], p["max_distance"], out)
        return [(out[2 * i], out[2 * i + 1]) for i in range(4)]

    def meters(self, p):
        """Corners as (east, north) metres, computed at lat/lon 0/0 for float precision"""
        corners = self.lat_lon(0.0, 0.0, p)
        meters_per_degree = EARTH_RADIUS_M * math.pi / 180.0
        return np.array([(lon * meters_per_degree, lat * meters_per_degree) for lat, lon in corners])


def rotation_body_to_world(heading, pitch, roll):
    """NED rotation matrix heading * pitch * roll (same order as the C++ code), for drawing the plane axes"""
    def rot(axis, deg):
        a = math.radians(deg)
        c, s = math.cos(a), math.sin(a)
        if axis == "x":
            return np.array([[1, 0, 0], [0, c, -s], [0, s, c]])
        if axis == "y":
            return np.array([[c, 0, s], [0, 1, 0], [-s, 0, c]])
        return np.array([[c, -s, 0], [s, c, 0], [0, 0, 1]])
    return rot("z", heading) @ rot("y", pitch) @ rot("x", roll)


def ned_to_plot(v):
    """(north, east, down) -> plot axes (east, north, up)"""
    return np.array([v[1], v[0], -v[2]])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--lib", type=pathlib.Path, default=None, help="path to libvision_controller_viz")
    parser.add_argument("--lat", type=float, default=50.1, help="plane latitude for the coordinate labels")
    parser.add_argument("--lon", type=float, default=8.6, help="plane longitude for the coordinate labels")
    parser.add_argument("--width", type=int, default=640, help="image width in pixels (width of cameraModule in Camera.hpp)")
    parser.add_argument("--height", type=int, default=480, help="image height in pixels (height of cameraModule in Camera.hpp)")
    parser.add_argument("--tilt", type=float, default=30.0, help="mount tilt in degrees (ScanRequest::cameraMountTiltDeg)")
    parser.add_argument("--fov", type=float, default=90.0, help="diagonal FOV in degrees (diagonalFovDeg of cameraModule in Camera.hpp)")
    parser.add_argument("--altitude", type=float, default=10.0, help="height above ground in metres")
    parser.add_argument("--heading", type=float, default=0.0)
    parser.add_argument("--roll", type=float, default=0.0)
    parser.add_argument("--pitch", type=float, default=0.0)
    parser.add_argument("--max-distance", type=float, default=20.0, help="CAMERA_MAX_DISTANCE in metres")
    parser.add_argument("--snapshot", type=pathlib.Path, help="save one image instead of opening a window")
    args = parser.parse_args()

    lib_path = args.lib or default_library_path()
    if not lib_path.exists():
        sys.exit(f"{lib_path} not found - build the native suite first: make test_vision_controller "
                 f"(or cmake -S vision_controller -B vision_controller/build_native && cmake --build ...)")
    corners = GroundCorners(lib_path)

    if args.snapshot:
        plt.switch_backend("Agg")

    fig = plt.figure(figsize=(13, 8.5))
    ax = fig.add_axes([0.0, 0.30, 0.62, 0.68], projection="3d")
    info = fig.add_axes([0.63, 0.30, 0.36, 0.68])
    info.axis("off")

    # name, label, min, max, initial
    slider_specs = [
        ("tilt", "mount tilt [°]", -30, 120, args.tilt),
        ("fov", "diagonal FOV [°]", 1, 170, args.fov),
        ("height", "height [m]", 0.5, 120, args.altitude),
        ("heading", "heading [°]", -180, 180, args.heading),
        ("roll", "roll [°] (right wing down +)", -60, 60, args.roll),
        ("pitch", "pitch [°] (nose up +)", -60, 60, args.pitch),
        ("max_distance", "max distance [m]", 1, 200, args.max_distance),
    ]
    sliders = {}
    for i, (key, label, lo, hi, init) in enumerate(slider_specs):
        slider_ax = fig.add_axes([0.22, 0.25 - i * 0.033, 0.55, 0.022])
        sliders[key] = Slider(slider_ax, label, lo, hi, valinit=init)

    reset_ax = fig.add_axes([0.82, 0.02, 0.08, 0.035])
    reset_button = Button(reset_ax, "reset")
    top_ax = fig.add_axes([0.82, 0.07, 0.08, 0.035])
    top_button = Button(top_ax, "top view")
    iso_ax = fig.add_axes([0.82, 0.12, 0.08, 0.035])
    iso_button = Button(iso_ax, "3D view")

    def params():
        p = {key: s.val for key, s in sliders.items()}
        p["width"] = args.width
        p["image_height"] = args.height
        return p

    def draw(_=None):
        p = params()
        hits = corners.meters(p)
        lat_lons = corners.lat_lon(args.lat, args.lon, p)
        camera = np.array([0.0, 0.0, p["height"]])

        # keep the user's 3D view angle across redraws
        elev, azim = ax.elev, ax.azim
        ax.cla()

        # ground quad
        quad = np.vstack([hits, hits[:1]])
        ax.plot(quad[:, 0], quad[:, 1], np.zeros(5), color="black", lw=1.5)
        ax.plot_trisurf(hits[:, 0], hits[:, 1], np.zeros(4), color="tab:cyan", alpha=0.25,
                        triangles=[[0, 1, 2], [0, 2, 3]])

        # max distance circle and nadir
        t = np.linspace(0, 2 * np.pi, 120)
        ax.plot(p["max_distance"] * np.cos(t), p["max_distance"] * np.sin(t), np.zeros_like(t),
                color="grey", lw=0.8, ls=":")
        ax.plot([0, 0], [0, 0], [0, p["height"]], color="grey", lw=0.8, ls="--")
        ax.scatter([0], [0], [0], color="grey", s=15)

        # corner rays
        for i, (east, north) in enumerate(hits):
            clamped = abs(math.hypot(east, north) - p["max_distance"]) < 1e-3 * max(1.0, p["max_distance"])
            ax.plot([0, east], [0, north], [p["height"], 0], color="red" if clamped else CORNER_COLORS[i],
                    ls="--" if clamped else "-", lw=1.6)
            ax.scatter([east], [north], [0], color=CORNER_COLORS[i], s=30)
            ax.text(east, north, 0, f" {CORNER_NAMES[i]}\n ({east:.1f}, {north:.1f})", fontsize=8)

        # plane: body axes at the camera (forward red, right green, down blue) and the camera axis
        rot = rotation_body_to_world(p["heading"], p["pitch"], p["roll"])
        axis_len = max(1.0, 0.15 * p["height"])
        for column, color in zip(range(3), ["red", "green", "blue"]):
            d = ned_to_plot(rot[:, column]) * axis_len
            ax.quiver(*camera, *d, color=color, lw=1.5, arrow_length_ratio=0.2)
        tilt = math.radians(p["tilt"])
        optical_axis = ned_to_plot(rot @ np.array([math.sin(tilt), 0.0, math.cos(tilt)]))
        ax.quiver(*camera, *(optical_axis * axis_len * 1.5), color="black", lw=1, arrow_length_ratio=0.15)
        ax.scatter(*camera, color="black", s=40)

        # equal scale on all axes so angles look right
        pts = np.vstack([np.column_stack([hits, np.zeros(4)]), [camera], [[0, 0, 0]]])
        center = (pts.max(axis=0) + pts.min(axis=0)) / 2
        radius = max(1.0, (pts.max(axis=0) - pts.min(axis=0)).max() / 2) * 1.1
        ax.set_xlim(center[0] - radius, center[0] + radius)
        ax.set_ylim(center[1] - radius, center[1] + radius)
        ax.set_zlim(0, 2 * radius)
        ax.set_box_aspect((1, 1, 1))
        ax.set_xlabel("east [m]")
        ax.set_ylabel("north [m]")
        ax.set_zlabel("up [m]")
        ax.view_init(elev=elev, azim=azim)

        # info panel
        lines = [
            f"plane  lat {args.lat:.6f}  lon {args.lon:.6f}",
            f"image  {args.width}x{args.height} px",
            "",
            f"{'':3} {'north m':>8} {'east m':>8} {'dist m':>7}  {'latitude':>11} {'longitude':>11}",
        ]
        for i, ((east, north), (lat, lon)) in enumerate(zip(hits, lat_lons)):
            lines.append(f"{CORNER_NAMES[i]:3} {north:8.2f} {east:8.2f} {math.hypot(east, north):7.2f}  "
                         f"{lat:11.6f} {lon:11.6f}")
        area = 0.5 * abs(sum(hits[i, 0] * hits[(i + 1) % 4, 1] - hits[(i + 1) % 4, 0] * hits[i, 1]
                             for i in range(4)))
        lines += [
            "",
            f"footprint area {area:.1f} m²",
            "",
            "red dashed ray = clamped to max distance",
            "(hit too far away or above the horizon)",
            "",
            "camera axes: forward red, right green,",
            "down blue, optical axis black",
        ]
        info.cla()
        info.axis("off")
        info.text(0, 1, "\n".join(lines), va="top", family="monospace", fontsize=9)
        fig.canvas.draw_idle()

    def reset(_):
        for s in sliders.values():
            s.reset()

    def set_view(elev, azim):
        ax.view_init(elev=elev, azim=azim)
        fig.canvas.draw_idle()

    for s in sliders.values():
        s.on_changed(draw)
    reset_button.on_clicked(reset)
    top_button.on_clicked(lambda _: set_view(90, -90))
    iso_button.on_clicked(lambda _: set_view(25, -60))

    ax.view_init(elev=25, azim=-60)
    draw()

    if args.snapshot:
        fig.savefig(args.snapshot, dpi=120)
        print(f"saved {args.snapshot}")
    else:
        plt.show()


if __name__ == "__main__":
    main()
