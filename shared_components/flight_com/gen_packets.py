#!/usr/bin/env python3
"""Generates the flight_com packet definitions from packets.jtd.json.

packets.jtd.json is an RFC 8927 JSON Type Definition plus code generation hints in
`metadata`, with one extension: a definition with metadata.extends inherits the
properties of that definition, so packets don't repeat the BasePacket fields.
A definition with `properties` but without metadata.extends is a plain struct (no PacketType).

Supported property forms: type, ref, enum (via ref), elements (std::vector / List),
values (std::map<std::string, T> / Map<String, T>), nested in any order, `nullable`
(std::optional / T?, written as null, decoded as null when null or missing), and inline
objects: a property (or elements/values item) with its own `properties` becomes a struct
named <Parent><Field> (PascalCase) or its metadata.name, so nested data needs no separate
top-level definitions. Other definitions can ref that generated name.
--out-jtd writes the flattened plain-JTD equivalent for standard JTD validators.
The official jtd-codegen has no C++ or Kotlin target, hence this script. It emits:

  - C++, as two headers:
      FlightTypes.generated.hpp    constants, enum class PacketType, the shared enums
                                   (NLOHMANN_JSON_SERIALIZE_ENUM) and structs
                                   (NLOHMANN_DEFINE_TYPE_INTRUSIVE); only needs nlohmann
      FlightPackets.generated.hpp  BasePacket and every packet struct
                                   (NLOHMANN_DEFINE_DERIVED_TYPE_INTRUSIVE)
  - Kotlin, as two files (same split as the hand-written FrontendPackets.kt /
    FrontendPacketsWire.kt, see the Swift Export note there):
      FrontendPackets.generated.kt      public plain types + FrontendPackets CBOR codec,
                                        the API Swift and Android use
      FrontendPacketsWire.generated.kt  `internal` @Serializable wire twins + conversions

Usage:
    python3 gen_packets.py --out-cpp <dir>      # writes both C++ headers into <dir>
    python3 gen_packets.py --out-jtd <file>     # flattened plain JTD
    python3 gen_packets.py --out-kotlin <dir>   # writes both Kotlin files into <dir>
    python3 gen_packets.py --out-puml <file>    # PlantUML class diagram of all packets
    python3 gen_packets.py --out-puml-simple <file>  # only BasePacket, packet names, PacketType
    # exits 1 if the given files differ from what would be generated:
    python3 gen_packets.py --check --out-cpp <dir> --out-kotlin <dir>

Metadata keys understood (all optional, "//"-prefixed keys are comments):
  root:        constants{NAME: {type, value, description}}, packetTypes{NAME: {value,
               packet, description, group}}, cpp.packetIncludes[], kotlin.package,
               kotlin.imports[], kotlin.prelude[]
  definition:  description, basePacket, extends, cppBody[] (raw lines inside the struct),
               kotlinBody[] (raw lines inside the public Kotlin class / enum, e.g. custom methods;
               not with kotlinExternal),
               values{wire: int} + descriptions{wire: text} + kotlinExtraValues[] (enums, Kotlin-only values placed first),
               kotlinName, kotlinExternal (use an existing Kotlin class, only generate the
               wire twin), kotlinRejectNaN, kotlinDecoder, kotlinAliases{alias: field or field.path},
               cppPrivate (true: every own property is a private C++ member with a read-only
               get<Field>() accessor, only set by the constructor or by decoding)
  inline obj:  name (struct name instead of <Parent><Field>), description
  property /
  type alias:  description, default (JSON value), cppDefault (C++ expression), cppType,
               kotlinType, enum: "PacketType" (uint8 holding a PacketType),
               cppPrivate (overrides the definition's cppPrivate for this property)
"""
import argparse
import json
import sys
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
DEFAULT_SCHEMA = SCRIPT_DIR / "packets.jtd.json"

GENERATED_NOTICE = (
    "GENERATED FILE - DO NOT EDIT BY HAND.\n"
    "Source of truth: shared_components/flight_com/packets.jtd.json\n"
    "Regenerate with shared_components/flight_com/gen_packets.py"
)

CPP_TYPES = {
    "boolean": "bool", "float32": "float", "float64": "double",
    "int8": "int8_t", "uint8": "uint8_t", "int16": "int16_t", "uint16": "uint16_t",
    "int32": "int32_t", "uint32": "uint32_t", "string": "std::string", "timestamp": "std::string",
}
KOTLIN_TYPES = {
    "boolean": "Boolean", "float32": "Float", "float64": "Double",
    "int8": "Byte", "uint8": "UByte", "int16": "Short", "uint16": "UShort",
    "int32": "Int", "uint32": "UInt", "string": "String", "timestamp": "String",
}


def strip_comments(value):
    if isinstance(value, dict):
        return {k: strip_comments(v) for k, v in value.items() if not k.startswith("//")}
    if isinstance(value, list):
        return [strip_comments(v) for v in value]
    return value


def parse_int(value) -> int:
    return value if isinstance(value, int) else int(value, 0)


def upper(wire: str) -> str:
    """connecting -> CONNECTING, someValue -> SOME_VALUE"""
    out = "".join("_" + c if c.isupper() else c for c in wire)
    return out.replace("-", "_").upper()


def doc_lines(text: str | None) -> list[str]:
    return text.splitlines() if text else []


# --------------------------------------------------------------------------------------
# Schema model
# --------------------------------------------------------------------------------------

def flatten_jtd(raw: dict) -> dict:
    """The schema as plain RFC 8927 JTD: inherited properties copied into every extending definition."""
    flat = json.loads(json.dumps(raw))
    defs = flat.get("definitions", {})
    for d in defs.values():
        parent = d.get("metadata", {}).get("extends")
        if parent:
            d["properties"] = {**defs[parent]["properties"], **d.get("properties", {})}
    return flat


def pascal(name: str) -> str:
    """source_history -> SourceHistory, positiveClass -> PositiveClass"""
    return "".join(part[:1].upper() + part[1:] for part in name.replace("-", "_").split("_"))


def hoist_inline(defs: dict) -> dict:
    """Returns defs with every inline object schema ({"properties": ...} inside a property,
    possibly wrapped in elements/values) moved to its own definition and replaced by a ref.
    The name is the inline schema's metadata.name, else <Parent><Field> in PascalCase."""
    out = dict(defs)

    def hoist(owner: str, field: str, schema: dict) -> dict:
        for wrapper in ("elements", "values"):
            if wrapper in schema:
                return {**schema, wrapper: hoist(owner, field, schema[wrapper])}
        if "properties" not in schema:
            return schema
        inner = {k: v for k, v in schema.items() if k not in ("nullable",)}
        meta = dict(inner.get("metadata", {}))
        name = meta.pop("name", None) or owner + pascal(field)
        if name in out:
            raise SystemExit(f"error: inline object {owner}.{field}: definition {name} already exists")
        inner["metadata"] = meta
        out[name] = inner
        visit(name)
        ref = {"ref": name}
        if schema.get("nullable"):
            ref["nullable"] = True
        if "description" in meta:
            ref["metadata"] = {"description": meta["description"]}
        return ref

    def visit(name: str):
        d = out[name]
        if "properties" in d:
            out[name] = {**d, "properties": {n: hoist(name, n, p) for n, p in d["properties"].items()}}

    for name in list(defs):
        visit(name)
    return out


class Field:
    """One property, with refs to type aliases (e.g. Timestamp) already resolved.
    wrappers lists the containers around the item type, outermost first ("elements" ->
    std::vector / List, "values" -> std::map<std::string, ...> / Map<String, ...>);
    nullable wraps the whole thing in std::optional / `?`."""

    def __init__(self, name: str, schema: dict, defs: dict):
        self.name = name
        self.meta = dict(schema.get("metadata", {}))
        self.private = False  # set by Schema, the definition's cppPrivate is the default
        self.nullable = bool(schema.get("nullable"))
        self.wrappers = []
        while "elements" in schema or "values" in schema:
            wrapper = "elements" if "elements" in schema else "values"
            self.wrappers.append(wrapper)
            schema = schema[wrapper]
            if schema.get("nullable"):
                raise SystemExit(f"error: {name}: nullable container items are not supported")
            self.meta = {**schema.get("metadata", {}), **self.meta}
        self.ref = schema.get("ref")
        self.prim = schema.get("type")
        self.alias = None  # name of the resolved type alias (e.g. Timestamp), for the diagram
        # Inline type aliases: a ref to a definition in "type" form carries its metadata along.
        if self.ref and "type" in defs[self.ref]:
            alias = defs[self.ref]
            alias_meta = {k: v for k, v in alias.get("metadata", {}).items() if k != "description"}
            self.meta = {**alias_meta, **self.meta}
            self.prim, self.alias, self.ref = alias["type"], self.ref, None
        if self.ref is None and self.prim is None:
            raise SystemExit(f"error: {name}: needs a `type`, `ref` or `elements`")

    @property
    def elements(self) -> bool:
        """True for any container (list or map), i.e. no scalar default/literal applies."""
        return bool(self.wrappers)

    @property
    def is_packet_type(self) -> bool:
        return self.meta.get("enum") == "PacketType"


class Schema:
    def __init__(self, raw: dict):
        raw = strip_comments(raw)
        self.meta = raw.get("metadata", {})
        self.defs = hoist_inline(raw.get("definitions", {}))
        self.constants = self.meta.get("constants", {})
        self.packet_types = {name: {**e, "value": parse_int(e["value"])}
                             for name, e in self.meta.get("packetTypes", {}).items()}

        self.enums, self.structs, self.packets = {}, {}, {}
        bases = [n for n, d in self.defs.items() if d.get("metadata", {}).get("basePacket")]
        if len(bases) != 1:
            raise SystemExit("error: exactly one definition needs metadata.basePacket")
        base_def = self.defs[bases[0]]
        self.base = (bases[0], base_def, [Field(n, p, self.defs) for n, p in base_def["properties"].items()])

        for name, d in self.defs.items():
            m = d.get("metadata", {})
            if "enum" in d:
                self.enums[name] = d
            elif m.get("basePacket"):
                continue
            elif "properties" in d:
                fields = [Field(n, p, self.defs) for n, p in d["properties"].items()]
                for f in fields:
                    f.private = bool(f.meta.get("cppPrivate", m.get("cppPrivate", False)))
                if m.get("extends"):
                    # JTD has no inheritance: the base properties are merged in here (and by
                    # flatten_jtd() for plain JTD validators), the definition only lists its own.
                    self.packets[name] = (d, self.base[2] + fields)
                else:
                    self.structs[name] = (d, fields)
            elif "type" not in d:
                raise SystemExit(f"error: definition {name}: unsupported form")
        self.validate()

    def validate(self):
        base_name, _, base_fields = self.base
        base_names = [f.name for f in base_fields]
        for name, (d, fields) in self.packets.items():
            if d["metadata"]["extends"] != base_name:
                raise SystemExit(f"error: {name} extends unknown {d['metadata']['extends']}")
            redeclared = set(base_names) & set(d.get("properties", {}))
            if redeclared:
                raise SystemExit(f"error: {name} redeclares inherited {base_name} properties {sorted(redeclared)}")
        for name, entry in self.packet_types.items():
            if entry.get("packet") and entry["packet"] not in self.packets:
                raise SystemExit(f"error: packetTypes.{name}: unknown packet {entry['packet']}")
        sent = [e["packet"] for e in self.packet_types.values() if e.get("packet")]
        for name in self.packets:
            if sent.count(name) != 1:
                raise SystemExit(f"error: packet {name} must appear exactly once in packetTypes")
        for name, d in self.enums.items():
            values = d.get("metadata", {}).get("values", {})
            if set(values) - set(d["enum"]):
                raise SystemExit(f"error: enum {name}: `values` has entries not in `enum`")

    def own_fields(self, fields: list[Field]) -> list[Field]:
        return fields[len(self.base[2]):]

    def packet_type_of(self, packet: str) -> str:
        return next(n for n, e in self.packet_types.items() if e.get("packet") == packet)

    def struct_order(self) -> list[str]:
        """Shared structs, dependencies first."""
        order, seen = [], set()

        def visit(name):
            if name in seen or name not in self.structs:
                return
            seen.add(name)
            for f in self.structs[name][1]:
                if f.ref:
                    visit(f.ref)
            order.append(name)

        for name in self.structs:
            visit(name)
        return order


# --------------------------------------------------------------------------------------
# C++
# --------------------------------------------------------------------------------------

def cpp_type(s: Schema, f: Field) -> str:
    if "cppType" in f.meta:
        t = f.meta["cppType"]
    elif f.is_packet_type:
        t = "PacketType"
    elif f.ref:
        t = f.ref
    else:
        t = CPP_TYPES[f.prim]
    for wrapper in reversed(f.wrappers):
        t = f"std::vector<{t}>" if wrapper == "elements" else f"std::map<std::string, {t}>"
    return f"std::optional<{t}>" if f.nullable else t


def cpp_literal(s: Schema, f: Field, value) -> str:
    if f.is_packet_type:
        return f"PacketType::{value}"
    if f.ref in s.enums:
        return f"{f.ref}::{upper(value)}"
    if f.ref in s.structs:
        fields = s.structs[f.ref][1]
        if any(sub.private for sub in fields):  # not an aggregate, see cpp_struct_constructors
            args = ", ".join(cpp_literal(s, sub, value[sub.name]) if sub.name in value else cpp_default(s, sub) for sub in fields)
            return f"{f.ref}({args})"
        inits = ", ".join(f".{sub.name} = {cpp_literal(s, sub, value[sub.name])}" for sub in fields if sub.name in value)
        return f"{f.ref}{{{inits}}}"
    if isinstance(value, bool):
        return "true" if value else "false"
    if f.prim in ("float32",):
        return f"{float(value)}f"
    if f.prim in ("float64",):
        return f"{float(value)}"
    if f.prim in ("string", "timestamp"):
        return json.dumps(value)
    return str(value)


def cpp_default(s: Schema, f: Field) -> str:
    """Initializer expression for a member / parameter default."""
    if "cppDefault" in f.meta:
        return f.meta["cppDefault"]
    if "default" in f.meta and not f.elements:
        return cpp_literal(s, f, f.meta["default"])
    if f.nullable:
        return "std::nullopt"
    t = cpp_type(s, f)
    if f.elements or f.ref in s.structs:
        return f"{t}{{}}"
    if f.is_packet_type:
        return f"PacketType::{next(iter(s.packet_types))}"
    if f.ref in s.enums:
        return f"{f.ref}::{upper(s.enums[f.ref]['enum'][0])}"
    if f.prim == "boolean":
        return "false"
    if f.prim in ("string", "timestamp"):
        return '""'
    return "0"


def cpp_json_functions(name: str, fields: list[Field], base: str | None = None) -> list[str]:
    """nlohmann (de)serialization of a struct. The NLOHMANN_DEFINE_* macros require every key
    (and their _WITH_DEFAULT variants don't compile with std::optional), so a struct with nullable
    fields gets hand-rolled functions instead: nullable fields are written as null and decode
    to std::nullopt when null or missing, every other key stays required."""
    names = ", ".join(f.name for f in fields)
    if not any(f.nullable for f in fields):
        if base:
            return [f"    NLOHMANN_DEFINE_DERIVED_TYPE_INTRUSIVE({name}, {base}, {names})"]
        return [f"    NLOHMANN_DEFINE_TYPE_INTRUSIVE({name}, {names})"]
    out = [f"    friend void to_json(nlohmann::json& j, const {name}& v) {{"]
    if base:
        out.append(f"        to_json(j, static_cast<const {base}&>(v));")
    out += [f'        j["{f.name}"] = v.{f.name};' for f in fields]
    out += ["    }", "", f"    friend void from_json(const nlohmann::json& j, {name}& v) {{"]
    if base:
        out.append(f"        from_json(j, static_cast<{base}&>(v));")
    for f in fields:
        if f.nullable:
            # nlohmann's own std::optional from_json is disabled while implicit conversions are on (the default)
            out.append(f'        if (auto it = j.find("{f.name}"); it != j.end() && !it->is_null()) '
                       f'v.{f.name} = it->get<decltype(v.{f.name})::value_type>(); else v.{f.name} = std::nullopt;')
        else:
            out.append(f'        j.at("{f.name}").get_to(v.{f.name});')
    out.append("    }")
    return out


def cpp_doc(text, indent="") -> list[str]:
    return [f"{indent}/// {line}" for line in doc_lines(text)]


def cpp_members(s: Schema, fields: list[Field]) -> list[str]:
    """Member declarations in schema order (= initialization order), switching the access
    specifier around private ones. Always ends in a public section."""
    out, private = [], False
    for f in fields:
        if f.private != private:
            private = f.private
            out.append("private:" if private else "public:")
        out += cpp_doc(f.meta.get("description"), "    ")
        out.append(f"    {cpp_type(s, f)} {f.name} = {cpp_default(s, f)};")
    if private:
        out.append("public:")
    return out


def cpp_is_class_type(s: Schema, f: Field) -> bool:
    """True if copying the field isn't trivially cheap: pass by reference, move into members."""
    return f.elements or f.nullable or f.ref in s.structs or cpp_type(s, f) == "std::string"


def cpp_getters(s: Schema, fields: list[Field]) -> list[str]:
    """Read-only accessors of the private fields."""
    out = []
    for f in fields:
        if not f.private:
            continue
        t = cpp_type(s, f)
        out += cpp_doc(f.meta.get("description"), "    ")
        out.append(f"    [[nodiscard]] {f'const {t}&' if cpp_is_class_type(s, f) else t} get{pascal(f.name)}() const {{ return {f.name}; }}")
    return out + [""] if out else []


def cpp_struct_constructors(s: Schema, name: str, fields: list[Field]) -> list[str]:
    """A struct with private fields is no aggregate, so it needs a constructor to set them."""
    if not any(f.private for f in fields):
        return []
    params = ", ".join(f"{cpp_type(s, f)} {f.name}" for f in fields)
    inits = ", ".join(f"{f.name}(std::move({f.name}))" if cpp_is_class_type(s, f) else f"{f.name}({f.name})" for f in fields)
    return [f"    {name}() = default;", "", f"    explicit {name}({params}) :", f"        {inits} {{}}", ""]


def cpp_to_string(name: str, fields: list[Field], base: str | None = None) -> str:
    parts = [f'std::string("{name}{{")']
    sep = ""
    if base:
        parts.append(f'"base=" + {base}::toString()')
        sep = ", "
    for f in fields:
        parts.append(f'"{sep}{f.name}=" + flight_com_detail::toString({f.name})')
        sep = ", "
    parts.append('"}"')
    return " + ".join(parts)


CPP_TYPES_FILE = "FlightTypes.generated.hpp"
CPP_PACKETS_FILE = "FlightPackets.generated.hpp"


def gen_cpp(s: Schema) -> dict[str, str]:
    """Returns {file name: content}: the plain types header (only needs nlohmann) and the
    packets header on top of it (also needs metadata.cpp.packetIncludes, e.g. DeviceId)."""
    base_name, base_def, base_fields = s.base
    notice = [f"// {line}" for line in GENERATED_NOTICE.splitlines()]
    out = ["#pragma once", ""] + notice + [""]
    out += [f"#include <{inc}>" for inc in ("cstdint", "cstddef", "map", "optional", "string", "type_traits", "utility", "vector")]
    out += ["", "#include <nlohmann/json.hpp>", ""]
    out += [f"#include {inc}" for inc in s.meta.get("cpp", {}).get("packetIncludes", [])] + [""]

    # constants
    out.append("// ---- constants ----")
    for name, c in s.constants.items():
        out += cpp_doc(c.get("description"))
        out.append(f"inline constexpr {CPP_TYPES[c['type']]} {name} = {c['value']};")
    out.append("")

    # PacketType
    out.append("enum class PacketType: uint8_t {")
    group = None
    for name, e in s.packet_types.items():
        if e.get("group") and e["group"] != group:
            group = e["group"]
            out.append(f"    // {group}")
        out += cpp_doc(e.get("description"), "    ")
        out.append(f"    {name} = 0x{e['value']:02X},")
    out.append("};")
    out.append("")
    out.append("constexpr const char* packetTypeName(PacketType type) {")
    out.append("    switch (type) {")
    for name in s.packet_types:
        out.append(f'    case PacketType::{name}: return "{name}";')
    out.append("    }")
    out.append('    return "UNKNOWN";')
    out.append("}")
    out.append("")
    out.append("constexpr bool isKnownPacketType(uint8_t value) {")
    out.append("    switch (value) {")
    for e in s.packet_types.values():
        out.append(f"    case 0x{e['value']:02X}:")
    out.append("        return true;")
    out.append("    default:")
    out.append("        return false;")
    out.append("    }")
    out.append("}")
    out.append("")

    # enums
    for name, d in s.enums.items():
        m = d.get("metadata", {})
        values = {k: parse_int(v) for k, v in m.get("values", {}).items()}
        descs = m.get("descriptions", {})
        out += cpp_doc(m.get("description"))
        out.append(f"enum class {name}: uint8_t {{")
        for i, wire in enumerate(d["enum"]):
            value = values.get(wire, i)
            comment = f" ///< {descs[wire]}" if wire in descs else ""
            out.append(f"    {upper(wire)} = 0x{value:02X},{comment}")
        out.append("};")
        out.append("")
        out.append(f"NLOHMANN_JSON_SERIALIZE_ENUM({name}, {{")
        for wire in d["enum"]:
            out.append(f'    {{{name}::{upper(wire)}, "{wire}"}},')
        out.append("})")
        out.append("")

    # toString helper used by every generated struct
    out += [
        "namespace flight_com_detail {",
        "template <typename T>",
        "std::string toString(const std::vector<T>& value);",
        "template <typename T>",
        "std::string toString(const std::map<std::string, T>& value);",
        "template <typename T>",
        "std::string toString(const std::optional<T>& value);",
        "",
        "template <typename T>",
        "std::string toString(const T& value) {",
        "    if constexpr (std::is_same_v<T, bool>) return value ? \"true\" : \"false\";",
        "    else if constexpr (std::is_enum_v<T>) return std::to_string(static_cast<int>(value));",
        "    else if constexpr (std::is_arithmetic_v<T>) return std::to_string(value);",
        "    else if constexpr (std::is_same_v<T, std::string>) return value;",
        "    else return value.toString();",
        "}",
        "",
        "template <typename T>",
        "std::string toString(const std::vector<T>& value) {",
        "    return \"[\" + std::to_string(value.size()) + \" items]\";",
        "}",
        "",
        "template <typename T>",
        "std::string toString(const std::map<std::string, T>& value) {",
        "    return \"{\" + std::to_string(value.size()) + \" entries}\";",
        "}",
        "",
        "template <typename T>",
        "std::string toString(const std::optional<T>& value) {",
        "    return value ? toString(*value) : std::string(\"null\");",
        "}",
        "} // namespace flight_com_detail",
        "",
    ]

    # shared structs
    for name in s.struct_order():
        d, fields = s.structs[name]
        m = d.get("metadata", {})
        out += cpp_doc(m.get("description"))
        out.append(f"struct {name} {{")
        out += cpp_members(s, fields)
        out.append("")
        out += cpp_struct_constructors(s, name, fields)
        out += cpp_getters(s, fields)
        out += cpp_json_functions(name, fields)
        out.append("")
        out.append(f"    bool operator==(const {name}& other) const = default;")
        out.append("")
        out.append("    std::string toString() const {")
        out.append(f"        return {cpp_to_string(name, fields)};")
        out.append("    }")
        if m.get("cppBody"):
            out.append("")
            out += [f"    {line}" if line else "" for line in m["cppBody"]]
        out.append("};")
        out.append("")

    types_header = "\n".join(out)

    # packet infrastructure
    out = ["#pragma once", ""] + notice + [""]
    out += [f"#include <{inc}>" for inc in ("cstring", "ctime", "memory", "utility")]
    out += ["", f'#include "{CPP_TYPES_FILE}"']
    out += [f"#include {inc}" for inc in s.meta.get("cpp", {}).get("packetIncludes", [])]
    out.append("")
    out += [
        "typedef const uint8_t* RawSerializedPacket;",
        "typedef std::pair<std::unique_ptr<uint8_t[]>, size_t> SerializedPacket;",
        "",
        "#define SERIALIZE_THIS_PACKET() \\",
        "    nlohmann::json j = *this; \\",
        "    std::vector<uint8_t> buffer; \\",
        "    try{ \\",
        "        nlohmann::json::to_cbor(j, buffer); \\",
        "    } catch (const std::exception& e) { \\",
        "        ESP_LOGE(\"BasePacket\", \"Error serializing packet: %s\", e.what()); \\",
        "    } \\",
        "    auto packet = std::make_unique<uint8_t[]>(buffer.size()); \\",
        "    std::memcpy(packet.get(), buffer.data(), buffer.size()); \\",
        "    return {std::move(packet), buffer.size()};",
        "",
        "#define DESERIALIZE_TO_THIS_PACKET(packet, len) \\",
        "    try { \\",
        "        nlohmann::json j = nlohmann::json::from_cbor(packet, packet + len); \\",
        "        j.get_to(*this); \\",
        "    } catch (const std::exception& e) { \\",
        "        ESP_LOGE(\"BasePacket\", \"Error deserializing packet: %s\", e.what()); \\",
        "    }",
        "",
        "struct IBasePacket {",
        "    virtual std::string toString() = 0;",
        "    virtual ~IBasePacket() = default;",
        "    [[nodiscard]] virtual SerializedPacket serialize() const = 0;",
        "};",
        "",
    ]

    # BasePacket
    ts, ty, did = base_fields[:3]
    out += cpp_doc(base_def.get("metadata", {}).get("description"))
    out.append(f"struct {base_name} : public IBasePacket {{")
    out += cpp_members(s, base_fields)
    out += [
        "",
        "    std::string toString() override {",
        f"        return {cpp_to_string(base_name, base_fields)};",
        "    }",
        "",
        f"    {base_name}(const {base_name}& packet) = default;",
        "",
        f"    {base_name}(RawSerializedPacket packet, size_t len) {{",
        "        DESERIALIZE_TO_THIS_PACKET(packet, len);",
        "    }",
        "",
        f"    {base_name}({cpp_type(s, ts)} time = 0, PacketType type = {cpp_default(s, ty)}) : {ts.name}(time), {ty.name}(type) {{}}",
        "",
        f"    NLOHMANN_DEFINE_TYPE_INTRUSIVE({base_name}, {', '.join(f.name for f in base_fields)})",
        "",
        "    [[nodiscard]] SerializedPacket serialize() const override {",
        "        SERIALIZE_THIS_PACKET();",
        "    }",
        "",
        "private:",
        f"    {base_name}({cpp_type(s, ts)} time, PacketType type, {cpp_type(s, did)} id) : {ts.name}(time), {ty.name}(type), {did.name}(id) {{}}",
        "public:",
        f"    static {base_name} nullPacket({cpp_type(s, did)} id, PacketType type, {cpp_type(s, ts)} time = 0) {{",
        "        return {time, type, id};",
        "    }",
        "    void updateTimestamp(time_t t) { timestamp = t; }",
        "};",
        "",
    ]

    # packets
    for name, (d, fields) in s.packets.items():
        m = d.get("metadata", {})
        own = s.own_fields(fields)
        ptype = s.packet_type_of(name)
        params = ", ".join([f"{cpp_type(s, ts)} time = 0"] + [f"{cpp_type(s, f)} {f.name} = {cpp_default(s, f)}" for f in own])
        inits = ", ".join([f"{base_name}(time, TYPE)"] + [
            f"{f.name}(std::move({f.name}))" if f.elements or f.nullable or f.ref in s.structs else f"{f.name}({f.name})" for f in own])
        out += cpp_doc(m.get("description"))
        out.append(f"struct {name} : public {base_name} {{")
        out.append(f"    static constexpr PacketType TYPE = PacketType::{ptype};")
        out.append("")
        out += cpp_members(s, own)
        out += [
            "",
            "    std::string toString() override {",
            f"        return {cpp_to_string(name, own, base_name)};",
            "    }",
            "",
            f"    {name}(const {name}& packet) = default;",
            "",
            f"    {name}(RawSerializedPacket packet, size_t len) : {base_name}() {{",
            "        DESERIALIZE_TO_THIS_PACKET(packet, len);",
            "    }",
            "",
            f"    {name}({params}) :",
            f"        {inits} {{}}",
            "",
            "    [[nodiscard]] SerializedPacket serialize() const override {",
            "        SERIALIZE_THIS_PACKET();",
            "    }",
            "",
        ]
        out += cpp_getters(s, own)
        out += cpp_json_functions(name, own, base_name)
        if m.get("cppBody"):
            out.append("")
            out += [f"    {line}" if line else "" for line in m["cppBody"]]
        out.append("};")
        out.append("")
    return {CPP_TYPES_FILE: types_header, CPP_PACKETS_FILE: "\n".join(out)}


# --------------------------------------------------------------------------------------
# Kotlin
# --------------------------------------------------------------------------------------

def kt_name(s: Schema, name: str) -> str:
    """Public Kotlin name of a definition."""
    d = s.defs[name]
    m = d.get("metadata", {})
    return m.get("kotlinExternal") or m.get("kotlinName") or name


def kt_wire_name(name: str) -> str:
    return f"{name}Wire"


def kt_scalar(s: Schema, f: Field, wire: bool) -> str:
    if f.is_packet_type:
        return "Int" if wire else "PacketType"
    if f.ref:
        return kt_wire_name(f.ref) if wire else kt_name(s, f.ref)
    return f.meta.get("kotlinType") or KOTLIN_TYPES[f.prim]


def kt_type(s: Schema, f: Field, wire: bool) -> str:
    t = kt_scalar(s, f, wire)
    for wrapper in reversed(f.wrappers):
        t = f"List<{t}>" if wrapper == "elements" else f"Map<String, {t}>"
    return f"{t}?" if f.nullable else t


def kt_needs_conversion(f: Field) -> bool:
    return f.is_packet_type or f.ref is not None


def kt_convert(s: Schema, f: Field, expr: str, to_wire: bool) -> str:
    if not kt_needs_conversion(f):
        return expr
    if f.is_packet_type:
        one = (lambda e: f"{e}.wireValue") if to_wire else (lambda e: f"packetTypeOf({e})")
    else:
        one = (lambda e: f"{e}.toWire()") if to_wire else (lambda e: f"{e}.toPublic()")

    def wrap(e: str, depth: int) -> str:
        if depth == len(f.wrappers):
            return one(e)
        v = f"v{depth}"
        inner = wrap(v, depth + 1)
        call = "map" if f.wrappers[depth] == "elements" else "mapValues"
        arg = f"{v} ->" if call == "map" else f"(_, {v}) ->"
        dot = "?." if f.nullable and depth == 0 else "."
        if call == "map" and len(f.wrappers) == 1:
            return f"{e}{dot}map {{ {one('it')} }}"
        return f"{e}{dot}{call} {{ {arg} {inner} }}"

    if f.nullable and not f.wrappers:
        return f"{expr}?.let {{ {one('it')} }}"
    return wrap(expr, 0)


def kt_literal(s: Schema, f: Field, value) -> str:
    if f.is_packet_type:
        return f"PacketType.{value}"
    if f.ref in s.enums:
        return f"{kt_name(s, f.ref)}.{upper(value)}"
    if f.ref in s.structs:
        fields = s.structs[f.ref][1]
        args = ", ".join(f"{sub.name} = {kt_literal(s, sub, value[sub.name])}" for sub in fields if sub.name in value)
        return f"{kt_name(s, f.ref)}({args})"
    t = kt_scalar(s, f, wire=False)
    if isinstance(value, bool):
        return "true" if value else "false"
    if t == "Float":
        return f"{float(value)}f"
    if t == "Double":
        return f"{float(value)}"
    if t in ("UInt", "UByte", "UShort"):
        return f"{value}u"
    if t == "ULong":
        return f"{value}uL"
    if t == "Long":
        return f"{value}L"
    if t == "String":
        return json.dumps(value)
    return str(value)


def kt_doc(text, indent="") -> list[str]:
    lines = doc_lines(text)
    if not lines:
        return []
    if len(lines) == 1:
        return [f"{indent}/** {lines[0]} */"]
    return [f"{indent}/**"] + [f"{indent} * {line}" for line in lines] + [f"{indent} */"]


def kt_body(m: dict) -> list[str]:
    """metadata.kotlinBody: raw lines placed inside the public Kotlin type's body, indented one level."""
    return [f"    {line}" if line else "" for line in m.get("kotlinBody", [])]


def kt_param(s: Schema, f: Field, override: bool = False) -> list[str]:
    out = kt_doc(f.meta.get("description"), "    ")
    default = f" = {kt_literal(s, f, f.meta['default'])}" if "default" in f.meta and not f.elements else ""
    if not default and f.nullable:
        default = " = null"
    out.append(f"    {'override ' if override else ''}val {f.name}: {kt_type(s, f, wire=False)}{default},")
    return out


def kt_wire_class(s: Schema, name: str, fields: list[Field]) -> list[str]:
    # No default values here: Cbor would skip encoding a field equal to its default, which
    # the C++ side (NLOHMANN_DEFINE_TYPE_INTRUSIVE requires every key) rejects.
    out = ["@Serializable", f"internal data class {kt_wire_name(name)}("]
    out += [f"    val {f.name}: {kt_type(s, f, wire=True)}," for f in fields]
    out.append(")")
    return out


KOTLIN_PUBLIC_FILE = "FrontendPackets.generated.kt"
KOTLIN_WIRE_FILE = "FrontendPacketsWire.generated.kt"


def kt_header(km: dict, imports: list[str]) -> list[str]:
    out = [f"// {line}" for line in GENERATED_NOTICE.splitlines()]
    out += ["", f"package {km['package']}", ""]
    out += [f"import {i}" for i in imports]
    out.append("")
    return out


def gen_kotlin(s: Schema) -> dict[str, str]:
    """Returns {file name: content}: the public (Swift-facing) file and the internal wire file."""
    km = s.meta.get("kotlin", {})
    base_name, base_def, base_fields = s.base
    ts, ty, did = base_fields[:3]

    pub = kt_header(km, list(km.get("imports", [])) + [
        "kotlinx.serialization.ExperimentalSerializationApi",
        "kotlinx.serialization.MissingFieldException",
        "kotlinx.serialization.cbor.Cbor",
        "kotlinx.serialization.decodeFromByteArray",
        "kotlinx.serialization.encodeToByteArray",
        "kotlin.time.Clock",
    ])
    pub += [
        "/*",
        " * Public packet types, the API Swift (via Swift Export) and Android use. They are plain data",
        " * holders, not @Serializable: a public @Serializable class drags kotlinx-serialization-core",
        " * into Swift Export, which trips a Swift Export Alpha bug. The CBOR codec [FrontendPackets]",
        f" * below works on the `internal` *Wire twins in {KOTLIN_WIRE_FILE} instead.",
        " */",
        "",
    ]
    wire = kt_header(km, list(km.get("imports", [])) + [
        "kotlinx.serialization.SerialName",
        "kotlinx.serialization.Serializable",
    ])
    wire += [
        "/*",
        f" * `internal` @Serializable twins of the public types in {KOTLIN_PUBLIC_FILE}, plus the",
        " * conversions to/from them. Swift Export only bridges `public` declarations, so keeping",
        " * these `internal` keeps kotlinx-serialization out of its view.",
        " *",
        " * Every packet repeats the BasePacket fields, since NLOHMANN_DEFINE_DERIVED_TYPE_INTRUSIVE",
        " * flattens them into the same CBOR map. No wire class has default values: Cbor would skip",
        " * encoding a field equal to its default, which the C++ side (every key required) rejects.",
        " */",
        "",
        "private fun packetTypeOf(wireValue: Int) =",
        '    requireNotNull(PacketType.fromWireValue(wireValue)) { "unknown packet type $wireValue" }',
        "",
        "private fun Int.requireType(expected: PacketType) =",
        '    require(this == expected.wireValue) { "expected packet type ${expected.wireValue}, got $this" }',
        "",
    ]

    if km.get("prelude"):
        pub += km["prelude"] + [""]

    # constants
    pub.append("object FlightComConstants {")
    for name, c in s.constants.items():
        pub += kt_doc(c.get("description"), "    ")
        f = Field(name, {"type": c["type"]}, s.defs)
        pub.append(f"    const val {name}: {kt_scalar(s, f, False)} = {kt_literal(s, f, c['value'])}")
    pub += ["}", ""]

    # PacketType
    pub.append("/** Mirrors `PacketType`; on the wire it's the plain `uint8_t` [wireValue]. */")
    pub.append("enum class PacketType(val wireValue: Int) {")
    group = None
    entries = list(s.packet_types.items())
    for i, (name, e) in enumerate(entries):
        if e.get("group") and e["group"] != group:
            group = e["group"]
            pub.append(f"    // {group}")
        pub += kt_doc(e.get("description"), "    ")
        pub.append(f"    {name}(0x{e['value']:02X}){';' if i == len(entries) - 1 else ','}")
    pub += [
        "",
        "    companion object {",
        "        fun fromWireValue(value: Int): PacketType? = entries.firstOrNull { it.wireValue == value }",
        "    }",
        "}",
        "",
    ]

    # enums
    for name, d in s.enums.items():
        m = d.get("metadata", {})
        wires = m.get("kotlinExtraValues", []) + d["enum"]
        descs = m.get("descriptions", {})
        pname, wname = kt_name(s, name), kt_wire_name(name)
        pub += kt_doc(m.get("description") or f"Mirrors `{name}`; wire values are the NLOHMANN_JSON_SERIALIZE_ENUM strings.")
        pub.append(f"enum class {pname} {{")
        body = kt_body(m)
        for i, w in enumerate(wires):
            pub += kt_doc(descs.get(w), "    ")
            # members after the entries need the entry list closed with `;`
            pub.append(f"    {upper(w)}{';' if body and i == len(wires) - 1 else ','}")
        if body:
            pub += [""] + body
        pub += ["}", ""]

        wire += ["@Serializable", f"internal enum class {wname} {{"]
        wire += [f'    @SerialName("{w}") {upper(w)},' for w in wires]
        wire += ["}", ""]
        wire.append(f"internal fun {pname}.toWire() = when (this) {{")
        wire += [f"    {pname}.{upper(w)} -> {wname}.{upper(w)}" for w in wires]
        wire += ["}", ""]
        wire.append(f"internal fun {wname}.toPublic() = when (this) {{")
        wire += [f"    {wname}.{upper(w)} -> {pname}.{upper(w)}" for w in wires]
        wire += ["}", ""]

    # shared structs
    for name in s.struct_order():
        d, fields = s.structs[name]
        m = d.get("metadata", {})
        pname, wname = kt_name(s, name), kt_wire_name(name)
        if m.get("kotlinExternal") and m.get("kotlinBody"):
            raise SystemExit(f"error: {name}: kotlinBody needs a generated class, not kotlinExternal "
                             f"(add the members to {m['kotlinExternal']} directly)")
        if not m.get("kotlinExternal"):
            pub += kt_doc(m.get("description") or f"Mirrors `{name}`.")
            pub.append(f"data class {pname}(")
            for f in fields:
                pub += kt_param(s, f)
            body = kt_body(m)
            pub += [") {"] + body + ["}", ""] if body else [")", ""]
        wire += kt_wire_class(s, name, fields)
        wire.append("")
        args = ", ".join(f"{f.name} = {kt_convert(s, f, f.name, True)}" for f in fields)
        wire.append(f"internal fun {pname}.toWire() = {wname}({args})")
        wire.append("")
        args = ", ".join(f"{f.name} = {kt_convert(s, f, f.name, False)}" for f in fields)
        if m.get("kotlinRejectNaN"):
            floats = [f.name for f in fields if kt_scalar(s, f, True) in ("Float", "Double") and not f.elements and not f.nullable]
            cond = " && ".join(f"!{n}.isNaN()" for n in floats)
            wire += [
                "/** Throws on a NaN component, so the enclosing packet decodes to `null` as a whole. */",
                f"internal fun {wname}.toPublic(): {pname} {{",
                f'    require({cond}) {{ "{name} has NaN component: $this" }}',
                f"    return {pname}({args})",
                "}",
            ]
        else:
            wire.append(f"internal fun {wname}.toPublic() = {pname}({args})")
        wire.append("")

    # packet base
    pub += kt_doc("Common supertype of all packets: the fields every packet inherits from `BasePacket`.")
    pub.append("sealed interface FrontendPacket {")
    for f in base_fields:
        pub.append(f"    val {f.name}: {kt_type(s, f, wire=False)}")
    pub += [
        "",
        f"    /** Alias for [{did.name}]: the device id of the packet's sender. */",
        f"    val sourceId: {kt_type(s, did, False)} get() = {did.name}",
        "}",
        "",
        f"/** Current time as `time_t`-compatible epoch seconds, the default [FrontendPacket.{ts.name}]. */",
        "fun currentTimestamp(): Long = Clock.System.now().epochSeconds",
        "",
    ]
    pub += kt_doc(base_def.get("metadata", {}).get("description"))
    pub += [
        f"data class {base_name}(",
        f"    override val {ty.name}: PacketType,",
        f"    override val {did.name}: {kt_type(s, did, False)},",
        f"    override val {ts.name}: {kt_type(s, ts, False)} = currentTimestamp(),",
    ]
    body = kt_body(base_def.get("metadata", {}))
    pub += [") : FrontendPacket {"] + body + ["}", ""] if body else [") : FrontendPacket", ""]
    wire += kt_wire_class(s, base_name, base_fields)
    wire += [
        "",
        f"internal fun {base_name}.toWire() = {kt_wire_name(base_name)}({ts.name}, {ty.name}.wireValue, {did.name})",
        f"internal fun {kt_wire_name(base_name)}.toPublic() = {base_name}({ty.name} = packetTypeOf({ty.name}), {did.name} = {did.name}, {ts.name} = {ts.name})",
        "",
    ]

    # packets
    for name, (d, fields) in s.packets.items():
        m = d.get("metadata", {})
        own = s.own_fields(fields)
        pname, wname = kt_name(s, name), kt_wire_name(name)
        ptype = s.packet_type_of(name)
        pub += kt_doc(m.get("description") or f"Mirrors `{name}` ({ptype}).")
        pub.append(f"data class {pname}(")
        pub.append(f"    override val {did.name}: {kt_type(s, did, False)},")
        for f in own:
            pub += kt_param(s, f)
        pub.append(f"    override val {ts.name}: {kt_type(s, ts, False)} = currentTimestamp(),")
        pub.append(") : FrontendPacket {")
        pub.append(f"    override val {ty.name} get() = PacketType.{ptype}")
        for alias, target in m.get("kotlinAliases", {}).items():
            # target is a field path, e.g. "metadata.hash" for a field of a nested struct
            candidates, target_field = own, None
            for i, part in enumerate(target.split(".")):
                target_field = next((f for f in candidates if f.name == part), None)
                if target_field is None or (i < target.count(".") and (target_field.elements or not target_field.ref)):
                    raise SystemExit(f"error: {name}: kotlinAliases.{alias}: unknown field path {target!r}")
                if target_field.ref:
                    candidates = [Field(n, p, s.defs) for n, p in s.defs[target_field.ref].get("properties", {}).items()]
            pub.append(f"    val {alias}: {kt_type(s, target_field, False)} get() = {target}")
        if m.get("kotlinBody"):
            pub += [""] + kt_body(m)
        pub += ["}", ""]

        wire += kt_wire_class(s, name, fields)
        wire.append("")
        wire.append(f"internal fun {pname}.toWire() = {wname}(")
        wire.append(f"    {ts.name} = {ts.name},")
        wire.append(f"    {ty.name} = {ty.name}.wireValue,")
        wire.append(f"    {did.name} = {did.name},")
        wire += [f"    {f.name} = {kt_convert(s, f, f.name, True)}," for f in own]
        wire += [")", ""]
        wire.append(f"internal fun {wname}.toPublic(): {pname} {{")
        wire.append(f"    {ty.name}.requireType(PacketType.{ptype})")
        wire.append(f"    return {pname}(")
        wire.append(f"        {ts.name} = {ts.name},")
        wire.append(f"        {did.name} = {did.name},")
        wire += [f"        {f.name} = {kt_convert(s, f, f.name, False)}," for f in own]
        wire += ["    )", "}", ""]

    # codec (public API, but implemented on the internal wire types)
    def decoder(name):
        return s.defs[name].get("metadata", {}).get("kotlinDecoder") or f"decode{name}"

    pub += [
        "/**",
        " * CBOR codec for the packets above. Bytes cross the Kotlin/Swift boundary as hex strings,",
        " * since Swift Export (Alpha) can't construct a Kotlin `ByteArray` from Swift.",
        " */",
        "@OptIn(ExperimentalSerializationApi::class, ExperimentalStdlibApi::class)",
        "object FrontendPackets {",
        "    private val cbor = Cbor {",
        "        ignoreUnknownKeys = true",
        "        encodeDefaults = true",
        "    }",
        "",
        "    /** Decodes any packet, dispatching on its wire `type`; `null` if malformed or of unknown type. */",
        "    fun decode(hex: String): FrontendPacket? {",
        "        val base = decodeBase(hex) ?: return null",
        f"        return when (base.{ty.name}) {{",
    ]
    for ptname, e in s.packet_types.items():
        target = f"{decoder(e['packet'])}(hex)" if e.get("packet") else "base"
        pub.append(f"            PacketType.{ptname} -> {target}")
    pub += [
        "        }",
        "    }",
        "",
        f"    fun decodeBase(hex: String): {base_name}? =",
        f"        runCatching {{ cbor.decodeFromByteArray<{kt_wire_name(base_name)}>(hex.hexToByteArray()).toPublic() }}.getOrNull()",
    ]
    for name in s.packets:
        pub += [
            "",
            f"    fun {decoder(name)}(hex: String): {kt_name(s, name)}? =",
            f"        runCatching {{ cbor.decodeFromByteArray<{kt_wire_name(name)}>(hex.hexToByteArray()).toPublic() }}.getOrNull()",
        ]
    pub += [
        "",
        "    /** Encodes any [FrontendPacket] to its CBOR wire form, hex-encoded. */",
        "    fun encode(packet: FrontendPacket): String = when (packet) {",
        f"        is {base_name} -> cbor.encodeToByteArray(packet.toWire())",
    ]
    pub += [f"        is {kt_name(s, name)} -> cbor.encodeToByteArray(packet.toWire())" for name in s.packets]
    pub += ["    }.toHexString()", "}", ""]
    return {KOTLIN_PUBLIC_FILE: "\n".join(pub), KOTLIN_WIRE_FILE: "\n".join(wire)}


# --------------------------------------------------------------------------------------

# --------------------------------------------------------------------------------------
# PlantUML class diagram
# --------------------------------------------------------------------------------------

def puml_type(f: Field) -> str:
    t = "PacketType" if f.is_packet_type else (f.ref or f.alias or f.prim)
    for wrapper in reversed(f.wrappers):
        t = f"{t}[]" if wrapper == "elements" else f"Map<string, {t}>"
    return f"{t}?" if f.nullable else t


def gen_puml(s: Schema, simple: bool = False) -> str:
    """Class diagram: BasePacket and every packet (stereotype = PacketType wire value),
    the shared structs and enums they use, with composition arrows for struct fields.
    simple: only BasePacket with its fields, the packet names and the PacketType enum."""
    base_name, base_def, base_fields = s.base
    title = "flight_com_packets_simple" if simple else "flight_com_packets"
    out = [f"@startuml {title}", "' " + GENERATED_NOTICE.replace("\n", "\n' "), "",
           "hide empty members", "hide circle", "skinparam classAttributeIconSize 0",
           "skinparam packageStyle rectangle", "left to right direction",
           "skinparam nodesep 20", "skinparam ranksep 70", ""]

    def attrs(fields):
        return [f"  {f.name} : {puml_type(f)}" for f in fields]

    def relations(owner, fields):
        rel = []
        for f in fields:
            if f.ref in s.structs:
                many = "*" if f.wrappers else ("0..1" if f.nullable else "1")
                rel.append(f'{owner} *-- "{many}" {f.ref} : {f.name}')
        return rel

    # Packets
    out.append('package "Packets (CBOR maps, plane <-> base station <-> app)" {')
    out.append(f"  abstract class {base_name} <<header>> {{")
    out += ["  " + a for a in attrs(base_fields)]
    out.append("  }")
    for name, (d, fields) in s.packets.items():
        pt = s.packet_types[s.packet_type_of(name)]
        out.append(f'  class {name} <<{s.packet_type_of(name)} 0x{pt["value"]:02X}>> {{')
        if not simple:
            out += ["  " + a for a in attrs(s.own_fields(fields))]
        out.append("  }")
        out.append(f"  {base_name} <|-- {name}")
    out.append("}")
    bare = [n for n, e in s.packet_types.items() if not e.get("packet")]
    if bare and not simple:
        out.append(f"note bottom of {base_name}")
        out.append("  Sent without payload for:")
        out += [f"  {n} (0x{s.packet_types[n]['value']:02X})" for n in bare]
        out.append("end note")
    out.append("")

    # PacketType enum
    out.append('package "Enums" {')
    out.append("  enum PacketType {")
    group = None
    for n, e in s.packet_types.items():
        if e.get("group") and e["group"] != group:
            group = e["group"]
            out.append(f"  -- {group} --")
        out.append(f"  {n} = 0x{e['value']:02X}")
    out.append("  }")
    for name, d in ({} if simple else s.enums).items():
        values = d.get("metadata", {}).get("values", {})
        out.append(f"  enum {name} {{")
        for v in d["enum"]:
            out.append(f"  {upper(v)} = {values[v]}" if v in values else f"  {upper(v)}")
        out.append("  }")
    out.append("}")
    # simple: written right-to-left so the layout puts the enum left of the packets
    out.append(f"PacketType <.. {base_name} : type" if simple else f"{base_name} ..> PacketType : type")
    out.append("")
    if simple:
        out.append("@enduml")
        return "\n".join(out) + "\n"

    # Shared structs
    out.append('package "Payload types" {')
    for name in s.struct_order():
        out.append(f"  class {name} {{")
        out += ["  " + a for a in attrs(s.structs[name][1])]
        out.append("  }")
    out.append("}")
    out.append("")

    for name, (d, fields) in s.packets.items():
        out += relations(name, s.own_fields(fields))
    for name in s.struct_order():
        out += relations(name, s.structs[name][1])
    out.append("")

    out.append("@enduml")
    return "\n".join(out) + "\n"


def emit(path: Path, content: str, check: bool) -> bool:
    if check:
        if not path.exists() or path.read_text(encoding="utf-8") != content:
            print(f"out of date: {path}", file=sys.stderr)
            return False
        return True
    path.parent.mkdir(parents=True, exist_ok=True)
    if not path.exists() or path.read_text(encoding="utf-8") != content:
        path.write_text(content, encoding="utf-8")  # keep mtime stable when unchanged
    return True


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--schema", type=Path, default=DEFAULT_SCHEMA)
    ap.add_argument("--out-cpp", type=Path, metavar="DIR",
                    help=f"directory to write {CPP_TYPES_FILE} and {CPP_PACKETS_FILE} into")
    ap.add_argument("--out-jtd", type=Path, metavar="FILE",
                    help="write the schema flattened to plain RFC 8927 JTD (inherited properties expanded)")
    ap.add_argument("--out-kotlin", type=Path, metavar="DIR",
                    help=f"directory to write {KOTLIN_PUBLIC_FILE} and {KOTLIN_WIRE_FILE} into")
    ap.add_argument("--out-puml", type=Path, metavar="FILE",
                    help="write a PlantUML class diagram of the packets")
    ap.add_argument("--out-puml-simple", type=Path, metavar="FILE",
                    help="write a simplified PlantUML class diagram: BasePacket, packet names, PacketType")
    ap.add_argument("--check", action="store_true", help="only verify the outputs are up to date")
    args = ap.parse_args()
    if not (args.out_cpp or args.out_kotlin or args.out_jtd or args.out_puml or args.out_puml_simple):
        ap.error("nothing to do, pass --out-cpp, --out-kotlin, --out-jtd, --out-puml and/or --out-puml-simple")

    raw = json.loads(args.schema.read_text(encoding="utf-8"))
    schema = Schema(raw)
    ok = True
    if args.out_cpp:
        for file_name, content in gen_cpp(schema).items():
            ok &= emit(args.out_cpp / file_name, content, args.check)
    if args.out_jtd:
        ok &= emit(args.out_jtd, json.dumps(flatten_jtd(raw), indent=2) + "\n", args.check)
    if args.out_puml:
        ok &= emit(args.out_puml, gen_puml(schema), args.check)
    if args.out_puml_simple:
        ok &= emit(args.out_puml_simple, gen_puml(schema, simple=True), args.check)
    if args.out_kotlin:
        for file_name, content in gen_kotlin(schema).items():
            ok &= emit(args.out_kotlin / file_name, content, args.check)
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
