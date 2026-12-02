//
//  BluetoothManager.swift
//  iosApp
//
//  Created by Tom Arlt on 27.08.26.
//

import CoreBluetooth
import Foundation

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
            if oldValue != linkState { onLinkStateChange?(linkState) }
        }
    }

    // MARK: Callbacks (set by the owner)

    /// Called with every complete (reassembled) message received on a characteristic.
    @ObservationIgnored var onMessage: ((CharacteristicUUID, Data) -> Void)?
    /// Called whenever `linkState` changes.
    @ObservationIgnored var onLinkStateChange: ((LinkState) -> Void)?

    // MARK: Private state

    @ObservationIgnored private var centralManager: CBCentralManager?
    @ObservationIgnored private var pendingStartScan = false
    @ObservationIgnored private var staleBaseStationTimer: Timer?

    /// The peripheral we want to be connected to; kept across link loss for auto-reconnect.
    @ObservationIgnored private var targetPeripheral: CBPeripheral?
    @ObservationIgnored private var shouldReconnect = false
    @ObservationIgnored private var connectedPeripheral: CBPeripheral?
    @ObservationIgnored private var discoveredCharacteristics: [CBUUID: CBCharacteristic] = [:]
    /// Per-characteristic fragment reassembly state for notified values.
    @ObservationIgnored private var reassemblyBuffers: [CBUUID: FragmentReassemblyBuffer] = [:]

    /// Everyone waiting for the next complete message on a characteristic.
    @ObservationIgnored private var readWaiters: [CBUUID: [CheckedContinuation<Data?, Never>]] = [:]
    /// Pending write-with-response acks, FIFO — CoreBluetooth acknowledges writes in order.
    @ObservationIgnored private var writeWaiters: [CBUUID: [CheckedContinuation<Void, Error>]] = [:]
    /// Writers waiting for `peripheralIsReady(toSendWriteWithoutResponse:)`.
    @ObservationIgnored private var writeReadyWaiters: [CheckedContinuation<Void, Never>] = []

    // MARK: - Scanning

    func startScan() {
        let cm = ensureCentralManager()
        guard cm.state == .poweredOn else {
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
        stopScan()
        targetPeripheral = peripheral
        shouldReconnect = true
        linkState = .connecting
        ensureCentralManager().connect(peripheral, options: nil)
    }

    func disconnect() {
        shouldReconnect = false
        if let peripheral = connectedPeripheral ?? targetPeripheral {
            centralManager?.cancelPeripheralConnection(peripheral)
        }
        targetPeripheral = nil
        handleLinkLost()
    }

    // MARK: - Characteristic Operations

    /// Requests a fresh value for `char` and returns it once it arrives. Issues a plain
    /// GATT read purely as a "refresh now" signal — on this protocol reads carry no
    /// payload of their own anymore (see BluetoothManager::onSVCGattHandler /
    /// requestOutOfCycleUpdate on the base station) — then waits for the next complete
    /// message delivered on this characteristic. The read's own zero-length ack response
    /// is silently dropped by `FragmentReassemblyBuffer` in `didUpdateValueFor` (too short
    /// to be a real fragment), so this resolves with the notification the read triggered.
    /// Returns nil if not connected or the link drops while waiting.
    func requestRefresh(_ char: CharacteristicUUID) async -> Data? {
        guard let characteristic = discoveredCharacteristics[char.uuid],
              let peripheral = connectedPeripheral else { return nil }
        return await withCheckedContinuation { continuation in
            readWaiters[char.uuid, default: []].append(continuation)
            peripheral.readValue(for: characteristic)
        }
    }

    /// Write data to a characteristic, split into `BLEFragmentFraming`-framed chunks that
    /// fit the negotiated ATT MTU and reassembled server-side by `handleFragmentedWrite`
    /// (base_station/components/frontend_bluetooth/BluetoothManager.cpp) — mirroring the
    /// fragmentation already used for notifications. Uses write-without-response when the
    /// characteristic supports it, otherwise write-with-response.
    func write(_ char: CharacteristicUUID, data: Data) async throws {
        guard let characteristic = discoveredCharacteristics[char.uuid],
              let peripheral = connectedPeripheral else {
            throw BluetoothError.notConnected
        }
        guard data.count <= Int(UInt16.max) else {
            throw BluetoothError.payloadTooLarge
        }
        let type: CBCharacteristicWriteType = characteristic.properties.contains(.writeWithoutResponse) ? .withoutResponse : .withResponse
        let chunkSize = peripheral.maximumWriteValueLength(for: type) - BLEFragmentFraming.headerSize
        guard chunkSize > 0 else { throw BluetoothError.mtuTooSmall }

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
        reassemblyBuffers = [:]

        let reads = readWaiters
        let writes = writeWaiters
        let ready = writeReadyWaiters
        readWaiters = [:]
        writeWaiters = [:]
        writeReadyWaiters = []
        reads.values.joined().forEach { $0.resume(returning: nil) }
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
            self.discoveredBaseStations.append(DiscoveredBaseStation(peripheral: peripheral, buildDate: buildDate))
        }
    }

    nonisolated func centralManager(_ central: CBCentralManager, didConnect peripheral: CBPeripheral) {
        MainActor.assumeIsolated {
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
            self.handleLinkLost()
        }
    }
}

// MARK: - CBPeripheralDelegate

extension BluetoothManager: CBPeripheralDelegate {
    nonisolated func peripheral(_ peripheral: CBPeripheral, didDiscoverServices error: Error?) {
        MainActor.assumeIsolated {
            guard error == nil,
                  let service = peripheral.services?.first(where: { $0.uuid == ServiceUUID }) else { return }
            peripheral.discoverCharacteristics(CharacteristicUUID.allCases.map(\.uuid), for: service)
        }
    }

    /// Records the discovered characteristics, enables notifications on all of them (every
    /// topic is delivered over the fragmented notify path) and marks the link as connected.
    nonisolated func peripheral(
        _ peripheral: CBPeripheral,
        didDiscoverCharacteristicsFor service: CBService,
        error: Error?
    ) {
        MainActor.assumeIsolated {
            guard error == nil else { return }
            for char in service.characteristics ?? [] {
                self.discoveredCharacteristics[char.uuid] = char
                if char.properties.contains(.notify) || char.properties.contains(.indicate), !char.isNotifying {
                    peripheral.setNotifyValue(true, for: char)
                }
            }
            self.linkState = .connected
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
                self.readWaiters.removeValue(forKey: uuid)?.forEach { $0.resume(returning: nil) }
                return
            }

            // Plain GATT reads carry no data of their own on this protocol anymore (see
            // BluetoothManager::onSVCGattHandler on the base station) - every delivery
            // through this method, read response or notification, is a fragment.
            var buffer = self.reassemblyBuffers[uuid] ?? FragmentReassemblyBuffer()
            let complete = buffer.ingest(raw)
            self.reassemblyBuffers[uuid] = buffer
            guard let complete else { return }

            self.readWaiters.removeValue(forKey: uuid)?.forEach { $0.resume(returning: complete) }
            if let char = CharacteristicUUID.allCases.first(where: { $0.uuid == uuid }) {
                self.onMessage?(char, complete)
            }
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
