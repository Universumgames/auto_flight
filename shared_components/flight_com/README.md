# flight_com

ESP-IDF component that defines the application-level protocol spoken between the plane (`flight_controller`) and the ground `base_station`. It builds on top of [`lora_com`](../lora_com) (which handles the physical radio link, fragmentation, ACKs/retries) and adds a small set of typed, serializable packets plus the logic to build, send and decode them.

Both sides of the link include this same component; which packets a device is allowed to *send* is controlled at compile time by `FLIGHT_DEVICE_TYPE_PLANE` / `FLIGHT_DEVICE_TYPE_BASE_STATION`, but either side can *decode* any packet type.

## What it does

- Defines a fixed set of packet structs, each carrying a `timestamp`, a `PacketType` tag and the sender's device `id` plus its own payload. They are generated from [`packets.jtd.json`](packets.jtd.json), see [Packet schema & code generation](#packet-schema--code-generation).
- Serializes packets to a flat `uint8_t` buffer (`serialize()`) and hands them to `LoRa_Communication.sendData()`.
- Decodes a raw buffer or `LoRaPacket` back into the right packet struct (`Flight_Communication::decodePacket()`), based on the `PacketType` in the header, with size validation per type.
- Provides `Flight_Communication::send*()` helpers that pull live data from other components (`GPS_Reader`, `Barometer`, `FlightStorage`, `MotorComMaster`) and send the corresponding packet.
- Gates plane-only senders (`sendPlannedRoute`, `sendRouteHistory`, `sendComponentStatus`) and base-station-only senders (`requestRouteHistory`, `sendPlannedArea`) behind `#ifdef FLIGHT_DEVICE_TYPE_PLANE` / `FLIGHT_DEVICE_TYPE_BASE_STATION`.

## Packets

Every packet extends `BasePacket`: a `time_t timestamp`, a `PacketType type` byte and the sender's `uint32_t id`. On the wire each packet is one flat CBOR map (`nlohmann::json::to_cbor`) holding the base fields and its own, keyed by field name.

| Packet | Type | Sent by | Direction | Payload |
|---|---|---|---|---|
| `BasePacket` (as `ROUTE_HISTORY_REQUEST`) | `0x33` | base station | base → plane | header only — asks the plane to send its full route history |
| `SensorUpdate` | `0x10` | both | plane ↔ base | `pressure` (hPa, from `Barometer`), `heading` (degrees `[0, 360)`, rounded, from `Magnetometer`, plane only) |
| `PositionUpdate` | `0x11` | both | plane ↔ base | current `Coordinate` (from `GPS_Reader`) |
| `ComponentStatus` | `0x12` | plane | plane → base | `ConnectionState` of `gps`, `barometer`, `motorControl`, `magnetometer`, `accelerometer` |
| `PlannedRoutePacket` | `0x30` | plane | plane → base | `route`: ordered list of `Waypoint`s (`Coordinate` + `WaypointType`) the plane computed to cover the planned area |
| `PlannedAreaPacket` | `0x31` | base station | base → plane | `shape`: list of `Coordinate` describing the area the plane should cover, `noFlyZones`, `settings` |
| `FlightHistoryPacket` | `0x32` | plane | plane → base | `history`: list of `Coordinate` the plane has actually flown since takeoff |

`SensorUpdate`, `PositionUpdate` and `ComponentStatus` are fixed-size and sent periodically by both sides (see `sendUpdateTask()` in the respective controllers). The route/area/history packets are variable-length and event-driven — e.g. `PlannedAreaPacket` is sent whenever the operator edits the area in the base station's web UI, and `PlannedRoutePacket`/`FlightHistoryPacket` are sent by the plane in response.

## Packet schema & code generation

[`packets.jtd.json`](packets.jtd.json) is the single source of truth for every packet, the shared types they use (`Coordinate`, `RouteSettings`, `ConnectionState`, `FlightState`, `RouteAlgorithm`), the `PacketType` values and the protocol constants. It is an [RFC 8927 JSON Type Definition](https://jsontypedef.com/) with one extension: a definition with `metadata.extends` inherits that definition's properties, so packets only list their own fields. Code generation hints (C++/Kotlin types, defaults, doc comments, ...) live in `metadata`; [`gen_packets.py`](gen_packets.py) documents every key.

Besides packets, a definition with `properties` and no `extends` is a plain struct without a `PacketType` (e.g. `Coordinate`, `RouteSettings`). Nested data doesn't need a top-level definition per level: a property can hold an inline object (`{"properties": {...}}`), which becomes a struct named `<Parent><Field>` (or its `metadata.name`). `elements` (`std::vector`/`List`) and `values` (`std::map<std::string, T>`/`Map<String, T>`) can be nested, and `nullable` properties become `std::optional`/`T?` (null or missing on the wire = empty). `CNNClassifierMetadata` uses all of these to mirror the model json of `embedded_vision_training`.

Generated C++ fields are public by default. `"cppPrivate": true` in a definition's `metadata` makes all of its own properties private and adds a read-only `get<Field>()` for each (e.g. `PlannedRoutePacket::getRoute()`); they can then only be set through the constructor or by decoding. The same key on a single property overrides the definition. Kotlin is unaffected, its properties are always `val`.

`gen_packets.py` generates:

| Output | Used by | Generated by |
|---|---|---|
| `FlightTypes.generated.hpp` — constants, `PacketType`, shared enums/structs | everything including `types.hpp` | CMake, at configure time, into this component's binary dir |
| `FlightPackets.generated.hpp` — `BasePacket` and every packet | everything including `Packets.hpp` | CMake, same |
| `FrontendPackets.generated.kt` — public packet types + `FrontendPackets` CBOR codec (the API Swift and Android use) | `app/sharedLogic` | Gradle task `:sharedLogic:generatePackets` |
| `FrontendPacketsWire.generated.kt` — `internal` `@Serializable` wire twins | `app/sharedLogic` | same |

Editing the schema re-runs CMake / the Gradle task automatically. To add a packet: add a definition with `"metadata": { "extends": "BasePacket" }` and an entry in `metadata.packetTypes` naming it, then handle it in `PacketCodec.cpp`.

A packet type that only the flight controller and the app use needs **no base station rebuild**: the base station only reads the `BasePacket` header (`timestamp`, `type`, `id`), caches each packet per source and type, and relays it as opaque bytes between LoRa and one BLE stream characteristic ([`ble_protocol.json`](ble_protocol.json), independent of the packet types). Rebuild the base station only when `BasePacket` itself changes, or a packet the base station builds or reads (`SensorUpdate`, `PositionUpdate`, `ComponentStatus`, `PlannedAreaPacket`, `ROUTE_HISTORY_REQUEST`).

```sh
python3 gen_packets.py --out-cpp <dir> --out-kotlin <dir>   # by hand, e.g. to inspect the output
python3 gen_packets.py --out-jtd packets.flat.jtd.json       # plain JTD (inheritance expanded) for standard validators
python3 gen_packets.py --out-puml packets.puml                # PlantUML class diagram of all packets (render: plantuml packets.puml)
python3 gen_packets.py --out-puml-simple packets_simple.puml  # simplified: BasePacket, packet names, PacketType only
```

## Usage

Sending:

```cpp
#include "Flight_Communication.hpp"

Flight_Communication::sendPosition();      // reads GPS_Reader, sends PositionUpdate
Flight_Communication::sendSensorUpdate();  // reads Barometer, sends SensorUpdate

#ifdef FLIGHT_DEVICE_TYPE_BASE_STATION
Flight_Communication::sendPlannedArea(planeId, plannedArea); // PlannedAreaPacket
#endif
```

Receiving — register a callback with `LoRa_Communication` and decode incoming payloads:

```cpp
LoRa_Communication.registerReceivePacketCallback([](const LoRaPacket& packet) {
    auto decoded = Flight_Communication::decodePacket(packet);
    if (!decoded) return; // too short / unknown type / malformed — already logged

    switch (decoded->type) {
    case PacketType::POSITION: {
        auto* pos = reinterpret_cast<PositionUpdate*>(decoded.get());
        FlightStorage.updatePlanePosition(pos->position, pos->timestamp);
        break;
    }
    // ... one case per PacketType you care about
    }
});
```

`decodePacket()` returns a `std::unique_ptr<BasePacket>` (or `nullptr` for an invalid/too-short/unknown packet). The concrete type is known from `decoded->type`, so callers `reinterpret_cast` it to the matching struct (`SensorUpdate`, `PositionUpdate`, `ComponentStatus`, `PlannedRoutePacket`, `PlannedAreaPacket`, `FlightHistoryPacket`) before reading its extra fields. This is how both `FlightController.cpp` and `BaseController.cpp` consume decoded packets — the switch feeds each field straight into `FlightStorage` (e.g. `updatePlanePosition`, `updatePlannedArea`, `updatePlaneBarometerConnectionState`), which is the shared state that drives route planning, the web UI and connection-status display on both ends.

## Dependencies

- [`lora_com`](../lora_com) — the actual radio transport (`LoRa_Communication`, `LoRaPacket`).
- [`flight_data`](../flight_data) — `Coordinate`/`ConnectionState` types and `FlightStorage` (consumed by callers of `decodePacket`, not by this component directly).
- `gps`, `barometer` — read by the `send*()` helpers to fill packet payloads.
- `motor_com_master` (plane build only) — optional dependency, included when `FLIGHT_DEVICE_TYPE_PLANE` is set.
- `nlohmann-json` — private dependency (see [CMakeLists.txt](CMakeLists.txt)).
- ESP-IDF: `driver`, `freertos`, `esp_timer`.

## Files

| File | Contents |
|---|---|
| [Flight_Communication.hpp](Flight_Communication.hpp) / [.cpp](Flight_Communication.cpp) | Public API: `begin()`, `send*()` helpers, `decodePacket()`. |
| [Packets.hpp](Packets.hpp) | Umbrella header for all packets (includes the generated `FlightPackets.generated.hpp`). |
| [types.hpp](types.hpp) | Shared types (includes the generated `FlightTypes.generated.hpp`) plus `COORDINATE_INIT_INVALID()`. |
| [packets.jtd.json](packets.jtd.json) | Packet schema, source of truth for C++ and Kotlin. |
| [gen_packets.py](gen_packets.py) | Code generator for the schema. |
| [ble_protocol.json](ble_protocol.json) / [gen_ble_protocol.py](gen_ble_protocol.py) | BLE wire contract: one STREAM characteristic for every packet type plus a REFRESH trigger. |
