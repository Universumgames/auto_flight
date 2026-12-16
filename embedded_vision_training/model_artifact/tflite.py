from __future__ import annotations

import struct
from pathlib import Path

from model_artifact.flatbuffer import FlatBuffer


class TFLiteModel:
    """
    A serialized .tflite flatbuffer
    name: e.g. the file name, embedded into the generated C code
    """

    def __init__(self, data: bytes, name: str = "model"):
        if data[4:8] != b"TFL3":
            raise ValueError(f"{name} is not a .tflite model (missing TFL3 file identifier)")
        self.data = data
        self.name = name

    @classmethod
    def from_file(cls, path: Path) -> TFLiteModel:
        return cls(path.read_bytes(), path.name)

    def __len__(self) -> int:
        return len(self.data)

    def operator_codes(self) -> list[int]:
        """Builtin operator codes used by the model (tflite schema: Model.operator_codes)."""
        fb = FlatBuffer(self.data)
        codes = []
        # Model field 1: operator_codes; OperatorCode fields: 0 deprecated_builtin_code (int8),
        # 1 custom_code, 3 builtin_code (int32). Codes >= 127 only fit builtin_code, older
        # converters only write deprecated_builtin_code, so the actual code is the larger one.
        for op_code in fb.tables(fb.root(), 1):
            custom = fb.string(op_code, 1)
            if custom is not None:
                raise ValueError(f"custom op {custom!r} can't be registered automatically")
            deprecated = fb.field(op_code, 0)
            builtin = fb.field(op_code, 3)
            code = max(struct.unpack_from("<b", self.data, deprecated)[0] if deprecated is not None else 0,
                       fb.i32(builtin) if builtin is not None else 0)
            if code not in codes:
                codes.append(code)
        return codes
