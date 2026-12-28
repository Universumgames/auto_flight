#!/usr/bin/env python3
"""Generates the BLE wire-contract sources from ble_protocol.json.

The BLE contract is deliberately independent of the packet types: the base station
exposes one bidirectional STREAM characteristic that carries every flight_com packet
(routed by the packet's own `type` field) plus a REFRESH characteristic to ask for
cached packets again. Adding a packet type to packets.jtd.json therefore changes
nothing here, and a base station built before that packet type existed relays it
unchanged between the flight controller and the app.

This is the single source of truth for the characteristic table, the service UUID,
the application-level fragmentation header layout, and the scan-response
manufacturer-data layout shared between the base station (C++/NimBLE) and its
clients (iOS/CoreBluetooth today, Android/KMP once it grows a BLE transport).
Nothing here should be hand-edited in the generated output files - edit
ble_protocol.json and regenerate.

Usage:
    # Regenerate the C++ header (normally done automatically by CMake at build time,
    # see CMakeLists.txt next to this script):
    python3 gen_ble_protocol.py --out-cpp <path>/BLETopics.generated.hpp

    # Regenerate the iOS Swift file (wired into an Xcode Run Script build phase):
    python3 gen_ble_protocol.py --out-swift ../../app/iosApp/iosApp/Models/BluetoothUUIDs.generated.swift

    # Regenerate the Android/KMP Kotlin file (normally done automatically by the
    # :sharedLogic:generateBleProtocol Gradle task into sharedLogic/build/generated/bleProtocol):
    python3 gen_ble_protocol.py --out-kotlin <path>/BleProtocol.generated.kt

    # Check committed output is up to date with the schema (exits 1 on drift):
    python3 gen_ble_protocol.py --check --out-swift <path> --out-kotlin <path>
"""
import argparse
import json
import re
import sys
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
DEFAULT_SCHEMA = SCRIPT_DIR / "ble_protocol.json"

GENERATED_NOTICE = (
    "GENERATED FILE - DO NOT EDIT BY HAND.\n"
    "Source of truth: shared_components/flight_com/ble_protocol.json\n"
    "Regenerate with shared_components/flight_com/gen_ble_protocol.py"
)


def _byte(value, what: str) -> int:
    number = int(value, 0) if isinstance(value, str) else value
    if not 0 <= number <= 0xFF:
        raise SystemExit(f"error: {what} = {value!r} does not fit in one byte")
    return number


def snake_to_camel(name: str) -> str:
    """SENSOR_UPDATE -> sensorUpdate"""
    first, *rest = name.lower().split("_")
    return first + "".join(part.capitalize() for part in rest)


def load_schema(path: Path) -> dict:
    with open(path, "r", encoding="utf-8") as f:
        raw = json.load(f)
    # "//"-prefixed keys are documentation-only comments (JSON has no comment syntax).
    schema = {k: v for k, v in raw.items() if not k.startswith("//")}
    characteristics = []
    for name, entry in schema["characteristics"].items():
        if name.startswith("//"):
            continue
        uuid = entry["uuid"].upper()
        if not re.fullmatch(r"[0-9A-F]{4}", uuid):
            raise SystemExit(f"error: characteristic {name} uuid must be 4 hex digits, got {entry['uuid']!r}")
        characteristics.append({
            "name": name,
            "value": _byte(entry["value"], f"characteristic {name} value"),
            "uuid": uuid,
            "caseName": snake_to_camel(name),
            "doc": entry["description"].splitlines() if entry.get("description") else [],
        })
    if len({c["value"] for c in characteristics}) != len(characteristics):
        raise SystemExit("error: characteristic values must be unique")
    schema["characteristics"] = characteristics
    schema["refreshAllTypes"] = _byte(schema["refreshAllTypes"], "refreshAllTypes")
    return schema


def _doc(entry: dict, indent: str) -> str:
    """Renders doc comment lines as `///` comments (valid in C++, Swift and Kotlin)."""
    return "".join(f"{indent}/// {line}\n" for line in entry["doc"])


def _comment(text: str) -> str:
    """Prefixes every line of `text` with '// ', for embedding doc comments in templates."""
    return "\n".join(f"// {line}" for line in text.split("\n"))


def render_cpp(schema: dict) -> str:
    chars = schema["characteristics"]
    mfg = schema["manufacturerData"]
    company_id_hex = mfg["companyID"].removeprefix("0x").removeprefix("0X")

    notice = _comment(GENERATED_NOTICE)
    enum_entries = "\n".join(f"{_doc(c, '        ')}        {c['name']} = 0x{c['value']:02X}," for c in chars)
    all_entries = "\n".join(f"        {c['name']}," for c in chars)
    uuid_entries = "\n".join(f"        BLE_UUID16_INIT(0x{c['uuid']}), // {c['name']}" for c in chars)

    # Templates below are emitted flush-left (ignoring this function's own indentation) so
    # they read as plain C++/Swift/Kotlin instead of a wall of per-line .append() calls.
    return f"""#pragma once
{notice}
//
// Mirrored on iOS by BluetoothUUIDs.generated.swift and (stub, not yet wired
// up on Android) by sharedLogic's wire/BleProtocol.generated.kt - keep all
// three in sync by editing ble_protocol.json and regenerating, never by hand.
#include <cstddef>
#include <cstdint>
#include <iterator>

#include "host/ble_uuid.h"

namespace BLETopics {{
    /// The base station's GATT characteristics. Independent of the packet types: every
    /// packet travels over STREAM and is routed by its own `type` field.
    enum Characteristic : uint8_t {{
{enum_entries}
    }};

    inline constexpr Characteristic ALL_CHARACTERISTICS[] = {{
{all_entries}
    }};

    inline constexpr size_t ALL_CHARACTERISTICS_SIZE = std::size(ALL_CHARACTERISTICS);

    // UUIDs, in the same order as ALL_CHARACTERISTICS (looked up by position, not by enum value).
    inline constexpr ble_uuid16_t CHARACTERISTIC_UUIDS[ALL_CHARACTERISTICS_SIZE] = {{
{uuid_entries}
    }};

    /// REFRESH payload asking for every cached packet of every source.
    inline constexpr uint8_t REFRESH_ALL_TYPES = 0x{schema['refreshAllTypes']:02X};

    /**
     * Look up the 16-bit UUID registered for a characteristic.
     * @return Pointer to the matching entry in CHARACTERISTIC_UUIDS, or nullptr for an
     *         unknown value.
     */
    inline const ble_uuid16_t* getUUIDForCharacteristic(const Characteristic characteristic) {{
        for (size_t i = 0; i < ALL_CHARACTERISTICS_SIZE; ++i) {{
            if (ALL_CHARACTERISTICS[i] == characteristic) {{
                return &CHARACTERISTIC_UUIDS[i];
            }}
        }}
        return nullptr;
    }}
}}

namespace BLEProtocol {{
    // Default service UUID advertised by this firmware; overridable at build time via
    // `idf.py menuconfig` -> Bluetooth Handler Configuration (CONFIG_BLUETOOTH_SERVICE_UUID).
    // Clients that can't read Kconfig (iOS, and eventually Android) compile this default
    // in directly, so a non-default CONFIG_BLUETOOTH_SERVICE_UUID requires updating
    // ble_protocol.json too.
    inline constexpr uint16_t SERVICE_UUID = 0x{schema['serviceUUID']};

    // Every fragmented notify/write is prefixed with this many bytes: [0:2) totalLength,
    // [2:4) offset, both little-endian uint16. See BluetoothManager::sendFragmented /
    // handleFragmentedWrite.
    inline constexpr uint16_t FRAGMENT_HEADER_SIZE = {schema['fragmentHeaderSize']};

    // Build-version manufacturer data advertised in the scan response: company ID (2
    // bytes LE) + build epoch (N bytes LE). See BluetoothManager::populateBuildVersionMfgData.
    inline constexpr uint16_t MFG_COMPANY_ID = 0x{company_id_hex};
    inline constexpr uint16_t MFG_BUILD_EPOCH_FIELD_SIZE = {mfg['buildEpochFieldSize']};
    inline constexpr uint16_t MFG_DATA_LEN = 2 + MFG_BUILD_EPOCH_FIELD_SIZE;
}}
"""


def render_swift(schema: dict) -> str:
    chars = schema["characteristics"]
    mfg = schema["manufacturerData"]
    company_id_hex = mfg["companyID"].removeprefix("0x").removeprefix("0X")

    notice = _comment(GENERATED_NOTICE)
    uuid_cases = "\n".join(f'{_doc(c, "    ")}    case {c["caseName"]} = "{c["uuid"]}"' for c in chars)

    return f"""//
{notice}
//
// Mirrors BLETopics.generated.hpp (generated into flight_com's build dir).
//

import CoreBluetooth

let ServiceUUID = CBUUID(string: "{schema['serviceUUID']}")

enum BLEProtocolConstants {{
    static let fragmentHeaderSize = {schema['fragmentHeaderSize']}
    static let mfgCompanyID: UInt16 = 0x{company_id_hex}
    /// REFRESH payload asking for every cached packet of every source.
    static let refreshAllTypes: UInt8 = 0x{schema['refreshAllTypes']:02X}
}}

/// The base station's GATT characteristics. Independent of the packet types: every
/// packet travels over `.stream` and is routed by its own `type` field.
enum CharacteristicUUID: String, CaseIterable, Identifiable {{
{uuid_cases}
}}

extension CharacteristicUUID {{
    var uuid: CBUUID {{
        return CBUUID(string: rawValue)
    }}

    var id: CBUUID {{
        uuid
    }}
}}
"""


def render_kotlin(schema: dict) -> str:
    chars = schema["characteristics"]
    mfg = schema["manufacturerData"]
    company_id_hex = mfg["companyID"].removeprefix("0x").removeprefix("0X")

    notice = _comment(GENERATED_NOTICE)
    char_entries = "\n".join(
        f'{_doc(c, "    ")}    {c["name"]}(0x{c["value"]:02X}u, "{c["uuid"]}"),' for c in chars)

    return f"""{notice}
//
// STUB: not referenced by any code yet - the Android app currently talks to the
// base station over a websocket (see KtorFlightRepository.kt), not Bluetooth.
// This exists so the day Android/KMP grows a BLE transport, the wire contract is
// already generated from the same source of truth as the C++ and Swift sides
// instead of being hand-copied a third time. Generated at build time by the
// :sharedLogic:generateBleProtocol Gradle task.
package de.universegame.auto_flight.app.wire

object BleProtocol {{
    const val SERVICE_UUID: String = "{schema['serviceUUID']}"
    const val FRAGMENT_HEADER_SIZE: Int = {schema['fragmentHeaderSize']}
    const val MFG_COMPANY_ID: Int = 0x{company_id_hex}
    const val MFG_BUILD_EPOCH_FIELD_SIZE: Int = {mfg['buildEpochFieldSize']}
    const val MFG_DATA_LEN: Int = 2 + MFG_BUILD_EPOCH_FIELD_SIZE
    /** REFRESH payload asking for every cached packet of every source. */
    const val REFRESH_ALL_TYPES: Int = 0x{schema['refreshAllTypes']:02X}
}}

/** The base station's GATT characteristics; every packet travels over [STREAM]. */
enum class BleCharacteristic(val value: UByte, val characteristicUUID: String) {{
{char_entries}
}}
"""


def write_or_check(content: str, out_path: Path, check: bool) -> bool:
    """Returns True if content is/was up to date (i.e. no error)."""
    if check:
        if not out_path.exists() or out_path.read_text(encoding="utf-8") != content:
            print(f"STALE: {out_path} does not match ble_protocol.json - regenerate it", file=sys.stderr)
            return False
        print(f"OK: {out_path} is up to date")
        return True
    out_path.parent.mkdir(parents=True, exist_ok=True)
    # Keep the mtime stable when unchanged, so including sources don't rebuild.
    if not out_path.exists() or out_path.read_text(encoding="utf-8") != content:
        out_path.write_text(content, encoding="utf-8")
        print(f"Wrote {out_path}")
    return True


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--schema", type=Path, default=DEFAULT_SCHEMA)
    parser.add_argument("--out-cpp", type=Path)
    parser.add_argument("--out-swift", type=Path)
    parser.add_argument("--out-kotlin", type=Path)
    parser.add_argument("--check", action="store_true",
                         help="Verify existing outputs match the schema instead of writing them.")
    args = parser.parse_args()

    if not (args.out_cpp or args.out_swift or args.out_kotlin):
        parser.error("at least one of --out-cpp, --out-swift, --out-kotlin is required")

    schema = load_schema(args.schema)
    ok = True

    if args.out_cpp:
        ok &= write_or_check(render_cpp(schema), args.out_cpp, args.check)
    if args.out_swift:
        ok &= write_or_check(render_swift(schema), args.out_swift, args.check)
    if args.out_kotlin:
        ok &= write_or_check(render_kotlin(schema), args.out_kotlin, args.check)

    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
