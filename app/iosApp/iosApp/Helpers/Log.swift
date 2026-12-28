//
//  Log.swift
//  iosApp
//

import Foundation
import os
@preconcurrency import SharedLogic

/// Central place for the app's unified-logging (`os.Logger`) loggers.
///
/// Every logger shares the app's subsystem and has its own category, so the Xcode console
/// (and Console.app) can filter by them:
/// - Xcode console filter field: `category:bluetooth`, `category:packets`, `type:error`, …
/// - Right-click a log line → "Show Similar Items" / "Hide Similar Items".
/// - Console.app: `subsystem:de.universegame.auto_flight.app` + `category:…`.
///
/// Level guide:
/// - `debug`   – high-frequency noise (every received packet, fragments). Not persisted.
/// - `info`    – useful flow events (requests sent, waiters resumed).
/// - `notice`  – important state changes (connect / disconnect, Bluetooth power state).
/// - `warning` / `error` – something went wrong or was dropped.
///
/// Values are interpolated with `privacy: .public` where they are non-sensitive protocol
/// data, so they stay readable in Console.app on a device and aren't shown as `<private>`.
enum Log {
    static let subsystem = Bundle.main.bundleIdentifier ?? "de.universegame.auto_flight.app"

    /// BLE transport: scanning, connection lifecycle, GATT discovery, reads / writes.
    static let bluetooth = Logger(subsystem: subsystem, category: "bluetooth")
    /// Application-level BLE fragmentation / reassembly.
    static let fragments = Logger(subsystem: subsystem, category: "fragments")
    /// Decoded packets received from the base station.
    static let packets = Logger(subsystem: subsystem, category: "packets")
    /// Outgoing requests and request/response bookkeeping (data requests, cache reads, route confirmation).
    static let requests = Logger(subsystem: subsystem, category: "requests")
    /// Applying packets to `AppState`.
    static let state = Logger(subsystem: subsystem, category: "state")
}

extension CharacteristicUUID {
    /// Short, human readable name used as a `[tag]` prefix in log lines, e.g. `[stream]`.
    var logName: String { String(describing: self) }
}

extension wire.PacketType {
    /// Short, human readable name used as a `[tag]` prefix in log lines, e.g. `[SENSOR_UPDATE]`.
    var logName: String { String(describing: self) }
}
