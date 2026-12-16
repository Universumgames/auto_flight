"""ModelMetadata as model::kMetadata for the vision_controller, of the packet type CNNClassifierMetadata.

The type is defined in shared_components/flight_com/packets.jtd.json (generated into FlightPackets.generated.hpp by
gen_packets.py), its property names are the keys of the metadata json. This module walks the json along that schema
and writes the C++ initializer, so the schema is the only place the structure is defined: a json key without a
property in the schema is left out with a warning, add it there. gen_packets.py is loaded from next to the schema to
resolve the generated struct names.

model_data.h declares `extern const CNNClassifierMetadata kMetadata`, model_data.cc defines it (std::string /
std::vector / std::map members, so it is initialized at startup, not constexpr).
Metadata of models trained before the config was stored has no config / split / history:
they are std::nullopt / empty there.
"""
from __future__ import annotations

import copy
import importlib.util
import json
import math
import sys
import warnings
from dataclasses import asdict
from pathlib import Path
from types import ModuleType
from typing import Any

from model_artifact.metadata import ModelMetadata

# shared_components/flight_com of the auto_flight repository this package is part of
DEFAULT_PACKET_SCHEMA = Path(__file__).resolve().parents[3] / "shared_components" / "flight_com" / "packets.jtd.json"
PACKET = "CNNClassifierMetadata"
INDENT = "    "


def load_packet_generator(schema_path: Path) -> ModuleType:
    """
    gen_packets.py next to the schema, imported without writing __pycache__ into shared_components
    """
    path = schema_path.parent / "gen_packets.py"
    spec = importlib.util.spec_from_file_location("flight_com_gen_packets", path)
    if spec is None or spec.loader is None or not path.exists():
        raise FileNotFoundError(f"packet generator {path} not found")
    module = importlib.util.module_from_spec(spec)
    dont_write_bytecode = sys.dont_write_bytecode
    sys.dont_write_bytecode = True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = dont_write_bytecode
    return module


def _float(value: float) -> str:
    value = float(value)
    if math.isnan(value):
        return "std::numeric_limits<float>::quiet_NaN()"
    if math.isinf(value):
        return f"{'-' if value < 0 else ''}std::numeric_limits<float>::infinity()"
    return f"{value!r}f"


def _str(value: str) -> str:
    # json string escapes are valid C++ escapes
    return json.dumps(value, ensure_ascii=False)


def _check_keys(data: dict[str, Any], known: list[str], where: str) -> None:
    """
    Warn about keys that have no property in the schema, they are left out of the export
    """
    unknown = sorted(set(data) - set(known))
    if unknown:
        warnings.warn(f"metadata {where or 'root'} has {unknown} without a property in {PACKET} of the packet "
                      f"schema, they are not exported; add them to packets.jtd.json", stacklevel=3)


class CppMetadata:
    """
    Generates model::kMetadata (a CNNClassifierMetadata) from the metadata json along the packet schema
    """

    def __init__(self, metadata: ModelMetadata, packet_schema: Path = DEFAULT_PACKET_SCHEMA):
        self.metadata = metadata
        self.gen = load_packet_generator(packet_schema)
        self.schema = self.gen.Schema(json.loads(packet_schema.read_text(encoding="utf-8")))
        if PACKET not in self.schema.packets:
            raise ValueError(f"{packet_schema} has no packet {PACKET}")

    # ---- types

    def _type_at(self, f, depth: int) -> str:
        """
        C++ type of the value at wrapper depth (0 = the whole property, without std::optional)
        """
        scalar = copy.copy(f)
        scalar.wrappers, scalar.nullable = [], False
        t = self.gen.cpp_type(self.schema, scalar)
        for wrapper in reversed(f.wrappers[depth:]):
            t = f"std::vector<{t}>" if wrapper == "elements" else f"std::map<std::string, {t}>"
        return t

    # ---- values

    def _value(self, f, value: Any, where: str, indent: str, depth: int = 0) -> str:
        if depth == 0 and f.nullable and (value is None or (value == {} and f.ref in self.schema.structs)):
            return "std::nullopt"
        if value is None:
            raise ValueError(f"metadata {where} is null, but not nullable in the packet schema")
        if depth < len(f.wrappers):
            container = self._type_at(f, depth)
            if f.wrappers[depth] == "elements":
                if not isinstance(value, (list, tuple)):
                    raise ValueError(f"metadata {where} should be a list")
                items = [self._value(f, v, f"{where}[{i}]", indent + INDENT, depth + 1) for i, v in enumerate(value)]
            else:
                if not isinstance(value, dict):
                    raise ValueError(f"metadata {where} should be an object")
                items = [f"{{{_str(k)}, {self._value(f, v, f'{where}.{k}', indent + INDENT, depth + 1)}}}"
                         for k, v in value.items()]
            if not items:
                return f"{container}{{}}"
            if f.ref in self.schema.structs:  # one item per line
                return f"{container}{{\n" + "".join(f"{indent}{INDENT}{item},\n" for item in items) + f"{indent}}}"
            return f"{container}{{{', '.join(items)}}}"
        return self._scalar(f, value, where, indent)

    def _scalar(self, f, value: Any, where: str, indent: str) -> str:
        if f.ref in self.schema.structs:
            if not isinstance(value, dict):
                raise ValueError(f"metadata {where} should be an object")
            return f.ref + self._struct_body(self.schema.structs[f.ref][1], value, where, indent)
        if f.ref in self.schema.enums:
            return f"{f.ref}::{self.gen.upper(value)}"
        if f.prim == "boolean":
            return "true" if value else "false"
        if f.prim in ("float32", "float64"):
            return _float(value)
        if f.prim in ("string", "timestamp"):
            return _str(str(value))
        return str(int(value))

    def _struct_body(self, fields: list, data: dict[str, Any], where: str, indent: str) -> str:
        _check_keys(data, [f.name for f in fields], where)
        lines = [f"{indent}{INDENT}.{f.name} = {self._field(f, data, where, indent + INDENT)}," for f in fields]
        return "{\n" + "\n".join(lines) + f"\n{indent}}}"

    def _field(self, f, data: dict[str, Any], where: str, indent: str) -> str:
        path = f"{where}.{f.name}" if where else f.name
        if f.name not in data:
            if f.nullable:
                return "std::nullopt"
            if f.wrappers:
                return f"{self._type_at(f, 0)}{{}}"
            raise ValueError(f"metadata has no {path}, which the packet schema requires")
        return self._value(f, data[f.name], path, indent)

    # ---- output

    def header(self) -> str:
        return (
            "\n// ---------------------------------------------------------------- metadata (models/<name>.json)\n"
            '#include "FlightPackets.generated.hpp"\n\n'
            "namespace model {\n"
            "// models/<name>.json as packet (shared_components/flight_com/packets.jtd.json), defined in the .cc\n"
            f"extern const {PACKET} kMetadata;\n"
            "}  // namespace model\n"
        )

    def source(self) -> str:
        _, fields = self.schema.packets[PACKET]
        own = self.schema.own_fields(fields)
        data = asdict(self.metadata)
        _check_keys(data, [f.name for f in own], "")
        assignments = "".join(f"{INDENT}m.{f.name} = {self._field(f, data, '', INDENT)};\n" for f in own)
        return (
            "\n#include <limits>\n\n"
            "namespace model {\n"
            "// generated from models/<name>.json\n"
            f"const {PACKET} kMetadata = [] {{\n"
            f"{INDENT}{PACKET} m;\n"
            + assignments
            + f"{INDENT}return m;\n"
            "}();\n"
            "}  // namespace model\n"
        )
