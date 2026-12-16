"""Run the classifier on the vision_controller over its serial console, using the `infer_b64` CLI command.

The test images are sent as base64 JPEGs, the board decodes them and runs the same preprocessing as for camera
frames (center crop, resize) and the embedded int8 model, so this measures the whole on-device pipeline.

The USB-Serial-JTAG driver drops input once its RX buffer is full, so the paste is flow controlled: with
`infer_b64 --ack` the board prints "ACK <lines>" after every few lines (it announces how many in its paste prompt),
and the next lines are only sent after that ack. Firmware without --ack ignores the option and is sent line by line
with a pause in between instead. Either way the board reports the decoded size, a mismatch counts as a transfer
error and is retried (with longer pauses without acks).

    with DeviceConnection() as device:
        result = device.classify(prepare_jpeg(Path("image.jpg")))
        print(result.scores, result.latency_ms)
"""
from __future__ import annotations

import base64
import hashlib
import io
import json
import re
import time
from dataclasses import dataclass
from pathlib import Path

import numpy as np
import serial
from PIL import Image
from serial.tools import list_ports

PROMPT = "cmd> "
# Same wrapping as `make encode_jpeg` in the vision_controller
LINE_LENGTH = 128

_ANSI_ESCAPE = re.compile(r"\x1b\[[0-9;?]*[A-Za-z]")
# linenoise asks the terminal for the cursor position to get the line width, answered with column 80
_CURSOR_QUERY = "\x1b[6n"
_CURSOR_REPLY = b"\x1b[1;80R"
# Firmware with --ack support names its ack window: "Paste the base64 JPEG, acking every 16 lines:"
_PASTE_PROMPT = re.compile(r"Paste the base64 JPEG(?:, acking every (\d+) lines)?:")
_RECEIVED = re.compile(r"Received (\d+) bytes of JPEG")
_LATENCY = re.compile(r"Inference took (\d+) ms")
_RESULT = re.compile(r"Result: (\S+) \((\d+)\) with confidence ([\d.]+)")
_SCORE = re.compile(r"^\t(\S+): ([\d.]+)$")
_FAILURES = ("Inference failed", "Invalid base64 input", "Aborted")


class DeviceError(RuntimeError):
    pass


class TransferError(DeviceError):
    """
    The board didn't receive the image intact
    """


@dataclass
class DeviceResult:
    """
    scores: class score per label, as printed by the board
    label: predicted label
    latency_ms: JPEG decoding, preprocessing and inference on the board ("Inference took" line)
    """
    scores: dict[str, float]
    label: str
    latency_ms: float


def _line_with(text: str, part: str) -> str:
    return next(l for l in text.splitlines() if part in l).strip()


def _ends_with_prompt(text: str) -> bool:
    return text.rstrip().endswith(PROMPT.rstrip())


def parse_response(text: str, sent_bytes: int | None = None) -> DeviceResult:
    """
    Parse the output of `infer_b64` after the pasted image, lines that don't belong to it are ignored
    sent_bytes: size of the sent JPEG, raises TransferError if the board decoded a different size
    """
    if "Invalid base64 input" in text:
        raise TransferError(f"The board lost part of the image: {_line_with(text, 'Invalid base64 input')}")
    received = _RECEIVED.search(text)
    if sent_bytes is not None and received is not None and int(received[1]) != sent_bytes:
        raise TransferError(f"The board lost part of the image: received {received[1]} of {sent_bytes} bytes")
    for failure in _FAILURES:
        if failure in text:
            raise DeviceError(f"Device reported: {_line_with(text, failure)}")
    latency = _LATENCY.search(text)
    result = _RESULT.search(text)
    if latency is None or result is None:
        raise DeviceError(f"Incomplete response from the device:\n{text}")
    # Only the score lines following the result line
    scores = {}
    for line in text[result.end():].splitlines():
        if match := _SCORE.match(line.rstrip("\r")):
            scores[match[1]] = float(match[2])
    if not scores:
        raise DeviceError(f"No class scores in the response:\n{text}")
    return DeviceResult(scores=scores, label=result[1], latency_ms=float(latency[1]))


def find_port() -> str:
    """
    The only USB serial port (ESP32-S3 USB-Serial-JTAG: /dev/cu.usbmodem* on macOS, /dev/ttyACM* on Linux)
    """
    ports = [p.device for p in list_ports.comports()
             if "usbmodem" in p.device or "ttyACM" in p.device or "usbserial" in p.device]
    # macOS lists every device as tty.* and cu.*, cu.* doesn't wait for carrier detect
    ports = [p for p in ports if "/dev/tty.usb" not in p]
    if len(ports) != 1:
        found = ", ".join(p.device for p in list_ports.comports()) or "none"
        raise SystemExit(f"Can't pick the device port ({len(ports)} candidates), set it with --port. Ports: {found}")
    return ports[0]


def prepare_jpeg(path: Path, max_side: int = 640) -> bytes:
    """
    The image as baseline JPEG (the board's decoder can't read progressive ones), downscaled so the longer side is
    at most max_side to keep pasting fast; the board still crops and resizes it to the model input
    """
    with Image.open(path) as img:
        img = img.convert("RGB")
        img.thumbnail((max_side, max_side), Image.Resampling.LANCZOS)
        out = io.BytesIO()
        img.save(out, "JPEG", quality=95, progressive=False)
    return out.getvalue()


def encode_paste(jpeg: bytes) -> bytes:
    """
    The JPEG as wrapped base64 between BEGIN/END markers; LF line endings only, the console turns CR into LF, so a
    CRLF would look like an empty line and end the input early
    """
    b64 = base64.b64encode(jpeg).decode("ascii")
    lines = [b64[i:i + LINE_LENGTH] for i in range(0, len(b64), LINE_LENGTH)]
    return ("\n".join(["-----BEGIN JPEG-----", *lines, "-----END JPEG-----"]) + "\n").encode("ascii")


class DeviceConnection:
    """
    The serial console of the vision_controller; close `idf.py monitor` first, only one program can open the port
    port: serial device, found automatically when None
    timeout: seconds to wait for the board to answer one image
    line_delay: for firmware without acks, pause in seconds after every pasted line (129 bytes), so the board's RX
        buffer doesn't overflow; doubled after every lost image
    """

    MAX_LINE_DELAY = 0.05

    def __init__(self, port: str | None = None, baud: int = 115200, timeout: float = 30.0, line_delay: float = 0.002):
        self.port = port or find_port()
        self.timeout = timeout
        self.line_delay = line_delay
        # Whether the firmware acked the last paste, None before the first one
        self.acks: bool | None = None
        self.serial = serial.Serial()
        self.serial.port = self.port
        self.serial.baudrate = baud
        self.serial.timeout = 0.05
        # Fail on opening if another program (idf.py monitor, a second run) has the port open, they would steal output
        self.serial.exclusive = True
        # Set before opening, otherwise opening the port resets the ESP32
        self.serial.dtr = False
        self.serial.rts = False

    def __enter__(self) -> DeviceConnection:
        self.open()
        return self

    def __exit__(self, *exc) -> None:
        self.close()

    def open(self) -> None:
        self.serial.open()
        self.sync()
        print(f"Connected to the vision_controller on {self.port}")

    def close(self) -> None:
        self.serial.close()

    def _read_until(self, condition, timeout: float) -> str:
        """
        Read until condition(text so far, ANSI escapes removed) is true
        """
        raw = ""
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            chunk = self.serial.read(self.serial.in_waiting or 1).decode("utf-8", errors="replace")
            if not chunk:
                continue
            raw += chunk
            if _CURSOR_QUERY in chunk:
                self.serial.write(_CURSOR_REPLY)
            text = _ANSI_ESCAPE.sub("", raw)
            if condition(text):
                return text
        raise DeviceError(f"Timeout after {timeout:.0f} s, received:\n{_ANSI_ESCAPE.sub('', raw)[-2000:]}")

    def _write(self, data: bytes) -> None:
        self.serial.write(data)
        self.serial.flush()

    def _write_paced(self, lines: list[bytes]) -> None:
        """
        Write line by line, waiting line_delay after each so the board can empty its RX buffer
        """
        for line in lines:
            self.serial.write(line)
            self.serial.flush()
            if self.line_delay:
                time.sleep(self.line_delay)

    def _write_acked(self, lines: list[bytes], window: int) -> None:
        """
        Write window lines at a time, waiting for the board's "ACK <lines sent>" before the next window
        """
        for start in range(0, len(lines), window):
            self._write(b"".join(lines[start:start + window]))
            sent = start + window
            if sent < len(lines):
                ack = re.compile(rf"ACK {sent}\b")
                try:
                    self._read_until(lambda t: ack.search(t) is not None, 5.0)
                except DeviceError as e:
                    raise TransferError(f"No ack for {sent} lines from the board") from e

    def sync(self, attempts: int = 5) -> None:
        """
        Get back to an empty command prompt: abort a running command with Ctrl-C and wait for the prompt
        """
        last_error = None
        for _ in range(attempts):
            self.serial.reset_input_buffer()
            self.serial.write(b"\x03\r")
            try:
                self._read_until(_ends_with_prompt, 2.0)
                time.sleep(0.1)
                self.serial.reset_input_buffer()
                return
            except DeviceError as e:
                last_error = e
        raise DeviceError(f"No '{PROMPT}' prompt on {self.port}, is the vision_controller firmware running and no "
                          f"other program (idf.py monitor) using the port? {last_error}")

    def classify(self, jpeg: bytes) -> DeviceResult:
        self.serial.reset_input_buffer()
        self._write(b"infer_b64 --ack\r")
        prompt = _PASTE_PROMPT.search(self._read_until(lambda t: _PASTE_PROMPT.search(t) is not None, 5.0))
        lines = encode_paste(jpeg).splitlines(keepends=True)
        if self.acks is None:
            print(f"The board acks every {prompt[1]} lines" if prompt[1] else
                  f"Firmware without infer_b64 --ack, sending with a {self.line_delay * 1000:.0f} ms pause per line")
        self.acks = prompt[1] is not None
        if self.acks:
            self._write_acked(lines, int(prompt[1]))
        else:
            self._write_paced(lines)
        text = self._read_until(
            lambda t: (any(f in t for f in _FAILURES) or (_RESULT.search(t) is not None)) and _ends_with_prompt(t),
            self.timeout)
        return parse_response(text, len(jpeg))

    def classify_with_retry(self, jpeg: bytes, retries: int = 3) -> DeviceResult:
        """
        classify(), retried after errors; after a lost transfer the line delay (firmware without acks) is doubled for
        this and all later images
        """
        for attempt in range(retries + 1):
            try:
                return self.classify(jpeg)
            except DeviceError as e:
                if attempt == retries:
                    raise
                print(f"  {e}")
                if isinstance(e, TransferError) and not self.acks:
                    self.line_delay = min(max(self.line_delay * 2, 0.001), self.MAX_LINE_DELAY)
                    print(f"  sending slower, {self.line_delay * 1000:.0f} ms per line")
                print("  retrying")
                self.sync()
        raise AssertionError("unreachable")


class DevicePredictor:
    """
    Classifies image files on the board; scores are cached per image in cache_path (one json line each), so an
    interrupted run continues where it stopped. The cache is dropped when model_path (the local .tflite, which
    should be the model the firmware embeds) changes.
    model_path: local .tflite file, for the model size and the cache key
    class_names: order of the returned scores, the board's labels must be the same classes
    """
    kind = "device"
    params = None

    def __init__(self, connection: DeviceConnection, model_path: Path, name: str, class_names: list[str],
                 cache_path: Path, max_side: int = 640, fresh: bool = False):
        self.connection = connection
        self.path = model_path
        self.name = name
        self.class_names = list(class_names)
        self.cache_path = cache_path
        self.max_side = max_side
        self.model_hash = hashlib.sha256(model_path.read_bytes()).hexdigest()
        self.cache = {} if fresh else self._load_cache()

    def _load_cache(self) -> dict[str, dict]:
        if not self.cache_path.exists():
            return {}
        lines = self.cache_path.read_text().splitlines()
        if not lines or json.loads(lines[0]).get("model_sha256") != self.model_hash:
            print(f"Ignoring {self.cache_path}, it was made with another model")
            return {}
        entries = [json.loads(l) for l in lines[1:] if l.strip()]
        return {e["path"]: e for e in entries}

    def _open_cache(self):
        rewrite = not self.cache or not self.cache_path.exists()
        self.cache_path.parent.mkdir(parents=True, exist_ok=True)
        f = open(self.cache_path, "w" if rewrite else "a")
        if rewrite:
            f.write(json.dumps({"model_sha256": self.model_hash, "max_side": self.max_side}) + "\n")
        return f

    def _score_vector(self, scores: dict[str, float]) -> np.ndarray:
        if set(scores) != set(self.class_names):
            raise DeviceError(f"The board's labels {sorted(scores)} don't match the model's {self.class_names}, "
                              f"flash the firmware with this model")
        return np.array([scores[c] for c in self.class_names], dtype=np.float32)

    def predict_paths(self, paths: list[Path]) -> tuple[np.ndarray, np.ndarray]:
        """
        returns: scores (n, classes) in class_names order, on-device latency in ms per image (n,)
        """
        cached = sum(str(p) in self.cache for p in paths)
        if cached:
            print(f"{cached} of {len(paths)} images already classified, from {self.cache_path}")
        with self._open_cache() as cache_file:
            for i, path in enumerate(paths, 1):
                if str(path) in self.cache:
                    continue
                result = self.connection.classify_with_retry(prepare_jpeg(path, self.max_side))
                entry = {"path": str(path), "scores": result.scores, "latency_ms": result.latency_ms}
                self.cache[str(path)] = entry
                cache_file.write(json.dumps(entry) + "\n")
                cache_file.flush()
                print(f"[{i}/{len(paths)}] {path.parent.name}/{path.name}: {result.label} "
                      f"{result.scores[result.label]:.3f}, {result.latency_ms:.0f} ms")

        entries = [self.cache[str(p)] for p in paths]
        scores = np.stack([self._score_vector(e["scores"]) for e in entries])
        return scores, np.array([e["latency_ms"] for e in entries], dtype=np.float32)
