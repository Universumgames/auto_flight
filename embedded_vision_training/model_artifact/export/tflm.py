from __future__ import annotations

import re
from pathlib import Path

RESOLVER_HEADER = Path("tensorflow/lite/micro/micro_mutable_op_resolver.h")
SCHEMA_HEADER = Path("tensorflow/lite/schema/schema_generated.h")


class OpResolverCatalog:
    """
    Which tflite::MicroMutableOpResolver Add* method registers which builtin op, taken from the
    esp-tflite-micro headers the firmware is built against (instead of tf.lite.experimental.Analyzer,
    which would need tensorflow)
    methods: builtin operator code -> (BuiltinOperator name, Add* method)
    """

    def __init__(self, methods: dict[int, tuple[str, str]], source: Path | None = None):
        self.methods = methods
        self.source = source

    @classmethod
    def from_tflm_dir(cls, tflm_dir: Path) -> OpResolverCatalog:
        """
        tflm_dir: esp-tflite-micro component dir
        """
        schema = (tflm_dir / SCHEMA_HEADER).read_text()
        resolver = (tflm_dir / RESOLVER_HEADER).read_text()
        # aliases like BuiltinOperator_MIN = BuiltinOperator_ADD don't match \d+
        codes = {name: int(value) for name, value in re.findall(r"\bBuiltinOperator_(\w+) = (-?\d+)", schema)}
        methods = {}
        for method, name in re.findall(
                r"TfLiteStatus\s+(Add\w+)\s*\([^{}]*\)\s*\{\s*return\s+AddBuiltin\(\s*BuiltinOperator_(\w+)",
                resolver):
            methods.setdefault(codes[name], (name, method))
        return cls(methods, tflm_dir)

    def resolve(self, codes: list[int]) -> list[tuple[str, str]]:
        """
        (BuiltinOperator name, Add* method) per operator code
        """
        ops = []
        for code in codes:
            if code not in self.methods:
                raise ValueError(f"builtin op {code} isn't supported by MicroMutableOpResolver in {self.source}")
            ops.append(self.methods[code])
        return ops
