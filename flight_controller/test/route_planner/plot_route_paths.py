#!/usr/bin/env python3
"""
Compare the routes written by the RoutePlannerVisualization test.

Usage:
    ./build_native/flight_controller_test --gtest_filter='RoutePlannerVisualization*'
    python3 test/route_planner/plot_route_paths.py route_planner_paths.json
        [--algorithm NAME] [--corner NAME] [--alignment NAME] [--shape TEXT]
        [--save out.png] [--view-width INCHES] [--view-height INCHES] [--fit]

The test plans every shape with every available algorithm, lane alignment and corner option. The window
shows one row per shape and lane alignment and one column per algorithm and corner option, so algorithms
and options can be compared side by side. The drop-downs at the top (Algorithms, Corner options, Lane
alignments, Shapes) select which of them are shown; each is a multi-select list, click its button to open
or close it. --algorithm, --corner, --alignment and --shape (all repeatable) set the initial selection,
with --save they select what is written to the image (no drop-downs then).

If the rows don't fit into the window they can be scrolled vertically (mouse wheel / trackpad, arrow keys,
page up/down, home/end). --fit instead shrinks the rows so all of them fit.

Coordinates are converted to local meters (east/north of the shape's south-west corner) so distances and
turn shapes are shown undistorted. Waypoints are drawn in the color and marker of their type (scan,
transit, takeoff, landing). For the boustrophedon cell decomposition the cells are drawn as well: dashed
outlines, numbered in the order the planner returns them. A path segment is a scan segment if both of its ends are scan waypoints,
otherwise it takes the color of its non-scan end. The camera footprint is drawn around every scan lane,
no-fly zones in red.
"""

import argparse
import json
import math
import sys

import matplotlib.pyplot as plt
from matplotlib.widgets import Button, CheckButtons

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
# cells of the boustrophedon cell decomposition, only drawn for that algorithm
CELL_ALGORITHM = "boustrophedon_cell_decomposition"
CELL_COLOR = "#7d3c98"
LEGEND_ORDER = ["shape", "no-fly zone", "cell", "footprint", "scan lanes", *WAYPOINT_STYLES, "start", "end"]

# layout in inches
CELL_MIN_WIDTH = 3.2
CELL_ASPECT = 0.95  # cell height / cell width
CELL_PAD = {"left": 0.5, "right": 0.15, "top": 0.7, "bottom": 0.35}
HEADER_INTERACTIVE = 0.95  # drop-down buttons + title
HEADER_STATIC = 0.45  # title only
FOOTER = 0.4  # legend


# ---------------------------------------------------------
# Data
# ---------------------------------------------------------

def display_name(name):
    return name.replace("_", " ")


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


def scan_lanes(xs, ys, types):
    """Scan lanes of a path: the planners always emit a lane as a pair of consecutive scan waypoints."""
    lanes, i = [], 0
    while i + 1 < len(types):
        if types[i] == "scan" and types[i + 1] == "scan":
            lanes.append(((xs[i], ys[i]), (xs[i + 1], ys[i + 1])))
            i += 2
        else:
            i += 1
    return lanes


class RouteData:
    def __init__(self, data):
        self.overlap = data.get("overlapPercentage")
        self.footprint = data.get("footprintMeters", 40)
        self.algorithms = data["algorithms"]
        self.corner_options = data["cornerOptions"]
        self.lane_alignments = data["laneAlignments"]
        self.shapes = {s["name"]: s for s in data["shapes"]}
        self.routes = {}
        for shape in data["shapes"]:
            for route in shape["routes"]:
                key = (shape["name"], route["algorithm"], route["laneAlignment"], route["cornerOption"])
                self.routes[key] = route

    @staticmethod
    def load(file):
        with open(file) as f:
            data = json.load(f)
        if "routes" not in (data.get("shapes") or [{}])[0]:
            sys.exit(f"{file} has the old format, re-run the RoutePlannerVisualization test")
        return RouteData(data)


# ---------------------------------------------------------
# Plotting one cell (shape x alignment x algorithm x corner option)
# ---------------------------------------------------------

def plot_path(ax, px, py, types):
    for i in range(1, len(px)):
        color, _ = WAYPOINT_STYLES.get(segment_type(types[i - 1], types[i]), UNKNOWN_STYLE)
        ax.plot(px[i - 1:i + 1], py[i - 1:i + 1], color=color, linewidth=1.5, zorder=2)
    for waypoint_type in dict.fromkeys(types):
        color, marker = WAYPOINT_STYLES.get(waypoint_type, UNKNOWN_STYLE)
        indices = [i for i, t in enumerate(types) if t == waypoint_type]
        ax.plot([px[i] for i in indices], [py[i] for i in indices], color=color, linestyle="none", marker=marker,
                markersize=4, markeredgecolor="white", markeredgewidth=0.5, zorder=4, label=waypoint_type)


def plot_footprints(ax, lanes, footprint):
    for i, ((x0, y0), (x1, y1)) in enumerate(lanes):
        length = math.hypot(x1 - x0, y1 - y0)
        if length == 0:
            continue
        # perpendicular offset of half the footprint on both sides of the lane
        ox, oy = -(y1 - y0) / length * footprint / 2, (x1 - x0) / length * footprint / 2
        ax.fill([x0 + ox, x1 + ox, x1 - ox, x0 - ox], [y0 + oy, y1 + oy, y1 - oy, y0 - oy],
                color="grey", alpha=0.08, linewidth=0, zorder=0, label="footprint" if i == 0 else None)
        ax.plot([x0, x1], [y0, y1], color="grey", linestyle=":", linewidth=0.8, zorder=1,
                label="scan lanes" if i == 0 else None)


def plot_decomposition_cells(ax, cells, origin_lon, origin_lat):
    """Cell outlines; where two cells meet, the shared vertical edge is where one ends and the next starts."""
    for i, cell in enumerate(cells):
        cx, cy = to_local_meters(cell + cell[:1], origin_lon, origin_lat)
        ax.fill(cx, cy, color=CELL_COLOR, alpha=0.06 if i % 2 == 0 else 0.14, linewidth=0, zorder=0)
        ax.plot(cx, cy, color=CELL_COLOR, linestyle="--", linewidth=1, zorder=1, label="cell" if i == 0 else None)
        # number at the center of the cell's bounding box, the cells are monotone so it lies inside for most
        ax.text((min(cx) + max(cx)) / 2, (min(cy) + max(cy)) / 2, str(i), color=CELL_COLOR, fontsize=8,
                fontweight="bold", ha="center", va="center", zorder=5)


def plot_cell(ax, data, shape_name, alignment, algorithm, corner):
    shape_data = data.shapes[shape_name]
    shape = shape_data["shape"]
    origin_lon = min(lon for lon, _ in shape)
    origin_lat = min(lat for _, lat in shape)

    shape_x, shape_y = to_local_meters(shape + shape[:1], origin_lon, origin_lat)
    ax.fill(shape_x, shape_y, color="tab:green", alpha=0.12, zorder=0)
    ax.plot(shape_x, shape_y, color="tab:green", linewidth=1.5, label="shape", zorder=1)
    for i, zone in enumerate(shape_data.get("noFlyZones", [])):
        zx, zy = to_local_meters(zone + zone[:1], origin_lon, origin_lat)
        ax.fill(zx, zy, color="tab:red", alpha=0.25, zorder=1, label="no-fly zone" if i == 0 else None)
    if algorithm == CELL_ALGORITHM:
        plot_decomposition_cells(ax, shape_data.get("cells", []), origin_lon, origin_lat)

    title = f"{shape_name} - {display_name(alignment)}\n{display_name(algorithm)}\n{display_name(corner)}"
    route = data.routes.get((shape_name, algorithm, alignment, corner))
    path = route["path"] if route else []
    if path:
        px, py = to_local_meters(path, origin_lon, origin_lat)
        types = route.get("waypointTypes") or ["scan"] * len(path)
        plot_footprints(ax, scan_lanes(px, py, types), data.footprint)
        plot_path(ax, px, py, types)
        ax.plot(px[0], py[0], marker="^", color="black", markersize=9, zorder=3, label="start")
        ax.plot(px[-1], py[-1], marker="s", color="black", markersize=8, zorder=3, label="end")
        length = route.get("lengthMeters")
        if length is None:
            length = sum(math.hypot(px[i] - px[i - 1], py[i] - py[i - 1]) for i in range(1, len(px)))
        ax.set_title(f"{title} ({len(path)} points, {format_length(length)})", fontsize=8)
    else:
        ax.set_title(f"{title} (no path)", fontsize=8, color="tab:red")

    ax.set_aspect("equal", adjustable="datalim")
    ax.grid(True, linewidth=0.3)
    ax.tick_params(labelsize=7)


def legend_entries(axes):
    """Legend handles of all axes by label: not every cell contains every element."""
    entries = {}
    for ax in axes:
        for handle, label in zip(*ax.get_legend_handles_labels()):
            entries.setdefault(label, handle)
    labels = sorted(entries, key=lambda l: LEGEND_ORDER.index(l) if l in LEGEND_ORDER else len(LEGEND_ORDER))
    return [entries[label] for label in labels], labels


# ---------------------------------------------------------
# Multi-select drop-down built from matplotlib widgets (works with every backend)
# ---------------------------------------------------------

class MultiSelectDropdown:
    BUTTON_WIDTH = 2.6
    BUTTON_HEIGHT = 0.32
    ROW_HEIGHT = 0.24
    TOP = 0.1

    def __init__(self, viewer, index, title, options, selected):
        self.viewer = viewer
        self.index = index
        self.title = title
        self.options = options
        self.selected = [o for o in options if o in selected]
        fig = viewer.fig

        self.button_ax = fig.add_axes((0, 0, 0.1, 0.1))
        self.button_ax.set_zorder(500)
        self.button = Button(self.button_ax, self.button_label(), color="0.93", hovercolor="0.85")
        self.button.label.set_fontsize(9)
        self.button.on_clicked(lambda _event: self.set_open(not self.is_open()))

        labels = [display_name(o) for o in options]
        self.panel_width = max(self.BUTTON_WIDTH, 0.4 + 0.075 * max(len(label) for label in labels))
        self.panel_ax = fig.add_axes((0, 0, 0.1, 0.1))
        self.panel_ax.set_zorder(1000)
        self.check = CheckButtons(self.panel_ax, labels, [o in self.selected for o in options])
        for text in self.check.labels:
            text.set_fontsize(9)
        self.check.on_clicked(self.on_check)
        self.panel_ax.set_visible(False)

    def button_label(self):
        return f"{self.title} ({len(self.selected)}/{len(self.options)}) ▾"

    def is_open(self):
        return self.panel_ax.get_visible()

    def set_open(self, open_):
        if open_:
            self.viewer.close_dropdowns()
        self.panel_ax.set_visible(open_)
        self.viewer.fig.canvas.draw_idle()

    def on_check(self, _label):
        status = self.check.get_status()
        self.selected = [o for o, active in zip(self.options, status) if active]
        self.button.label.set_text(self.button_label())
        self.viewer.rebuild()

    def place(self):
        left = 0.15 + self.index * (self.BUTTON_WIDTH + 0.15)
        self.button_ax.set_position(self.viewer.rect(left, self.TOP, self.BUTTON_WIDTH, self.BUTTON_HEIGHT))
        panel_height = self.ROW_HEIGHT * len(self.options) + 0.1
        self.panel_ax.set_position(self.viewer.rect(left, self.TOP + self.BUTTON_HEIGHT + 0.03, self.panel_width,
                                                     panel_height))


# ---------------------------------------------------------
# Viewer: grid of cells, drop-downs, scrolling
# ---------------------------------------------------------

class Viewer:
    """Rows: shape x lane alignment, columns: algorithm x corner option, all positioned in inches."""

    def __init__(self, data, selection, interactive, size, fit=False):
        self.data = data
        self.interactive = interactive
        self.fit = fit
        self.offset = 0.0  # vertical scroll position in inches
        self.header = HEADER_INTERACTIVE if interactive else HEADER_STATIC
        self.cells = []  # (axes, row, column)
        self.legend = None
        self.fig = plt.figure(figsize=size)

        # opaque bands so scrolled cells don't draw over the drop-downs and the legend
        self.header_band = self.fig.add_axes((0, 0, 1, 1))
        self.footer_band = self.fig.add_axes((0, 0, 1, 1))
        for band in (self.header_band, self.footer_band):
            band.set_axis_off()
            band.set_zorder(400)
            band.add_patch(plt.Rectangle((0, 0), 1, 1, transform=band.transAxes, color="white", zorder=0))
        self.title = self.fig.text(0.5, 1, "", ha="center", va="center", fontsize=10, zorder=450)

        categories = [
            ("Algorithms", data.algorithms, selection["algorithm"]),
            ("Corner options", data.corner_options, selection["corner"]),
            ("Lane alignments", data.lane_alignments, selection["alignment"]),
            ("Shapes", list(data.shapes), selection["shape"]),
        ]
        if interactive:
            self.dropdowns = [MultiSelectDropdown(self, i, title, options, selected)
                              for i, (title, options, selected) in enumerate(categories)]
            self.fig.canvas.mpl_connect("scroll_event", self.on_scroll)
            self.fig.canvas.mpl_connect("key_press_event", self.on_key)
            self.fig.canvas.mpl_connect("resize_event", lambda _event: self.relayout())
        else:
            self.dropdowns = []
            self.static_selection = [selected for _, _, selected in categories]
        self.rebuild()

    # selection -------------------------------------------------

    def selected(self):
        if self.interactive:
            return [d.selected for d in self.dropdowns]
        return self.static_selection

    def rows_and_columns(self):
        algorithms, corners, alignments, shapes = self.selected()
        rows = [(shape, alignment) for shape in shapes for alignment in alignments]
        columns = [(algorithm, corner) for algorithm in algorithms for corner in corners]
        return rows, columns

    def close_dropdowns(self):
        for dropdown in self.dropdowns:
            dropdown.panel_ax.set_visible(False)

    # geometry --------------------------------------------------

    def size(self):
        return self.fig.get_size_inches()

    def rect(self, left, top, width, height):
        """Figure fraction rectangle from inches, measured from the top left corner."""
        fig_width, fig_height = self.size()
        return left / fig_width, 1 - (top + height) / fig_height, width / fig_width, height / fig_height

    def cell_size(self, rows, columns):
        fig_width, fig_height = self.size()
        width = max(CELL_MIN_WIDTH, fig_width / max(1, len(columns)))
        height = width * CELL_ASPECT
        if self.fit and rows:
            height = min(height, (fig_height - self.header - FOOTER) / len(rows))
        return width, height

    def content_height(self):
        rows, columns = self.rows_and_columns()
        return len(rows) * self.cell_size(rows, columns)[1]

    # building / layout -----------------------------------------

    def rebuild(self):
        """Recreate all cells for the current selection."""
        for ax, _, _ in self.cells:
            self.fig.delaxes(ax)
        self.cells = []
        rows, columns = self.rows_and_columns()
        for r, (shape, alignment) in enumerate(rows):
            for c, (algorithm, corner) in enumerate(columns):
                ax = self.fig.add_axes((0, 0, 0.1, 0.1))
                plot_cell(ax, self.data, shape, alignment, algorithm, corner)
                self.cells.append((ax, r, c))

        if self.legend:
            self.legend.remove()
            self.legend = None
        handles, labels = legend_entries([ax for ax, _, _ in self.cells])
        if handles:
            self.legend = self.fig.legend(handles, labels, loc="lower center", ncol=len(labels), fontsize=8)
            self.legend.set_zorder(450)

        text = f"overlap {self.data.overlap} %, axes in meters"
        if not self.cells:
            text = "nothing selected - choose at least one entry in every drop-down"
        elif self.interactive and not self.fit:
            text += "  (scroll / arrow keys / page up+down / home+end)"
        self.title.set_text(text)
        self.relayout()

    def relayout(self):
        fig_width, fig_height = self.size()
        rows, columns = self.rows_and_columns()
        width, height = self.cell_size(rows, columns)
        max_offset = max(0.0, self.content_height() - (fig_height - self.header - FOOTER))
        self.offset = min(max(self.offset, 0.0), max_offset)

        for ax, r, c in self.cells:
            top = self.header + r * height - self.offset
            ax.set_position(self.rect(c * width + CELL_PAD["left"], top + CELL_PAD["top"],
                                      width - CELL_PAD["left"] - CELL_PAD["right"],
                                      height - CELL_PAD["top"] - CELL_PAD["bottom"]))
            ax.set_visible(top + height > self.header and top < fig_height - FOOTER)

        self.header_band.set_position(self.rect(0, 0, fig_width, self.header))
        self.footer_band.set_position(self.rect(0, fig_height - FOOTER, fig_width, FOOTER))
        self.title.set_position((0.5, 1 - (self.header - 0.2) / fig_height))
        for dropdown in self.dropdowns:
            dropdown.place()
        self.fig.canvas.draw_idle()

    # scrolling -------------------------------------------------

    def scroll_to(self, offset):
        self.offset = offset
        self.relayout()

    def on_scroll(self, event):
        if any(d.is_open() and event.inaxes is d.panel_ax for d in self.dropdowns):
            return
        self.scroll_to(self.offset - event.step * 0.6)

    def on_key(self, event):
        page = (self.size()[1] - self.header - FOOTER) * 0.9
        steps = {"down": 1.0, "up": -1.0, "pagedown": page, "pageup": -page, " ": page}
        if event.key in steps:
            self.scroll_to(self.offset + steps[event.key])
        elif event.key == "home":
            self.scroll_to(0)
        elif event.key == "end":
            self.scroll_to(self.content_height())
        elif event.key == "escape":
            self.close_dropdowns()
            self.fig.canvas.draw_idle()


# ---------------------------------------------------------
# main
# ---------------------------------------------------------

def initial_selection(values, requested, what, match=lambda value, request: value == request):
    if not requested:
        return list(values)
    selected = [v for v in values if any(match(v, r) for r in requested)]
    if not selected:
        sys.exit(f"no {what} matches {requested}, available: {', '.join(values)}")
    return selected


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("json_file", nargs="?", default="route_planner_paths.json",
                        help="output of the RoutePlannerVisualization test")
    parser.add_argument("--save", metavar="FILE", help="write the figure to FILE instead of opening a window")
    parser.add_argument("--algorithm", action="append", help="initially selected algorithm (repeatable)")
    parser.add_argument("--corner", action="append", help="initially selected corner option (repeatable)")
    parser.add_argument("--alignment", action="append", help="initially selected lane alignment (repeatable)")
    parser.add_argument("--shape", action="append",
                        help="initially select shapes whose name contains this text (repeatable)")
    parser.add_argument("--view-width", type=float, default=16.0, metavar="INCHES",
                        help="window width (default: 16)")
    parser.add_argument("--view-height", type=float, default=9.0, metavar="INCHES",
                        help="window height; taller content becomes scrollable (default: 9)")
    parser.add_argument("--fit", action="store_true",
                        help="shrink the rows to fit into the window instead of scrolling")
    args = parser.parse_args()

    data = RouteData.load(args.json_file)
    selection = {
        "algorithm": initial_selection(data.algorithms, args.algorithm, "algorithm"),
        "corner": initial_selection(data.corner_options, args.corner, "corner option"),
        "alignment": initial_selection(data.lane_alignments, args.alignment, "lane alignment"),
        "shape": initial_selection(list(data.shapes), args.shape, "shape", lambda v, r: r in v),
    }

    if args.save:
        columns = len(selection["algorithm"]) * len(selection["corner"])
        rows = len(selection["shape"]) * len(selection["alignment"])
        width = 4.2 * columns
        height = HEADER_STATIC + rows * width / columns * CELL_ASPECT + FOOTER
        viewer = Viewer(data, selection, interactive=False, size=(width, height))
        viewer.fig.savefig(args.save, dpi=120)
        print(f"saved {args.save}")
    else:
        viewer = Viewer(data, selection, interactive=True, size=(args.view_width, args.view_height),  # noqa: F841
                        fit=args.fit)
        plt.show()


if __name__ == "__main__":
    main()
