#!/usr/bin/env python3
"""
Trigger a capture on the vision controller over its serial console and save the JPEG.

Sends a CLI command (default `capture`, `infer -i` works too) and decodes the base64 the firmware prints
between the -----BEGIN JPEG----- / -----END JPEG----- markers. Every other line the device prints is echoed
to stderr, so frame info and inference results stay visible.

A capture that fails or arrives damaged is retried (--attempts) without reopening the port.

Usage: capture_jpeg.py OUTPUT.jpg [--port PORT] [--command CMD] [--timeout SECONDS] [--attempts N]
"""
import argparse
import base64
import binascii
import glob
import re
import sys
import time

try:
    import serial
except ImportError:
    sys.exit(f"pyserial is missing for {sys.executable}. Source the ESP-IDF environment, pass PYTHON=<python with "
             "pyserial> to make, or run 'pip install pyserial'")

BEGIN = "-----BEGIN JPEG-----"
END = "-----END JPEG-----"
ANSI = re.compile(r"\x1b\[[0-9;?]*[A-Za-z]")
FRAME_INFO = re.compile(r"Frame: \d+x\d+, format \d+, (\d+) bytes")


def find_port() -> str:
    ports = sorted(glob.glob("/dev/cu.usbmodem*") + glob.glob("/dev/ttyACM*"))
    if not ports:
        sys.exit("No ESP serial port found, pass one with PORT=...")
    if len(ports) > 1:
        print(f"Several serial ports found, using {ports[0]} (others: {', '.join(ports[1:])})", file=sys.stderr)
    return ports[0]


def open_port(port: str, baud: int) -> serial.Serial:
    # Opening a USB-Serial-JTAG port with DTR/RTS asserted resets the ESP32-S3, so release both before opening
    ser = serial.Serial()
    ser.port = port
    ser.baudrate = baud
    ser.timeout = 0.2
    ser.dtr = False
    ser.rts = False
    ser.open()
    return ser


def wait_until_idle(ser: serial.Serial, max_wait: float = 20) -> None:
    """
    Opening the port can still reset the chip (macOS asserts DTR on open). A command sent during boot is lost,
    so wait until app_main has returned, or the console has been quiet for a while if no boot was seen.
    """
    deadline = time.monotonic() + max_wait
    last_data = time.monotonic()
    received = b""
    booting = False
    while time.monotonic() < deadline:
        data = ser.read(4096)
        if data:
            received += data
            last_data = time.monotonic()
            if not booting and (b"rst:" in received or b"boot:" in received):
                booting = True
                print("ESP reset when the port was opened, waiting for it to boot", file=sys.stderr)
            if b"Returned from app_main()" in received:
                time.sleep(0.3)
                return
        elif time.monotonic() - last_data > (3.0 if booting else 0.5):
            return


class CaptureError(Exception):
    """A capture attempt failed in a way that a retry may fix."""


def decode(chunks: list[str], expected_length: int | None) -> bytes:
    # The firmware prints full lines of equal length, only the last one may be shorter. A line of a different
    # length means bytes got lost or mixed in on the way.
    damaged = [i for i, line in enumerate(chunks[:-1]) if len(line) != len(chunks[0])]
    if damaged:
        raise CaptureError(f"{len(damaged)} of {len(chunks)} base64 lines damaged in transfer (first: line {damaged[0]})")
    try:
        jpeg = base64.b64decode("".join(chunks), validate=True)
    except binascii.Error as e:
        raise CaptureError(f"Received invalid base64: {e}") from None
    if expected_length is not None and len(jpeg) != expected_length:
        raise CaptureError(f"Received {len(jpeg)} bytes, the device sent {expected_length}")
    if not jpeg.startswith(b"\xff\xd8") or not jpeg.rstrip(b"\x00").endswith(b"\xff\xd9"):
        raise CaptureError("Decoded data is not a complete JPEG (start or end marker missing)")
    return jpeg


def capture(ser: serial.Serial, command: str, timeout: float) -> bytes:
    # An empty line first clears anything left on the prompt
    ser.write(b"\r\n")
    time.sleep(0.2)
    ser.reset_input_buffer()
    ser.write(command.encode() + b"\r\n")
    ser.flush()

    deadline = time.monotonic() + timeout
    buffer = b""
    chunks: list[str] = []
    inside = False
    expected_length = None
    while time.monotonic() < deadline:
        buffer += ser.read(4096)
        while b"\n" in buffer:
            raw, buffer = buffer.split(b"\n", 1)
            line = ANSI.sub("", raw.decode(errors="replace")).strip()
            if line == BEGIN:
                inside = True
                chunks.clear()
            elif line == END and inside:
                return decode(chunks, expected_length)
            elif inside:
                chunks.append(line)
                # Each received line keeps the transfer alive, a big frame takes a while at full res
                deadline = time.monotonic() + timeout
            else:
                if line:
                    print(line, file=sys.stderr)
                if match := FRAME_INFO.match(line):
                    expected_length = int(match.group(1))
                if line.startswith("Frame is not a JPEG"):
                    sys.exit(1)
                if line.startswith("Capture failed"):
                    raise CaptureError(line)
    raise CaptureError(f"Timed out after {timeout:.0f} s waiting for the JPEG"
                       + (f" ({len(chunks)} base64 lines received)" if inside else ""))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("output", help="where to write the JPEG")
    parser.add_argument("--port", default="", help="serial port, auto-detected if empty")
    parser.add_argument("--baud", type=int, default=115200, help="ignored by USB-Serial-JTAG, needed for UART")
    parser.add_argument("--command", default="capture", help="CLI command that prints the JPEG")
    parser.add_argument("--timeout", type=float, default=15, help="seconds without progress before giving up")
    parser.add_argument("--attempts", type=int, default=3, help="captures to try before giving up")
    args = parser.parse_args()

    port = args.port or find_port()
    print(f"Sending '{args.command}' to {port}", file=sys.stderr)
    try:
        with open_port(port, args.baud) as ser:
            wait_until_idle(ser)
            for attempt in range(1, args.attempts + 1):
                try:
                    jpeg = capture(ser, args.command, args.timeout)
                    break
                except CaptureError as e:
                    print(f"Attempt {attempt}/{args.attempts} failed: {e}", file=sys.stderr)
                    wait_until_idle(ser)
            else:
                sys.exit(1)
    except serial.SerialException as e:
        sys.exit(f"Serial error: {e} (is idf.py monitor still holding the port?)")

    with open(args.output, "wb") as f:
        f.write(jpeg)
    print(f"Saved {args.output} ({len(jpeg)} bytes)", file=sys.stderr)


if __name__ == "__main__":
    main()
