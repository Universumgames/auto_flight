"""Tests of the serial client in training/device.py against a fake board, no hardware needed.

Needs the venv (pyserial, Pillow, numpy): uv run python -m unittest tests.test_device
"""
import base64
import io
import tempfile
import unittest
from pathlib import Path

try:
    import numpy as np
    from PIL import Image

    from training.device import (DeviceConnection, DeviceError, DevicePredictor, TransferError, encode_paste,
                                 parse_response, prepare_jpeg)
except ImportError as e:
    raise unittest.SkipTest(f"needs the venv: {e}")

RESPONSE = ("Received 48213 bytes of JPEG\r\n"
            "I (1234) camera: some log line\r\n"
            "Inference took 312 ms\r\n"
            "Result: fire (0) with confidence 0.912\r\n"
            "\tfire: 0.912\r\n"
            "\tnofire: 0.088\r\n"
            "\x1b[0;32mcmd> \x1b[0m")


class FakeSerial:
    """
    Answers like the vision_controller console: a prompt for every command, the paste prompt for infer_b64 and
    the next of responses (the last one repeats) once the END marker arrives; received holds everything written
    ack_window: lines between the "ACK <lines>" of `infer_b64 --ack`, None for firmware without acks
    overflowed: lines arrived before the host read the last ack, the RX buffer of the board could overflow
    """

    def __init__(self, *responses, ack_window=16):
        self.responses = list(responses or [RESPONSE])
        self.ack_window = ack_window
        self.received = b""
        self.pending = b""
        self.port = "fake"
        self.pasting = False
        self.acking = False
        self.lines = 0
        self.ack_unread = False
        self.overflowed = False

    @property
    def in_waiting(self):
        return len(self.pending)

    def read(self, n):
        data, self.pending = self.pending[:n], self.pending[n:]
        if not self.pending:
            self.ack_unread = False
        return data

    def write(self, data):
        self.received += data
        if not self.pasting:
            if data.startswith(b"infer_b64"):
                self.pasting, self.lines = True, 0
                self.acking = b"--ack" in data and self.ack_window is not None
                prompt = f", acking every {self.ack_window} lines" if self.acking else ""
                self.pending += f"{data.decode().strip()}\r\nPaste the base64 JPEG{prompt}:\r\n".encode()
            elif data.endswith(b"\r"):
                self.pending += b"\r\ncmd> "
            return
        for line in data.splitlines():
            if self.ack_unread:
                self.overflowed = True
            if line == b"-----END JPEG-----":
                self.pasting = False
                self._respond()
                return
            self.lines += 1
            if self.acking and self.lines % self.ack_window == 0:
                self.pending += f"ACK {self.lines}\r\n".encode()
                self.ack_unread = True

    def _respond(self):
        response = self.responses.pop(0) if len(self.responses) > 1 else self.responses[0]
        # Report the size of the JPEG that actually arrived, like the board
        paste = self.received.rsplit(b"-----BEGIN JPEG-----", 1)[1].split(b"-----END JPEG-----")[0]
        size = len(base64.b64decode(b"".join(paste.split())))
        self.pending += response.replace("Received 48213", f"Received {size}").encode()

    def reset_input_buffer(self):
        self.pending = b""

    def flush(self):
        pass

    def open(self):
        pass

    def close(self):
        pass


def fake_connection(*responses, ack_window=16) -> DeviceConnection:
    connection = DeviceConnection(port="fake", timeout=1.0, line_delay=0)
    connection.serial = FakeSerial(*responses, ack_window=ack_window)
    return connection


def jpeg_file(directory: Path, name: str, size=(1200, 800), progressive=True) -> Path:
    path = directory / name
    Image.new("RGB", size, (200, 80, 20)).save(path, "JPEG", progressive=progressive)
    return path


class ParseResponseTest(unittest.TestCase):
    def test_parses_scores_latency_and_label(self):
        result = parse_response(RESPONSE.replace("\x1b[0;32m", "").replace("\x1b[0m", ""))
        self.assertEqual(result.scores, {"fire": 0.912, "nofire": 0.088})
        self.assertEqual(result.label, "fire")
        self.assertEqual(result.latency_ms, 312)

    def test_size_mismatch_is_a_transfer_error(self):
        with self.assertRaises(TransferError):
            parse_response(RESPONSE, sent_bytes=1000)
        with self.assertRaises(TransferError):
            parse_response("Invalid base64 input (3726 chars)\ncmd> ")
        self.assertEqual(parse_response(RESPONSE, sent_bytes=48213).label, "fire")

    def test_failures_raise(self):
        for text in ("Received 10 bytes of JPEG\nInference took 3 ms\nInference failed\ncmd> ",
                     "Invalid base64 input (12 chars)\ncmd> "):
            with self.assertRaises(DeviceError):
                parse_response(text)


class EncodingTest(unittest.TestCase):
    def test_paste_has_markers_lf_lines_and_round_trips(self):
        data = bytes(range(256)) * 10
        paste = encode_paste(data).decode()
        lines = paste.splitlines()
        self.assertEqual(lines[0], "-----BEGIN JPEG-----")
        self.assertEqual(lines[-1], "-----END JPEG-----")
        self.assertNotIn("\r", paste)
        self.assertTrue(all(len(l) <= 128 for l in lines[1:-1]))
        self.assertEqual(base64.b64decode("".join(lines[1:-1])), data)

    def test_prepare_jpeg_downscales_to_baseline(self):
        with tempfile.TemporaryDirectory() as d:
            jpeg = prepare_jpeg(jpeg_file(Path(d), "a.jpg"), max_side=300)
        img = Image.open(io.BytesIO(jpeg))
        self.assertEqual(img.size, (300, 200))
        self.assertFalse(img.info.get("progressive") or img.info.get("progression"))


class DeviceConnectionTest(unittest.TestCase):
    def test_classify_sends_command_and_paste(self):
        connection = fake_connection()
        connection.sync()
        result = connection.classify(b"\xff\xd8jpeg")
        self.assertEqual(result.scores, {"fire": 0.912, "nofire": 0.088})
        self.assertIn(b"infer_b64 --ack\r", connection.serial.received)
        self.assertIn(encode_paste(b"\xff\xd8jpeg"), connection.serial.received)

    def test_waits_for_acks(self):
        # 48213 bytes end in a partial window; 15 full data lines + BEGIN fill exactly one window, so the board acks
        # right before the END marker
        for size in (48213, 128 // 4 * 3 * 15):
            connection = fake_connection()
            jpeg = bytes(range(256)) * (size // 256) + bytes(size % 256)
            self.assertEqual(connection.classify(jpeg).label, "fire")
            self.assertTrue(connection.acks)
            self.assertFalse(connection.serial.overflowed)
            self.assertIn(encode_paste(jpeg), connection.serial.received)

    def test_firmware_without_acks_is_paced(self):
        connection = fake_connection(ack_window=None)
        jpeg = b"x" * 48213
        self.assertEqual(connection.classify(jpeg).label, "fire")
        self.assertFalse(connection.acks)
        self.assertIn(encode_paste(jpeg), connection.serial.received)

    def test_device_failure_raises(self):
        connection = fake_connection("Received 10 bytes of JPEG\r\nInference took 3 ms\r\nInference failed\r\ncmd> ")
        with self.assertRaises(DeviceError):
            connection.classify(b"0123456789")

    def test_lost_transfer_is_retried_slower(self):
        lost = "Invalid base64 input (3726 chars)\r\ncmd> "
        connection = fake_connection(lost, lost, RESPONSE, ack_window=None)
        result = connection.classify_with_retry(b"x" * 48213)
        self.assertEqual(result.label, "fire")
        self.assertEqual(connection.line_delay, 0.002)
        self.assertEqual(connection.serial.received.count(b"-----END JPEG-----"), 3)


class DevicePredictorTest(unittest.TestCase):
    def test_scores_in_class_order_and_cached(self):
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            model = d / "model.tflite"
            model.write_bytes(b"model")
            paths = [jpeg_file(d, "a.jpg"), jpeg_file(d, "b.jpg")]
            cache = d / "cache.jsonl"

            predictor = DevicePredictor(fake_connection(), model, "m", ["nofire", "fire"], cache)
            scores, latencies = predictor.predict_paths(paths)
            np.testing.assert_allclose(scores, [[0.088, 0.912]] * 2, rtol=1e-6)
            np.testing.assert_allclose(latencies, [312, 312])

            # A second run reads everything from the cache, the board isn't asked again
            connection = fake_connection()
            again, _ = DevicePredictor(connection, model, "m", ["nofire", "fire"], cache).predict_paths(paths)
            np.testing.assert_allclose(again, scores)
            self.assertEqual(connection.serial.received, b"")

            # Another model drops the cache
            model.write_bytes(b"other model")
            self.assertEqual(DevicePredictor(fake_connection(), model, "m", ["nofire", "fire"], cache).cache, {})

    def test_label_mismatch_raises(self):
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            model = d / "model.tflite"
            model.write_bytes(b"model")
            predictor = DevicePredictor(fake_connection(), model, "m", ["none", "fire"], d / "cache.jsonl")
            with self.assertRaises(DeviceError):
                predictor.predict_paths([jpeg_file(d, "a.jpg")])


if __name__ == "__main__":
    unittest.main()
