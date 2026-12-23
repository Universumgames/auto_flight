#!/usr/bin/env python3
"""
Run the bench_covered_polygon console command on the flight controller and capture its output.

Usage:
    python3 test/route_planner/capture_esp_covered_polygon_benchmark.py [--port /dev/cu.usbserial-0001]
        [--command "bench_covered_polygon all"] [--out covered_polygon_benchmark_esp.log] [--plot]

Opens the serial console (the port is detected automatically if there is exactly one USB serial port), waits
for the cmd> prompt, sends the command, prints and writes everything the device sends to --out until the
benchmark reports it is done, and with --plot shows the result with plot_covered_polygon.py.

The firmware with the bench_covered_polygon command has to be flashed already (e.g. the "Flash" run
configuration), and no other program (idf.py monitor) may have the port open.
"""

import argparse
import glob
import subprocess
import sys
import time
from pathlib import Path

import serial

PROMPT = "cmd>"
END_MARKER = "# minimum free benchmark task stack"
CRASH_MARKERS = ("Guru Meditation", "abort() was called", "Backtrace:", "Rebooting...")
PORT_PATTERNS = ("/dev/cu.usbserial*", "/dev/cu.SLAB_USBtoUART*", "/dev/cu.wchusbserial*", "/dev/cu.usbmodem*",
                 "/dev/ttyUSB*", "/dev/ttyACM*")


def detect_port():
    ports = sorted({p for pattern in PORT_PATTERNS for p in glob.glob(pattern)})
    if len(ports) == 1:
        return ports[0]
    if not ports:
        sys.exit("no USB serial port found, is the flight controller connected? (or pass --port)")
    sys.exit(f"several serial ports found, pass one with --port: {', '.join(ports)}")


def open_port(port, baud):
    ser = serial.Serial()
    ser.port = port
    ser.baudrate = baud
    ser.timeout = 0.2
    # don't pull EN / GPIO0 through the auto reset circuit when opening the port
    ser.dtr = False
    ser.rts = False
    ser.open()
    return ser


def read_lines(ser, buffer):
    """Returns the complete lines received so far, keeps a partial line in buffer[0]."""
    data = ser.read(4096)
    if not data:
        return [], buffer[0]
    buffer[0] += data.decode("utf-8", errors="replace")
    *lines, buffer[0] = buffer[0].replace("\r", "").split("\n")
    return lines, buffer[0]


def wait_for_prompt(ser, log, timeout):
    """Pokes the console with newlines until the prompt shows up (the board may still be booting)."""
    buffer = [""]
    deadline = time.monotonic() + timeout
    last_poke = 0.0
    while time.monotonic() < deadline:
        if time.monotonic() - last_poke > 1.0:
            ser.write(b"\r\n")
            last_poke = time.monotonic()
        lines, partial = read_lines(ser, buffer)
        for line in lines:
            print(line)
            log.write(line + "\n")
        if any(PROMPT in line for line in lines) or PROMPT in partial:
            return
    sys.exit(f"no '{PROMPT}' prompt within {timeout} s, is the firmware with the console running?")


def run_command(ser, log, command, timeout):
    ser.reset_input_buffer()
    ser.write(command.encode() + b"\r\n")
    buffer = [""]
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        lines, _ = read_lines(ser, buffer)
        for line in lines:
            print(line, flush=True)
            log.write(line + "\n")
            log.flush()
            if any(marker in line for marker in CRASH_MARKERS):
                # keep reading a moment so the backtrace ends up in the log
                end = time.monotonic() + 2.0
                while time.monotonic() < end:
                    for rest in read_lines(ser, buffer)[0]:
                        print(rest)
                        log.write(rest + "\n")
                sys.exit("the device crashed during the benchmark, see the log")
            if END_MARKER in line:
                return
    sys.exit(f"benchmark did not finish within {timeout} s")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", help="serial port, detected automatically if omitted")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--command", default="bench_covered_polygon all",
                        help="console command to run (default: %(default)s)")
    parser.add_argument("--out", default="covered_polygon_benchmark_esp.log", help="log file (default: %(default)s)")
    parser.add_argument("--boot-timeout", type=float, default=30.0, help="seconds to wait for the prompt")
    parser.add_argument("--timeout", type=float, default=3600.0, help="seconds the benchmark may take")
    parser.add_argument("--plot", action="store_true", help="show the result with plot_covered_polygon.py")
    args = parser.parse_args()

    port = args.port or detect_port()
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    print(f"# {port} @ {args.baud}, running '{args.command}', writing {out}")

    with open_port(port, args.baud) as ser, open(out, "w") as log:
        wait_for_prompt(ser, log, args.boot_timeout)
        run_command(ser, log, args.command, args.timeout)

    print(f"# wrote {out}")
    if args.plot:
        plot_script = Path(__file__).with_name("plot_covered_polygon.py")
        subprocess.run([sys.executable, str(plot_script), str(out)], check=True)


if __name__ == "__main__":
    main()
