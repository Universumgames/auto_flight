//
//  BluetoothManager.swift
//  iosApp
//
//  Created by Tom Arlt on 27.08.26.
//

import CoreBluetooth
import Foundation
@preconcurrency import SharedLogic

enum BluetoothError: Error {
    case notConnected
    case characteristicNotFound
    case payloadTooLarge
    case mtuTooSmall
}

/// How long a base station can go without a fresh `didDiscover` callback before it's
/// dropped from `discoveredBaseStations` — a peripheral that's powered off or out of
/// range simply stops advertising, CoreBluetooth never tells us it's gone.
private let baseStationStaleTimeout: TimeInterval = 5

/// BLE transport to the base station: scanning, connecting, GATT discovery and the
/// application-level fragmentation (`BLEFragmentFraming` / `FragmentReassemblyBuffer`).
/// Knows nothing about `wire` packets or `AppState` — complete, reassembled messages are
/// handed to `onMessage`, link changes to `onLinkStateChange`. Owned by `ConnectionManager`.
///
/// The central manager's delegate queue is `.main`, so every delegate callback runs on the
/// main thread and is handled synchronously via `MainActor.assumeIsolated`, which keeps
/// fragments and write acks in arrival order.
@MainActor
@Observable
final class BluetoothManager: NSObject {
    enum LinkState {
        case disconnected
        case connecting
        case connected
    }

    // MARK: Observable state

    private(set) var bluetoothState: CBManagerState = .unknown
    private(set) var discoveredBaseStations: [DiscoveredBaseStation] = []
    private(set) var isScanning = false
    private(set) var linkState: LinkState = .disconnected {
        didSet {
            guard oldValue != linkState else { return }
            Log.bluetooth.notice("Link state: \(String(describing: oldValue), privacy: .public) → \(String(describing: self.linkState), privacy: .public)")
            onLinkStateChange?(linkState)
        }
    }

    // MARK: Callbacks (set by the owner)

    /// Called with every complete (reassembled) packet received on the stream characteristic,
    /// whatever its type — routing by the packet's `type` field is the owner's job.
    @ObservationIgnored var onMessage: ((Data) -> Void)?
    /// Called whenever `linkState` changes.
    @ObservationIgnored var onLinkStateChange: ((LinkState) -> Void)?
    /// Called with every packet sent (also the one-byte refresh requests) and every complete
    /// packet received, for `PacketRecorder`.
    @ObservationIgnored var onPacket: ((PacketRecorder.Direction, Data) -> Void)?

    // MARK: Private state

    @ObservationIgnored private var centralManager: CBCentralManager?
    @ObservationIgnored private var pendingStartScan = false
    @ObservationIgnored private var staleBaseStationTimer: Timer?

    /// The peripheral we want to be connected to; kept across link loss for auto-reconnect.
    @ObservationIgnored private var targetPeripheral: CBPeripheral?
    @ObservationIgnored private var shouldReconnect = false
    @ObservationIgnored private var connectedPeripheral: CBPeripheral?
    @ObservationIgnored private var discoveredCharacteristics: [CBUUID: CBCharacteristic] = [:]
    /// Fragment reassembly state for packets notified on the stream characteristic. The base
    /// station sends one packet at a time, so fragments of two packets never interleave.
    @ObservationIgnored private var reassemblyBuffer = FragmentReassemblyBuffer()
    /// The last queued stream write, see `write(data:)`.
    @ObservationIgnored private var streamWriteTail: Task<Void, Error>?
    /// Pending write-with-response acks, FIFO — CoreBluetooth acknowledges writes in order.
    @ObservationIgnored private var writeWaiters: [CBUUID: [CheckedContinuation<Void, Error>]] = [:]
    /// Writers waiting for `peripheralIsReady(toSendWriteWithoutResponse:)`.
    @ObservationIgnored private var writeReadyWaiters: [CheckedContinuation<Void, Never>] = []

    // MARK: - Scanning

    func startScan() {
        let cm = ensureCentralManager()
        guard cm.state == .poweredOn else {
            Log.bluetooth.info("Scan requested while Bluetooth is \(cm.state.logName, privacy: .public), deferring until powered on")
            pendingStartScan = true
            return
        }
        beginScan()
    }

    func stopScan() {
        pendingStartScan = false
        isScanning = false
        centralManager?.stopScan()
        staleBaseStationTimer?.invalidate()
        staleBaseStationTimer = nil
    }

    // MARK: - Connection

    func connect(_ peripheral: CBPeripheral) {
        Log.bluetooth.notice("Connecting to \(peripheral.logName, privacy: .public)")
        stopScan()
        targetPeripheral = peripheral
        shouldReconnect = true
        linkState = .connecting
        ensureCentralManager().connect(peripheral, options: nil)
    }

    func disconnect() {
        Log.bluetooth.notice("Disconnect requested by user")
        shouldReconnect = false
        if let peripheral = connectedPeripheral ?? targetPeripheral {
            centralManager?.cancelPeripheralConnection(peripheral)
        }
        targetPeripheral = nil
        handleLinkLost()
    }

    // MARK: - Characteristic Operations

    /// Asks the base station to re-send its cached packets of `rawType` (one per plane) over
    /// the stream, or every cached packet for `BLEProtocolConstants.refreshAllTypes`. Fire and
    /// forget: the packets arrive through `onMessage` like any other. The base station treats
    /// the type as an opaque byte, so this works for packet types it was built without.
    func requestRefresh(rawType: UInt8) async {
        let char = CharacteristicUUID.refresh
        guard let characteristic = discoveredCharacteristics[char.uuid],
              connectedPeripheral != nil else {
            Log.bluetooth.debug("[\(char.logName, privacy: .public)] refresh of type \(rawType) skipped, not connected")
            return
        }
        Log.bluetooth.debug("[\(char.logName, privacy: .public)] requesting refresh of type \(rawType)")
        onPacket?(.sent, Data([rawType]))
        let type: CBCharacteristicWriteType = characteristic.properties.contains(.writeWithoutResponse) ? .withoutResponse : .withResponse
        do {
            // A single unframed byte, see the REFRESH entry of ble_protocol.json.
            try await writeFragment(Data([rawType]), to: characteristic, type: type)
        } catch {
            Log.bluetooth.error("[\(char.logName, privacy: .public)] refresh of type \(rawType) failed: \(error.localizedDescription, privacy: .public)")
        }
    }

    /// Asks the base station to re-send its cached packets of `type`, see `requestRefresh(rawType:)`.
    func requestRefresh(_ type: wire.PacketType) async {
        await requestRefresh(rawType: UInt8(truncatingIfNeeded: type.wireValue))
    }

    /// Writes one serialized packet (of any type) to the stream characteristic.
    ///
    /// Writes are queued: every packet shares the one stream characteristic and the base
    /// station reassembles per characteristic, so the fragments of two concurrent writes
    /// would corrupt each other.
    func write(data: Data) async throws {
        onPacket?(.sent, data)
        let previous = streamWriteTail
        let task = Task {
            _ = await previous?.result
            try await self.writeFramed(.stream, data: data)
        }
        streamWriteTail = task
        try await task.value
    }

    /// Write data to a characteristic, split into `BLEFragmentFraming`-framed chunks that
    /// fit the negotiated ATT MTU and reassembled server-side by `handleFragmentedWrite`
    /// (base_station/components/frontend_bluetooth/BluetoothManager.cpp) — mirroring the
    /// fragmentation already used for notifications. Uses write-without-response when the
    /// characteristic supports it, otherwise write-with-response.
    private func writeFramed(_ char: CharacteristicUUID, data: Data) async throws {
        guard let characteristic = discoveredCharacteristics[char.uuid],
              let peripheral = connectedPeripheral else {
            Log.bluetooth.error("[\(char.logName, privacy: .public)] write failed, not connected")
            throw BluetoothError.notConnected
        }
        guard data.count <= Int(UInt16.max) else {
            Log.bluetooth.error("[\(char.logName, privacy: .public)] write failed, payload too large (\(data.count) bytes)")
            throw BluetoothError.payloadTooLarge
        }
        let type: CBCharacteristicWriteType = characteristic.properties.contains(.writeWithoutResponse) ? .withoutResponse : .withResponse
        let chunkSize = peripheral.maximumWriteValueLength(for: type) - BLEFragmentFraming.headerSize
        guard chunkSize > 0 else {
            Log.bluetooth.error("[\(char.logName, privacy: .public)] write failed, MTU too small")
            throw BluetoothError.mtuTooSmall
        }
        Log.bluetooth.debug("[\(char.logName, privacy: .public)] writing \(data.count) bytes in \((data.count + chunkSize - 1) / max(chunkSize, 1)) fragment(s) (\(type == .withResponse ? "with" : "without", privacy: .public) response)")

        let bytes = [UInt8](data)
        var offset = 0
        repeat {
            let thisChunkLen = min(chunkSize, bytes.count - offset)
            let chunk = Data(bytes[offset..<(offset + thisChunkLen)])
            let frame = BLEFragmentFraming.makeFrame(totalLength: bytes.count, offset: offset, chunk: chunk)
            try await writeFragment(frame, to: characteristic, type: type)
            offset += thisChunkLen
        } while offset < bytes.count
    }

    private func writeFragment(_ frame: Data, to characteristic: CBCharacteristic, type: CBCharacteristicWriteType) async throws {
        guard let peripheral = connectedPeripheral else { throw BluetoothError.notConnected }
        if type == .withoutResponse {
            // Without this, CoreBluetooth silently drops writes once its send buffer is full.
            while !peripheral.canSendWriteWithoutResponse {
                await withCheckedContinuation { writeReadyWaiters.append($0) }
                guard connectedPeripheral === peripheral else { throw BluetoothError.notConnected }
            }
            peripheral.writeValue(frame, for: characteristic, type: .withoutResponse)
            return
        }
        try await withCheckedThrowingContinuation { (cont: CheckedContinuation<Void, Error>) in
            writeWaiters[characteristic.uuid, default: []].append(cont)
            peripheral.writeValue(frame, for: characteristic, type: .withResponse)
        }
    }

    // MARK: - Private

    @discardableResult
    private func ensureCentralManager() -> CBCentralManager {
        if let centralManager { return centralManager }
        let cm = CBCentralManager(
            delegate: self,
            queue: .main,
            options: [CBCentralManagerOptionShowPowerAlertKey: true]
        )
        centralManager = cm
        return cm
    }

    private func beginScan() {
        discoveredBaseStations = []
        isScanning = true
        centralManager?
            .scanForPeripherals(withServices: [ServiceUUID], options: [
                CBCentralManagerScanOptionAllowDuplicatesKey: true,
            ])
        staleBaseStationTimer?.invalidate()
        staleBaseStationTimer = Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { [weak self] _ in
            Task { @MainActor in
                self?.pruneStaleBaseStations()
            }
        }
    }

    /// Drops base stations whose last advertisement is older than `baseStationStaleTimeout`
    /// — our signal that the device is no longer reachable, since CoreBluetooth has no
    /// "peripheral went away" callback while scanning with duplicates allowed.
    private func pruneStaleBaseStations() {
        let cutoff = Date().addingTimeInterval(-baseStationStaleTimeout)
        discoveredBaseStations.removeAll { $0.lastSeen < cutoff }
    }

    /// Resets all per-connection state and resumes every pending waiter so no caller hangs.
    private func handleLinkLost() {
        connectedPeripheral = nil
        discoveredCharacteristics = [:]
        reassemblyBuffer = FragmentReassemblyBuffer()

        let writes = writeWaiters
        let ready = writeReadyWaiters
        writeWaiters = [:]
        writeReadyWaiters = []
        writes.values.joined().forEach { $0.resume(throwing: BluetoothError.notConnected) }
        ready.forEach { $0.resume() }

        linkState = .disconnected
    }

    private func reconnectIfWanted() {
        guard shouldReconnect, let peripheral = targetPeripheral,
              let cm = centralManager, cm.state == .poweredOn else { return }
        // CoreBluetooth retries in the background until cancelPeripheralConnection is called.
        cm.connect(peripheral, options: nil)
    }
}

// MARK: - CBCentralManagerDelegate

extension BluetoothManager: CBCentralManagerDelegate {
    nonisolated func centralManagerDidUpdateState(_ central: CBCentralManager) {
        let newState = central.state
        MainActor.assumeIsolated {
            Log.bluetooth.notice("Bluetooth state: \(newState.logName, privacy: .public)")
            self.bluetoothState = newState
            switch newState {
            case .poweredOn:
                if self.pendingStartScan {
                    self.pendingStartScan = false
                    self.beginScan()
                }
                self.reconnectIfWanted()
            default:
                self.isScanning = false
                self.discoveredBaseStations = []
                self.staleBaseStationTimer?.invalidate()
                self.staleBaseStationTimer = nil
                // Connections are torn down without a didDisconnect callback when the radio goes off.
                if self.connectedPeripheral != nil || self.linkState != .disconnected {
                    self.handleLinkLost()
                }
            }
        }
    }

    /// Adds the peripheral to `discoveredBaseStations` if not already present, or refreshes it
    /// (and fills in its build date if a later packet, e.g. the scan response, carries one we
    /// didn't have yet). With `CBCentralManagerScanOptionAllowDuplicatesKey: true`, the primary
    /// advertisement and scan response typically arrive as separate `didDiscover` calls, so the
    /// manufacturer data (build date) is not guaranteed to be present on the very first call.
    nonisolated func centralManager(
        _ central: CBCentralManager,
        didDiscover peripheral: CBPeripheral,
        advertisementData: [String: Any],
        rssi RSSI: NSNumber
    ) {
        let buildDate = parseBaseStationBuildDate(fromAdvertisementData: advertisementData)
        MainActor.assumeIsolated {
            if let index = self.discoveredBaseStations.firstIndex(where: { $0.peripheral.identifier == peripheral.identifier }) {
                let resolvedBuildDate = self.discoveredBaseStations[index].buildDate ?? buildDate
                self.discoveredBaseStations[index] = DiscoveredBaseStation(peripheral: peripheral, buildDate: resolvedBuildDate)
                return
            }
            Log.bluetooth.info("Discovered base station \(peripheral.logName, privacy: .public), RSSI \(RSSI.intValue)")
            self.discoveredBaseStations.append(DiscoveredBaseStation(peripheral: peripheral, buildDate: buildDate))
        }
    }

    nonisolated func centralManager(_ central: CBCentralManager, didConnect peripheral: CBPeripheral) {
        MainActor.assumeIsolated {
            Log.bluetooth.info("Connected to \(peripheral.logName, privacy: .public), discovering services")
            self.connectedPeripheral = peripheral
            peripheral.delegate = self
            peripheral.discoverServices([ServiceUUID])
        }
    }

    nonisolated func centralManager(
        _ central: CBCentralManager,
        didDisconnectPeripheral peripheral: CBPeripheral,
        error: Error?
    ) {
        MainActor.assumeIsolated {
            if let error {
                Log.bluetooth.warning("Disconnected from \(peripheral.logName, privacy: .public): \(error.localizedDescription, privacy: .public)")
            } else {
                Log.bluetooth.notice("Disconnected from \(peripheral.logName, privacy: .public)")
            }
            self.handleLinkLost()
            self.reconnectIfWanted()
        }
    }

    nonisolated func centralManager(
        _ central: CBCentralManager,
        didFailToConnect peripheral: CBPeripheral,
        error: Error?
    ) {
        MainActor.assumeIsolated {
            Log.bluetooth.error("Failed to connect to \(peripheral.logName, privacy: .public): \(error?.localizedDescription ?? "unknown error", privacy: .public)")
            self.handleLinkLost()
        }
    }
}

// MARK: - CBPeripheralDelegate

extension BluetoothManager: CBPeripheralDelegate {
    nonisolated func peripheral(_ peripheral: CBPeripheral, didDiscoverServices error: Error?) {
        MainActor.assumeIsolated {
            if let error {
                Log.bluetooth.error("Service discovery failed: \(error.localizedDescription, privacy: .public)")
                return
            }
            guard let service = peripheral.services?.first(where: { $0.uuid == ServiceUUID }) else {
                Log.bluetooth.error("Base station service \(ServiceUUID.uuidString, privacy: .public) not found on \(peripheral.logName, privacy: .public)")
                return
            }
            peripheral.discoverCharacteristics(CharacteristicUUID.allCases.map(\.uuid), for: service)
        }
    }

    /// Records the discovered characteristics and enables notifications on the stream. The
    /// link only counts as connected once that is confirmed (see `didUpdateNotificationStateFor`),
    /// so the refresh sent on connect can't be answered before we listen.
    nonisolated func peripheral(
        _ peripheral: CBPeripheral,
        didDiscoverCharacteristicsFor service: CBService,
        error: Error?
    ) {
        MainActor.assumeIsolated {
            if let error {
                Log.bluetooth.error("Characteristic discovery failed: \(error.localizedDescription, privacy: .public)")
                return
            }
            let found = service.characteristics ?? []
            Log.bluetooth.info("Discovered \(found.count)/\(CharacteristicUUID.allCases.count) characteristics")
            for char in found {
                self.discoveredCharacteristics[char.uuid] = char
            }
            guard let stream = self.discoveredCharacteristics[CharacteristicUUID.stream.uuid],
                  self.discoveredCharacteristics[CharacteristicUUID.refresh.uuid] != nil else {
                Log.bluetooth.error("Base station lacks the stream/refresh characteristics, its firmware is likely older than this app")
                return
            }
            if stream.isNotifying {
                self.linkState = .connected
            } else {
                peripheral.setNotifyValue(true, for: stream)
            }
        }
    }

    nonisolated func peripheral(
        _ peripheral: CBPeripheral,
        didUpdateNotificationStateFor characteristic: CBCharacteristic,
        error: Error?
    ) {
        let uuid = characteristic.uuid
        let isNotifying = characteristic.isNotifying
        MainActor.assumeIsolated {
            guard uuid == CharacteristicUUID.stream.uuid else { return }
            if let error {
                Log.bluetooth.error("Enabling stream notifications failed: \(error.localizedDescription, privacy: .public)")
                return
            }
            if isNotifying {
                self.linkState = .connected
            }
        }
    }

    nonisolated func peripheral(
        _ peripheral: CBPeripheral,
        didUpdateValueFor characteristic: CBCharacteristic,
        error: Error?
    ) {
        // Copy the value now: CoreBluetooth overwrites `characteristic.value` with every new
        // notification, so reading it later can pick up a later fragment.
        let uuid = characteristic.uuid
        let value = characteristic.value
        MainActor.assumeIsolated {
            guard error == nil, let raw = value else {
                if let error {
                    Log.bluetooth.error("[\(uuid.uuidString, privacy: .public)] value update failed: \(error.localizedDescription, privacy: .public)")
                }
                return
            }
            // Only the stream notifies; every delivery on it is a fragment of one packet.
            guard uuid == CharacteristicUUID.stream.uuid else { return }
            guard let complete = self.reassemblyBuffer.ingest(raw) else { return }
            self.onPacket?(.received, complete)
            self.onMessage?(complete)
        }
    }

    nonisolated func peripheral(
        _ peripheral: CBPeripheral,
        didWriteValueFor characteristic: CBCharacteristic,
        error: Error?
    ) {
        let uuid = characteristic.uuid
        MainActor.assumeIsolated {
            guard var queue = self.writeWaiters[uuid], !queue.isEmpty else { return }
            let cont = queue.removeFirst()
            self.writeWaiters[uuid] = queue.isEmpty ? nil : queue
            if let error {
                Log.bluetooth.error("[\(uuid.uuidString, privacy: .public)] write not acknowledged: \(error.localizedDescription, privacy: .public)")
                cont.resume(throwing: error)
            } else {
                cont.resume()
            }
        }
    }

    nonisolated func peripheralIsReady(toSendWriteWithoutResponse peripheral: CBPeripheral) {
        MainActor.assumeIsolated {
            let waiters = self.writeReadyWaiters
            self.writeReadyWaiters = []
            waiters.forEach { $0.resume() }
        }
    }
}

// MARK: - Logging helpers

private extension CBPeripheral {
    /// `name (first 8 chars of identifier)`, e.g. `AutoFlight-Base (1A2B3C4D)`.
    var logName: String {
        "\(name ?? "unnamed") (\(identifier.uuidString.prefix(8)))"
    }
}

private extension CBManagerState {
    var logName: String {
        switch self {
        case .unknown: "unknown"
        case .resetting: "resetting"
        case .unsupported: "unsupported"
        case .unauthorized: "unauthorized"
        case .poweredOff: "poweredOff"
        case .poweredOn: "poweredOn"
        @unknown default: "unknown(\(rawValue))"
        }
    }
}
