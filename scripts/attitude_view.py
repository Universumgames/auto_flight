#!/usr/bin/env python3
"""
Show the flight controller's ATTITUDE log lines as a 3D airplane.

Expects lines like
    I (12345) ATTITUDE: roll: 1.23 deg, pitch: -4.56 deg, heading: 90.00 deg

The logged values are drawn as they are, using these conventions, so if the model moves differently from the real
plane, the firmware's sign or axis mapping is wrong:
    pitch    negative = nose down
    roll     positive = right wing down
    heading  compass degrees, clockwise seen from above: 0 = north, 90 = east

Usage:
    attitude_view.py [--port PORT] [--baud BAUD]    live from the serial console
    attitude_view.py LOGFILE [--speed FACTOR]       replay a saved log
    some_command | attitude_view.py -               live from stdin

Every log line is also printed to the terminal. The serial port is reopened automatically after the board was reset or
replugged.
"""
import argparse
import glob
import math
import re
import sys
import threading
import time

import matplotlib.pyplot as plt
import numpy as np
from mpl_toolkits.mplot3d.art3d import Poly3DCollection

ANSI = re.compile(r"\x1b\[[0-9;?]*[A-Za-z]")
NUMBER = r"([-+]?\d+(?:\.\d+)?)"
ATTITUDE = re.compile(rf"ATTITUDE: roll: {NUMBER} deg, pitch: {NUMBER} deg, heading: {NUMBER} deg")
TIMESTAMP = re.compile(r"\((\d+)\) ATTITUDE:")
DEFAULT_INTERVAL = 0.05  # seconds between samples when a replayed log has no usable timestamps
RECONNECT_INTERVAL = 0.5  # seconds between attempts to open the serial port
SILENCE_TIMEOUT = 2.0  # seconds without serial data before the view says so

# Airplane parts as polygons in body coordinates (right, forward, up)
PARTS = [
    ("#d9dde3", [(0, 1.0, 0), (0.12, 0.6, 0), (0.08, -0.9, 0), (-0.08, -0.9, 0), (-0.12, 0.6, 0)]),  # fuselage
    ("#b8bec8", [(0, 1.0, 0), (0, 0.5, 0.15), (0, -0.9, 0.06), (0, -0.9, -0.06), (0, 0.5, -0.12)]),  # fuselage side
    ("#2e9e5b", [(0, 0.4, 0.02), (1.1, 0.2, 0.02), (1.1, 0.0, 0.02), (0, 0.0, 0.02)]),  # right wing, green
    ("#d64541", [(0, 0.4, 0.02), (-1.1, 0.2, 0.02), (-1.1, 0.0, 0.02), (0, 0.0, 0.02)]),  # left wing, red
    ("#2e9e5b", [(0, -0.65, 0.02), (0.4, -0.75, 0.02), (0.4, -0.9, 0.02), (0, -0.9, 0.02)]),  # right tailplane
    ("#d64541", [(0, -0.65, 0.02), (-0.4, -0.75, 0.02), (-0.4, -0.9, 0.02), (0, -0.9, 0.02)]),  # left tailplane
    ("#f0a830", [(0, -0.6, 0.04), (0, -0.85, 0.42), (0, -0.95, 0.42), (0, -0.9, 0.04)]),  # fin
]


def body_to_world(roll: float, pitch: float, heading: float) -> np.ndarray:
    """
    Angles in degrees. Returns a matrix whose columns are the plane's right, forward and up directions in world
    coordinates (east, north, up).
    """
    r, p, h = np.radians([roll, pitch, heading])
    world_up = np.array([0, 0, 1])
    level_forward = np.array([math.sin(h), math.cos(h), 0])
    level_right = np.array([math.cos(h), -math.sin(h), 0])

    forward = math.cos(p) * level_forward + math.sin(p) * world_up
    pitched_up = math.cos(p) * world_up - math.sin(p) * level_forward

    right = math.cos(r) * level_right - math.sin(r) * pitched_up
    up = math.cos(r) * pitched_up + math.sin(r) * level_right
    return np.column_stack([right, forward, up])


def parse_line(line: str):
    """Returns (timestamp in seconds or None, (roll, pitch, heading)), or None for any other line."""
    line = ANSI.sub("", line)
    match = ATTITUDE.search(line)
    if not match:
        return None
    timestamp = TIMESTAMP.search(line)
    return int(timestamp[1]) / 1000 if timestamp else None, tuple(float(value) for value in match.groups())


class Source:
    """Reads log lines on a background thread, prints them and keeps the most recent attitude."""

    def __init__(self):
        self.latest = None
        self.status = "waiting for ATTITUDE lines"
        self._lines = None
        self._replay_speed = None

    def set_status(self, status: str):
        self.status = status

    def start(self, lines, replay_speed=None):
        self._lines = lines
        self._replay_speed = replay_speed
        threading.Thread(target=self._run, daemon=True).start()

    def _run(self):
        previous = None
        try:
            for line in self._lines:
                sample = parse_line(line)
                if sample is None:
                    print(line.rstrip("\r\n"), flush=True)
                    continue
                timestamp, attitude = sample
                if self._replay_speed:
                    delay = DEFAULT_INTERVAL
                    # The timestamp goes backwards when the ESP rebooted within the log
                    if timestamp is not None and previous is not None and timestamp >= previous:
                        delay = timestamp - previous
                    time.sleep(delay / self._replay_speed)
                    previous = timestamp
                print(line.rstrip("\r\n"), flush=True)
                self.latest = attitude
                self.status = ""
            self.status = "end of log" if self.latest else "no ATTITUDE lines found"
        except Exception as error:
            self.status = f"read error: {error}"
            print(self.status, file=sys.stderr)


def serial_lines(port, baud, set_status):
    """
    Yields lines from the serial port forever. Whenever the port is missing or fails (board reset, unplugged, or in use
    by another program), it is retried until it opens again.
    """
    # Exits with an explanation if pyserial is missing
    from capture_jpeg import open_port

    def report(message):
        set_status(message)
        print(f"--- {message} ---", file=sys.stderr, flush=True)

    def connect():
        last_problem = None
        while True:
            # Search again on every attempt, the port name can change when the board is replugged
            ports = [port] if port else sorted(glob.glob("/dev/cu.usbmodem*") + glob.glob("/dev/ttyACM*"))
            if ports:
                try:
                    ser = open_port(ports[0], baud)
                    report(f"connected to {ports[0]}")
                    return ser
                except OSError as error:  # includes serial.SerialException
                    problem = f"waiting for {ports[0]}: {error}"
            else:
                problem = "waiting for a serial port, plug in the board or pass --port"
            if problem != last_problem:
                report(problem)
                last_problem = problem
            time.sleep(RECONNECT_INTERVAL)

    def read():
        while True:
            ser = connect()
            buffer = b""  # a line cut off by the disconnect is dropped
            last_data = time.monotonic()
            try:
                while True:
                    data = ser.read(ser.in_waiting or 1)
                    if not data:
                        if time.monotonic() - last_data > SILENCE_TIMEOUT:
                            set_status("connected, but no data is arriving")
                        continue
                    last_data = time.monotonic()
                    buffer += data
                    *complete, buffer = buffer.split(b"\n")
                    for line in complete:
                        yield line.decode("utf-8", errors="replace")
            except OSError as error:
                report(f"connection lost: {error}")
            finally:
                try:
                    ser.close()
                except OSError:
                    pass
            time.sleep(RECONNECT_INTERVAL)

    return read()


class View:
    def __init__(self, title: str):
        self.figure = plt.figure(figsize=(12, 6.5))
        self.figure.canvas.manager.set_window_title(title)
        self.text = self.figure.text(0.5, 0.94, "", ha="center", va="center", family="monospace", fontsize=14)
        perspective = self.figure.add_subplot(1, 2, 1, projection="3d", computed_zorder=False)
        top = self.figure.add_subplot(1, 2, 2, projection="3d", computed_zorder=False)
        # Both cameras have north away from / up for the viewer and east to the right
        perspective.view_init(elev=22, azim=-90)
        top.view_init(elev=90, azim=-90)
        top.set_proj_type("ortho")
        top.disable_mouse_rotation()
        perspective.set_title("3D view from the south (drag to rotate)", fontsize=10)
        top.set_title("Top down, north up", fontsize=10)

        self.planes = []
        for axes, ground in ((perspective, -0.8), (top, -0.8)):
            self._draw_compass(axes, ground)
            plane = Poly3DCollection([points for _, points in PARTS], facecolors=[color for color, _ in PARTS],
                                     edgecolors="#333333", linewidths=0.6, zorder=10)
            axes.add_collection3d(plane)
            self.planes.append(plane)
        self.figure.subplots_adjust(left=0, right=1, bottom=0, top=0.88, wspace=0)
        self.update((0, 0, 0), "")

    @staticmethod
    def _draw_compass(axes, ground: float):
        axes.set_axis_off()
        axes.set(xlim=(-1.3, 1.3), ylim=(-1.3, 1.3), zlim=(-1.3, 1.3))
        axes.set_box_aspect((1, 1, 1), zoom=1.2)
        circle = np.radians(np.arange(0, 361, 5))
        axes.plot(1.25 * np.sin(circle), 1.25 * np.cos(circle), ground, color="#888888", linewidth=1, zorder=1)
        names = {0: "N", 90: "E", 180: "S", 270: "W"}
        for degrees in range(0, 360, 30):
            east, north = math.sin(math.radians(degrees)), math.cos(math.radians(degrees))
            inner = 0 if degrees % 90 == 0 else 1.15
            axes.plot([inner * east, 1.25 * east], [inner * north, 1.25 * north], [ground, ground],
                      color="#bbbbbb", linewidth=1, zorder=1)
            label = f"{names[degrees]}\n{degrees}°" if degrees in names else f"{degrees}°"
            axes.text(1.45 * east, 1.45 * north, ground, label, ha="center", va="center", zorder=2,
                      fontsize=11 if degrees in names else 8, color="#c0392b" if degrees == 0 else "#444444")

    def update(self, attitude, status: str):
        rotation = body_to_world(*attitude)
        for plane in self.planes:
            plane.set_verts([np.array(points) @ rotation.T for _, points in PARTS])
        roll, pitch, heading = attitude
        self.text.set_text(f"roll {roll:+7.2f}°   pitch {pitch:+7.2f}°   heading {heading:6.2f}°"
                           + (f"\n{status}" if status else ""))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("log", nargs="?", help="saved log to replay, or - for stdin; omit to read the serial port")
    parser.add_argument("--port", help="serial port, searched again after a replug; default: first /dev/cu.usbmodem* or /dev/ttyACM*")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--speed", type=float, default=1.0, help="replay speed factor for a saved log")
    args = parser.parse_args()
    if args.speed <= 0:
        parser.error("--speed must be greater than 0")

    source = Source()
    if args.log == "-":
        source.start(sys.stdin)
    elif args.log:
        try:
            source.start(open(args.log, encoding="utf-8", errors="replace"), args.speed)
        except OSError as error:
            sys.exit(str(error))
    else:
        source.start(serial_lines(args.port, args.baud, source.set_status))

    view = View("Attitude")
    shown = None

    def refresh():
        nonlocal shown
        state = (source.latest or (0, 0, 0), source.status)
        if state != shown:
            shown = state
            view.update(*state)
            view.figure.canvas.draw_idle()

    timer = view.figure.canvas.new_timer(interval=40)
    timer.add_callback(refresh)
    timer.start()
    plt.show()


if __name__ == "__main__":
    main()
