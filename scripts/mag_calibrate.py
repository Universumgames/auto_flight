#!/usr/bin/env python3
"""
Find out how the magnetometer is mounted and how large its constant offset (hard iron) is.

Records the raw "Magnetometer: sensor axes" and the "ATTITUDE" log lines while the airframe is slowly rotated in all
directions, then fits both. No compass is needed: the offset is the center of the sphere the readings lie on, and the
mounting is the one for which the angle between the magnetic field and gravity (from roll/pitch) stays constant.
Roll and pitch must therefore already be correct. Only for the northern hemisphere.

The firmware has to be built with CONFIG_MAGNETOMETER_LOG_RAW (menuconfig: Magnetometer). Enter the resulting offset as
HARD_IRON_OFFSET in shared_components/magnetometer/Magnetometer.cpp.

Usage:
    mag_calibrate.py LOGFILE [--port PORT] [--seconds S]    record to LOGFILE, then analyze it
    mag_calibrate.py LOGFILE --analyze                      analyze an existing recording
"""
import argparse
import itertools
import os
import re
import sys
import time

import numpy as np

from attitude_view import ANSI, NUMBER, parse_line, serial_lines

MAGNETOMETER = re.compile(rf"sensor axes: x: {NUMBER} mG, y: {NUMBER} mG, z: {NUMBER} mG")
OVERFLOW_MG = 2000  # the HMC5883L writes -4096 counts (about -3800 mG) into an overflowing axis
STEADY_DEG = 4.0  # the logged roll/pitch is a moving average, so samples taken during fast motion don't match
MIN_SAMPLES = 100
GRID_MG = 25  # only one reading per grid cell is used, so that resting in one pose doesn't dominate the fit
MAX_LEVEL_VARIATION = 0.2  # of the field strength
MAX_OUTLIERS = 0.15  # fraction of readings that may be off the sphere, e.g. from before the plane was picked up
SMOOTHING_SAMPLES = 5  # CONFIG_ROLL_SMOOTHING_SAMPLES and CONFIG_PITCH_SMOOTHING_SAMPLES of the logged attitude
POSES = {"level": (0, 0, 1), "nose up": (1, 0, 0), "nose down": (-1, 0, 0), "right wing down": (0, 1, 0),
         "left wing down": (0, -1, 0), "upside down": (0, 0, -1)}  # up direction in nose, left, up
AXIS_NAMES = {(0, 1): "nose", (0, -1): "tail", (1, 1): "left", (1, -1): "right", (2, 1): "up", (2, -1): "down"}


def up_direction(roll, pitch):
    """Degrees to the up direction in airframe axes (nose, left, up)."""
    roll, pitch = np.radians(roll), np.radians(pitch)
    return np.stack([np.sin(pitch), np.cos(pitch) * np.sin(roll), np.cos(pitch) * np.cos(roll)], axis=-1)


def record(path, port, baud, seconds):
    print("Keep the plane level and still until recording starts.", file=sys.stderr)
    start = None
    next_report = 0.0
    missing = set(POSES)
    with open(path, "w", encoding="utf-8") as file:
        try:
            for line in serial_lines(port, baud, lambda status: None):
                file.write(ANSI.sub("", line).rstrip("\r\n") + "\n")
                if "Level offset" in line:
                    print(line.strip(), file=sys.stderr)
                    start = None  # the board restarted, parse() drops everything before this line too
                sample = parse_line(line)
                if start is None:
                    if sample is None:
                        continue
                    missing = set(POSES)
                    start = time.monotonic()
                    next_report = 0.0
                    print(f"Recording for {seconds:.0f} s (Ctrl+C to finish early). Slowly turn the plane: full circle "
                          "level, nose up, nose down, both wings down, upside down.", file=sys.stderr)
                if sample:
                    up = up_direction(*sample[1][:2])
                    for pose in [pose for pose in missing if up @ POSES[pose] > np.cos(np.radians(20))]:
                        missing.remove(pose)
                        print(f"  reached: {pose}", file=sys.stderr)
                elapsed = time.monotonic() - start
                if elapsed >= seconds:
                    break
                if elapsed >= next_report:
                    print(f"  {seconds - elapsed:.0f} s left"
                          + (f", still missing: {', '.join(sorted(missing))}" if missing else ", all poses reached, "
                             "keep turning through them"), file=sys.stderr)
                    next_report += 10
        except KeyboardInterrupt:
            print("Stopped", file=sys.stderr)


def parse(path):
    """Returns the magnetometer readings (mG, sensor axes), and the up direction (nose, left, up) for each of them."""
    readings, attitudes = [], []
    pending = None
    overflows = 0
    with open(path, encoding="utf-8", errors="replace") as file:
        for line in file:
            if "Level offset" in line:
                readings, attitudes, pending, overflows = [], [], None, 0
            magnetometer = MAGNETOMETER.search(line)
            if magnetometer:
                pending = [float(value) for value in magnetometer.groups()]
                if not any(pending):  # failed read
                    pending = None
                continue
            attitude = parse_line(line)
            if attitude and pending:
                if max(abs(value) for value in pending) > OVERFLOW_MG:
                    overflows += 1
                else:
                    readings.append(pending)
                    attitudes.append(attitude[1][:2])
                pending = None
    if len(readings) < MIN_SAMPLES:
        sys.exit(f"Only {len(readings)} usable samples in {path} ({overflows} overflowed), need {MIN_SAMPLES}. Is the "
                 "firmware built with CONFIG_MAGNETOMETER_LOG_RAW?")
    return np.array(readings), up_direction(*np.array(attitudes).T), overflows


def fit_sphere(readings):
    # |m - offset|^2 = r^2 is linear in the offset and (r^2 - |offset|^2)
    matrix = np.column_stack([2 * readings, np.ones(len(readings))])
    solution, *_ = np.linalg.lstsq(matrix, (readings ** 2).sum(axis=1), rcond=None)
    offset = solution[:3]
    return offset, np.sqrt(max(solution[3] + offset @ offset, 0))


def fit_sphere_robust(readings):
    """Returns (offset, radius, mask of the readings that are on the sphere)."""
    inliers = np.ones(len(readings), dtype=bool)
    for _ in range(20):
        offset, radius = fit_sphere(readings[inliers])
        residuals = np.linalg.norm(readings - offset, axis=1) - radius
        center = np.median(residuals[inliers])
        spread = 1.48 * np.median(np.abs(residuals[inliers] - center))
        updated = np.abs(residuals - center) < 4 * spread + 5
        if (updated == inliers).all():
            break
        inliers = updated
    return offset, radius, inliers


def fit_mounting(field, up):
    """
    Tries the 24 possible mountings, without those where the Earth's field would point upwards: it points downwards
    everywhere on the northern hemisphere. Returns (spread, mean, matrix) with the best first: the spread and mean of the
    vertical field in mG. The matrix converts sensor axes to nose, left, up.
    """
    results = []
    for permutation in itertools.permutations(range(3)):
        for signs in itertools.product((1, -1), repeat=3):
            matrix = np.zeros((3, 3))
            for axis in range(3):
                matrix[axis, permutation[axis]] = signs[axis]
            if np.linalg.det(matrix) < 0:
                continue
            vertical = ((field @ matrix.T) * up).sum(axis=1)
            if vertical.mean() > 0:
                continue
            results.append((vertical.std(), vertical.mean(), matrix))
    return sorted(results, key=lambda result: result[0])


def describe(matrix):
    parts = []
    for sensor_axis, name in enumerate("XYZ"):
        axis = int(np.abs(matrix[:, sensor_axis]).argmax())
        parts.append(f"{name} -> {AXIS_NAMES[axis, int(matrix[axis, sensor_axis])]}")
    return ", ".join(parts)


def analyze(path):
    readings, up, overflows = parse(path)
    # Compare with the neighbours on both sides to find samples where the attitude was steady
    before, after = np.roll(up, 3, axis=0), np.roll(up, -3, axis=0)
    steady = (before * after).sum(axis=1) > np.cos(np.radians(STEADY_DEG))
    steady[:3] = steady[-3:] = False
    # Delay the readings like the logged attitude, which is a moving average
    smoothed = np.array([readings[max(0, i - SMOOTHING_SAMPLES + 1):i + 1].mean(axis=0) for i in range(len(readings))])
    total = len(readings)
    _, distinct = np.unique(np.round(readings / GRID_MG), axis=0, return_index=True)
    readings, smoothed, up, steady = readings[distinct], smoothed[distinct], up[distinct], steady[distinct]
    if steady.sum() < MIN_SAMPLES:
        sys.exit(f"Only {steady.sum()} distinct samples were taken while moving slowly, need {MIN_SAMPLES}. Rotate "
                 "more slowly, and keep rotating for the whole recording")

    offset, radius, inliers = fit_sphere_robust(readings)
    outliers = 1 - inliers.mean()
    readings, smoothed, up, steady = readings[inliers], smoothed[inliers], up[inliers], steady[inliers]
    field = readings - offset
    residual = (np.linalg.norm(field, axis=1) - radius).std()
    results = fit_mounting((smoothed - offset)[steady], up[steady])
    # While level the vertical field can't change, whatever the heading, unless the surroundings are magnetic
    level = up[:, 2] > np.cos(np.radians(5))
    vertical = ((field @ results[0][2].T) * up).sum(axis=1)[level]
    level_variation = np.ptp(np.percentile(vertical, [5, 95])) if level.sum() >= 10 else None
    coverage = field / np.linalg.norm(field, axis=1)[:, None]
    ranges = coverage.max(axis=0) - coverage.min(axis=0)

    print(f"samples:        {total} ({len(readings)} distinct, {steady.sum()} of them steady, {overflows} overflowed, "
          f"{outliers:.0%} outliers ignored)")
    print(f"coverage:       x {ranges[0] / 2:.0%}, y {ranges[1] / 2:.0%}, z {ranges[2] / 2:.0%}")
    print(f"offset:         x {offset[0]:.1f}, y {offset[1]:.1f}, z {offset[2]:.1f} mG (sensor axes)")
    print(f"field strength: {radius:.0f} mG (Earth: 250 to 650), spread {residual:.0f} mG")
    if level_variation is not None:
        print(f"vertical field: varies by {level_variation:.0f} mG while level")
    print("mounting candidates, best first (spread of the vertical field, smaller is better):")
    for spread, mean, matrix in results[:3]:
        print(f"  {spread:6.1f} mG  vertical {mean:+6.0f} mG  {describe(matrix)}")

    problems = []
    if ranges.min() < 1.5:
        problems.append("some directions were not covered, rotate the plane further")
    if not 250 <= radius <= 650:
        problems.append("the field strength is not that of the Earth")
    if level_variation is None:
        problems.append("not enough samples while level, turn a full circle on a level surface")
    elif level_variation > MAX_LEVEL_VARIATION * radius:
        problems.append("the field changed while the plane was level: something magnetic is nearby, or the plane was "
                        "moved around instead of turned on the spot")
    if outliers > MAX_OUTLIERS:
        problems.append("too many outliers: something magnetic is nearby, or the plane was moved around")
    if residual > 0.1 * radius:
        problems.append("the readings do not lie on a sphere: magnetic objects nearby, or strong soft iron distortion")
    if results[0][0] > 0.5 * results[1][0]:
        problems.append("the mounting is ambiguous")
    if overflows:
        problems.append("the sensor overflowed, its gain has to be reduced")
    print("result:         " + ("OK" if not problems else "NOT RELIABLE\n  - " + "\n  - ".join(problems)))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("log", help="file for the recording")
    parser.add_argument("--analyze", action="store_true", help="analyze an existing recording instead of recording")
    parser.add_argument("--port", help="serial port, default: first /dev/cu.usbmodem* or /dev/ttyACM*")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--seconds", type=float, default=90)
    args = parser.parse_args()
    if not args.analyze:
        if os.path.exists(args.log):
            parser.error(f"{args.log} already exists, use --analyze or another name")
        record(args.log, args.port, args.baud, args.seconds)
    elif not os.path.exists(args.log):
        parser.error(f"{args.log} does not exist")
    analyze(args.log)


if __name__ == "__main__":
    main()
