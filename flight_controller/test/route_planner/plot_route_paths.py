#!/usr/bin/env python3
"""
Plot the route planner output written by the RoutePlannerVisualization test.

Usage:
    ./build_native/flight_controller_test --gtest_filter='RoutePlannerVisualization*'
    python3 test/route_planner/plot_route_paths.py route_planner_paths.json [--save out.png]
        [--shape TEXT] [--alignment {horizontal,vertical}] [--view-height INCHES] [--fit]

If the figure is taller than --view-height, the window shows a part of it and can be scrolled
vertically (mouse wheel / trackpad, arrow keys, page up/down, home/end). --fit instead scales the
whole figure down to fit the window height.

One row per shape and lane alignment (horizontal / vertical), one column per corner option. Coordinates are converted to local
meters (east/north of the shape's south-west corner) so distances and turn shapes are
shown undistorted.

Waypoints are drawn in the color and marker of their type (scan, transit, takeoff, landing). A
path segment is a scan segment if both of its ends are scan waypoints, otherwise it takes the
color of its non-scan end.
"""

import argparse
import json
import math
import sys

import matplotlib.pyplot as plt

METERS_PER_DEGREE_LAT = 111320.0

# WaypointType (packets.jtd.json) -> color, marker. The colors stay distinguishable with color
# vision deficiencies; the markers differ as well so the type never depends on color alone.
WAYPOINT_STYLES = {
    "scan": ("#2a78d6", "o"),
    "transit": ("#eb6834", "D"),
    "takeoff": ("#1baf7a", "P"),
    "landing": ("#4a3aa7", "X"),
}
UNKNOWN_STYLE = ("dimgrey", "o")  # types added to the schema later


def to_local_meters(points, origin_lon, origin_lat):
    """Equirectangular projection around the origin, good enough for a few hundred meters."""
    meters_per_degree_lon = METERS_PER_DEGREE_LAT * math.cos(math.radians(origin_lat))
    xs = [(lon - origin_lon) * meters_per_degree_lon for lon, _ in points]
    ys = [(lat - origin_lat) * METERS_PER_DEGREE_LAT for _, lat in points]
    return xs, ys


def format_length(meters):
    return f"{meters / 1000:.2f} km" if meters >= 1000 else f"{meters:.0f} m"


def segment_type(start_type, end_type):
    """Type of the path segment between two waypoints, see the module docstring."""
    return end_type if start_type == "scan" else start_type


def plot_path(ax, px, py, types):
    for i in range(1, len(px)):
        color, _ = WAYPOINT_STYLES.get(segment_type(types[i - 1], types[i]), UNKNOWN_STYLE)
        ax.plot(px[i - 1:i + 1], py[i - 1:i + 1], color=color, linewidth=1.5, zorder=2)
    for waypoint_type in dict.fromkeys(types):
        color, marker = WAYPOINT_STYLES.get(waypoint_type, UNKNOWN_STYLE)
        indices = [i for i, t in enumerate(types) if t == waypoint_type]
        ax.plot([px[i] for i in indices], [py[i] for i in indices], color=color, linestyle="none", marker=marker,
                markersize=5, markeredgecolor="white", markeredgewidth=0.5, zorder=4, label=waypoint_type)


def legend_entries(axes):
    """Legend handles of all axes by label: not every path contains every waypoint type."""
    entries = {}
    for ax in axes:
        for handle, label in zip(*ax.get_legend_handles_labels()):
            entries.setdefault(label, handle)
    order = ["shape", "footprint", "sweep lines", *WAYPOINT_STYLES]
    labels = sorted(entries, key=lambda label: order.index(label) if label in order else len(order))
    return [entries[label] for label in labels], labels


def plot_shape_row(axes_row, shape_data, corner_names, footprint):
    shape = shape_data["shape"]
    alignment = shape_data.get("alignment", "horizontal")
    title = f"{shape_data['name']} - {alignment}"
    origin_lon = min(lon for lon, _ in shape)
    origin_lat = min(lat for _, lat in shape)

    closed_shape = shape + shape[:1]
    shape_x, shape_y = to_local_meters(closed_shape, origin_lon, origin_lat)

    for ax, corner in zip(axes_row, corner_names):
        ax.fill(shape_x, shape_y, color="tab:green", alpha=0.12, zorder=0)
        ax.plot(shape_x, shape_y, color="tab:green", linewidth=1.5, label="shape", zorder=1)

        for i, line in enumerate(shape_data["sweepLines"]):
            lx, ly = to_local_meters(line, origin_lon, origin_lat)
            # camera footprint around each sweep line
            if alignment == "vertical":
                ax.fill_betweenx(ly, [x - footprint / 2 for x in lx], [x + footprint / 2 for x in lx],
                                 color="grey", alpha=0.08, zorder=0,
                                 label="footprint" if i == 0 else None)
            else:
                ax.fill_between(lx, [y - footprint / 2 for y in ly], [y + footprint / 2 for y in ly],
                                color="grey", alpha=0.08, zorder=0,
                                label="footprint" if i == 0 else None)
            ax.plot(lx, ly, color="grey", linestyle=":", linewidth=0.8, zorder=1,
                    label="sweep lines" if i == 0 else None)

        path = shape_data["paths"].get(corner, [])
        if path:
            px, py = to_local_meters(path, origin_lon, origin_lat)
            # older JSON files have no waypoint types, everything was a scan waypoint then
            types = shape_data.get("waypointTypes", {}).get(corner) or ["scan"] * len(path)
            plot_path(ax, px, py, types)
            ax.plot(px[0], py[0], marker="^", color="black", markersize=10, zorder=3, label="start")
            ax.plot(px[-1], py[-1], marker="s", color="black", markersize=9, zorder=3, label="end")
            length = shape_data.get("pathLengthsMeters", {}).get(corner)
            if length is None:
                # older JSON files without the length calculated by the route planner test
                length = sum(math.hypot(px[i] - px[i - 1], py[i] - py[i - 1]) for i in range(1, len(px)))
            ax.set_title(f"{title}\n{corner} ({len(path)} points, {format_length(length)})", fontsize=9)
        else:
            ax.set_title(f"{title}\n{corner} (no path)", fontsize=9, color="tab:red")

        ax.set_aspect("equal", adjustable="datalim")
        ax.grid(True, linewidth=0.3)
        ax.tick_params(labelsize=7)


class VerticalScroller:
    """Shows a tall figure in a shorter window and moves the axes when scrolling.

    Works with every interactive backend (also the native macOS one, which has no scrollbars).
    The axes layout is computed once on the full-height figure and stored in inches, so the
    window can be resized freely afterwards.
    """

    HEADER_IN = 0.45  # space for the suptitle
    FOOTER_IN = 0.35  # space for the legend

    def __init__(self, fig, view_height):
        self.fig = fig
        width, full_height = fig.get_size_inches()
        # axes positions in inches, measured from the top of the full figure
        self.layout = []
        for ax in fig.axes:
            x, y, w, h = ax.get_position().bounds
            self.layout.append((ax, x, full_height * (1 - y - h), h * full_height, w))
        self.content_height = full_height
        self.offset = 0.0
        fig.set_size_inches(width, view_height, forward=True)
        fig.canvas.mpl_connect("scroll_event", self.on_scroll)
        fig.canvas.mpl_connect("key_press_event", self.on_key)
        fig.canvas.mpl_connect("resize_event", lambda _event: self.apply())
        self.apply()

    def visible_height(self):
        return self.fig.get_size_inches()[1] - self.HEADER_IN - self.FOOTER_IN

    def scroll_to(self, offset):
        max_offset = max(0.0, self.content_height - self.visible_height())
        self.offset = min(max(offset, 0.0), max_offset)
        self.apply()
        self.fig.canvas.draw_idle()

    def apply(self):
        fig_height = self.fig.get_size_inches()[1]
        for ax, x, top, h, w in self.layout:
            top_in_view = self.HEADER_IN + top - self.offset
            ax.set_position((x, 1 - (top_in_view + h) / fig_height, w, h / fig_height))
            visible = top_in_view + h > self.HEADER_IN and top_in_view < fig_height - self.FOOTER_IN
            ax.set_visible(visible)

    def on_scroll(self, event):
        self.scroll_to(self.offset - event.step * 0.6)

    def on_key(self, event):
        page = self.visible_height() * 0.9
        steps = {"down": 1.0, "up": -1.0, "pagedown": page, "pageup": -page, " ": page}
        if event.key in steps:
            self.scroll_to(self.offset + steps[event.key])
        elif event.key == "home":
            self.scroll_to(0)
        elif event.key == "end":
            self.scroll_to(self.content_height)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("json_file", nargs="?", default="route_planner_paths.json",
                        help="output of the RoutePlannerVisualization test")
    parser.add_argument("--save", metavar="FILE", help="write the figure to FILE instead of opening a window")
    parser.add_argument("--shape", action="append",
                        help="only plot shapes whose name contains this text (repeatable)")
    parser.add_argument("--alignment", action="append", choices=["horizontal", "vertical"],
                        help="only plot this lane alignment (repeatable)")
    parser.add_argument("--view-height", type=float, default=9.0, metavar="INCHES",
                        help="window height; taller figures become scrollable (default: 9)")
    parser.add_argument("--fit", action="store_true",
                        help="scale the whole figure down to --view-height instead of scrolling")
    args = parser.parse_args()

    with open(args.json_file) as f:
        data = json.load(f)

    shapes = data["shapes"]
    if args.shape:
        shapes = [s for s in shapes if any(f in s["name"] for f in args.shape)]
    if args.alignment:
        shapes = [s for s in shapes if s.get("alignment", "horizontal") in args.alignment]
    if not shapes:
        sys.exit("no shapes to plot")

    corner_names = []
    for s in shapes:
        for name in s["paths"]:
            if name not in corner_names:
                corner_names.append(name)

    fig_width, fig_height = 4.5 * len(corner_names), 4 * len(shapes)
    if args.fit and not args.save and fig_height > args.view_height:
        scale = args.view_height / fig_height
        fig_width, fig_height = fig_width * scale, args.view_height
    fig, axes = plt.subplots(len(shapes), len(corner_names), figsize=(fig_width, fig_height), squeeze=False)
    for row, shape_data in zip(axes, shapes):
        plot_shape_row(row, shape_data, corner_names, data.get("footprintMeters", 40))

    handles, labels = legend_entries(axes.flat)
    title = f"overlap {data.get('overlapPercentage')} %, axes in meters"
    scrollable = not args.save and not args.fit and fig_height > args.view_height
    if scrollable:
        # title and legend stay fixed at the top / bottom of the window, only the axes scroll
        fig.tight_layout()
        title += "  (scroll / arrow keys / page up+down / home+end)"
    else:
        fig.tight_layout(rect=(0, 0.03, 1, 0.98))
    fig.legend(handles, labels, loc="lower center", ncol=len(labels), fontsize=8)
    fig.suptitle(title, fontsize=10)

    if args.save:
        fig.savefig(args.save, dpi=150)
        print(f"saved {args.save}")
    else:
        scroller = VerticalScroller(fig, args.view_height) if scrollable else None  # noqa: F841 keep alive
        plt.show()


if __name__ == "__main__":
    main()
