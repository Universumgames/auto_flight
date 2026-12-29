import CoreBluetooth
import Foundation
@preconcurrency import SharedLogic
import SwiftUI

/// Base-station protocol layer: decodes the packets `BluetoothManager` delivers, applies
/// them to `AppState`, and offers request/response helpers (area submission, route
/// confirmation, cached reads). All BLE transport concerns live in `BluetoothManager`.
@MainActor
@Observable
final class ConnectionManager {
    let state = AppState.shared
    let bluetooth = BluetoothManager()

    internal struct WaitRequestKey: Hashable {
        let type: wire.PacketType
        let sourceId: PlaneID
    }

    /// Callers waiting for the next packet of a type from a specific plane.
    @ObservationIgnored internal var waitingRequests: [WaitRequestKey: [(Data?) -> Void]] = [:]

    /// The last queued servo calibration write, see `sendServoCalibration`.
    @ObservationIgnored private var servoCalibrationWrite: Task<Bool, Never>?

    init() {
        bluetooth.onMessage = { [weak self] data in
            self?.onNotify(data)
        }
        bluetooth.onLinkStateChange = { [weak self] linkState in
            self?.onLinkStateChange(linkState)
        }
    }

    func tryConnectToPeripheral(_ peripheral: CBPeripheral) {
        bluetooth.connect(peripheral)
    }

    func disconnect() {
        bluetooth.disconnect()
    }

    private func onLinkStateChange(_ linkState: BluetoothManager.LinkState) {
        switch linkState {
        case .connecting:
            state.connectionStateBaseStation = .CONNECTING
        case .connected:
            state.connectionStateBaseStation = .CONNECTED
            // Pull every cached packet so the UI fills in right away.
            Task { await bluetooth.requestRefresh(rawType: BLEProtocolConstants.refreshAllTypes) }
        case .disconnected:
            state.connectionStateBaseStation = .DISCONNECTED
            state.planes.values.forEach { $0.connectionState = .CONNECTING }
            failAllWaitingRequests()
        }
    }

    /// Resumes every pending `waitingRequests` callback with nil so awaiting callers don't hang.
    private func failAllWaitingRequests() {
        let pending = waitingRequests
        waitingRequests = [:]
        let count = pending.values.reduce(0) { $0 + $1.count }
        if count > 0 {
            Log.requests.warning("Link lost, failing \(count) pending request(s)")
        }
        pending.values.joined().forEach { $0(nil) }
    }

    /// Routes one packet from the stream by its own `type` field. Every packet type shares
    /// the stream characteristic, so the base station relays new types without a rebuild.
    func onNotify(_ data: Data) {
        let packets = wire.FrontendPackets.shared
        // decodeBase fails for a malformed header and for a type this app doesn't know.
        guard let base = packets.decodeBase(hex: data.hexEncoded) else {
            Log.packets.warning("Dropping \(data.count) bytes without a valid header or of unknown type: \(data.hexEncoded, privacy: .public)")
            return
        }
        let type = base.type
        guard !Self.isHeaderOnly(data) else {
            // The base station's answer to a refresh when it has nothing cached for this plane
            // and type: nothing to apply, but it does tell waiting readers to stop waiting.
            Log.packets.debug("[\(type.logName, privacy: .public)] plane \(base.id, privacy: .public): nothing cached")
            resumeWaiters(type, base.id, data)
            return
        }
        switch type {
            case .POSITION:
                handle(type, data, packets.decodePositionUpdate) { PacketParsing.applyPositionPacket($0) }
            case .COMPONENT_STATUS:
                handle(type, data, packets.decodeComponentStatus) { PacketParsing.applyConnectionPacket(state, $0) }
            case .SENSOR_UPDATE:
                handle(type, data, packets.decodeSensorUpdate) { PacketParsing.applySensorPacket(state, $0) }
            case .PLANNED_AREA:
                handle(type, data, packets.decodePlannedArea) { PacketParsing.applyAreaDefinePacket(state, $0) }
            case .PLANNED_ROUTE:
                handle(type, data, packets.decodePlannedRoute) { PacketParsing.applyRoutePlannedPacket(state, $0) }
            case .FLIGHT_DATA:
                handle(type, data, packets.decodeFlightPacket) { PacketParsing.applyFlightDataPacket(state, $0) }
            case .CNN_CLASSIFIER_METADATA_BASIC:
                handle(type, data, packets.decodeBasicCNNClassifierMetadata) { PacketParsing.applyBasicCNNMetadataPacket(state, $0) }
            case .CNN_CLASSIFIER_METADATA:
                handle(type, data, packets.decodeCNNClassifierMetadata) { PacketParsing.applyCNNMetadataPacket(state, $0) }
            case .SERVO_CALIBRATION:
                handle(type, data, packets.decodeServoCalibration) { PacketParsing.applyServoCalibrationPacket(state, $0) }
            case .AVAILABLE_ROUTE_ALGORITHMS:
                handle(type, data, packets.decodeAvailableRouteAlgorithms) { PacketParsing.applyAvailableRouteAlgorithmsPacket(state, $0) }
            case .ROUTE_HISTORY, .ROUTE_HISTORY_REQUEST, .PLANNED_ROUTE_CONFIRMATION, .CAMERA_INFO, .DATA_REQUEST:
                Log.packets.debug("[\(type.logName, privacy: .public)] no handler, ignoring \(data.count) bytes")
        }
        resumeWaiters(type, base.id, data)
    }

    private func resumeWaiters(_ type: wire.PacketType, _ sourceId: PlaneID, _ data: Data) {
        let key = WaitRequestKey(type: type, sourceId: sourceId)
        guard let callbacks = waitingRequests.removeValue(forKey: key) else { return }
        Log.requests.info("[\(type.logName, privacy: .public)] plane \(sourceId, privacy: .public): resuming \(callbacks.count) waiter(s)")
        callbacks.forEach { $0(data) }
    }

    /// Whether `data` is a bare `BasePacket` (timestamp, type, id): a CBOR map of exactly three
    /// entries (`0xA3`), as the firmware's nlohmann encoder writes it. Every packet with a
    /// payload has more fields, so this only matches the base station's "nothing cached" answer
    /// and payload-less packet types (which have no handler anyway).
    private static func isHeaderOnly(_ data: Data) -> Bool {
        data.first == 0xA3
    }

    // MARK: - Notifications

    /// Decodes one notification, applies it and logs the result under `Log.packets`.
    private func handle<Packet>(
        _ type: wire.PacketType,
        _ data: Data,
        _ decode: (String) -> Packet?,
        apply: (Packet) -> Void
    ) {
        guard let packet = decode(data.hexEncoded) else {
            Log.packets.error("[\(type.logName, privacy: .public)] failed to decode \(data.count) bytes: \(data.hexEncoded, privacy: .public)")
            return
        }
        apply(packet)
        Log.packets.debug("[\(type.logName, privacy: .public)] \(String(describing: packet), privacy: .public)")
    }

    // MARK: - Manual fetching
    
    func submitArea(planeId: PlaneID, polygon: [Coordinate], routeSettings: wire.RouteSettings, onResult: @escaping (AreaSubmitResult) -> Void) {
        Task {
            guard let data = Data(hexEncoded: wire.FrontendPackets.shared.encode(packet: wire.PlannedAreaPacket(id: planeId, shape: polygon, noFlyZones: [], settings: routeSettings, timestamp: 0))) else {
                onResult(.FAILED); return
            }
            do {
                try await bluetooth.write(data: data)
                Log.requests.info("Submitted area for plane \(planeId, privacy: .public) (\(polygon.count) points)")
                Task { @MainActor in onResult(.ACCEPTED) }
            } catch {
                Log.requests.error("Submitting area for plane \(planeId, privacy: .public) failed: \(error.localizedDescription, privacy: .public)")
                onResult(.FAILED)
            }
        }
    }
    
    func confirmRoute(planeId: PlaneID, hash: UInt64) async -> AreaSubmitResult {
        guard let data = Data(hexEncoded: wire.FrontendPackets.shared.encode(packet: wire.PlannedRouteConfirmationPacket(id: planeId, hash: hash, timestamp: Int64(Date().timeIntervalSince1970 * 1000)))) else {
            return .FAILED
        }
        do {
            let con1 = await cache.readConnection(planeId)
            try await bluetooth.write(data: data)
            var con2 = await cache.readConnection(planeId)
            for _ in 0 ..< 10 {
                try await Task.sleep(nanoseconds: 500000000)
                con2 = await cache.readConnection(planeId)
                if con1?.flightState != con2?.flightState {
                    break
                }
            }
            if con2?.flightState == .FLYING {
                Log.requests.notice("Route confirmed for plane \(planeId, privacy: .public), plane is flying")
                return .ACCEPTED
            }
            Log.requests.warning("Route confirmation for plane \(planeId, privacy: .public) not accepted, flight state: \(String(describing: con2?.flightState), privacy: .public)")
        } catch {
            Log.requests.error("Failed to confirm route for plane \(planeId, privacy: .public): \(error.localizedDescription, privacy: .public)")
        }
        return .FAILED
    }
    
    /// Sends the calibrations to the plane. With `testValues` (raw commands, same order as
    /// `calibrations`) the plane enters calibration mode and moves its servos there, without
    /// them it leaves calibration mode.
    ///
    /// Writes are queued: the fragments of two concurrent writes would interleave, and a
    /// packet ending calibration mode must never be overtaken by an older test packet.
    /// - Returns: whether the base station got the packet, the plane doesn't acknowledge it
    func sendServoCalibration(
        planeId: PlaneID,
        calibrations: [SwiftServoCalibration],
        testValues: [Int]? = nil,
        saveOnExit: Bool = false
    ) async -> Bool {
        let packet = wire.ServoCalibrationPacket(
            id: planeId,
            calibrations: calibrations.map { $0.toWire() },
            enterCalibrationMode: testValues != nil,
            testValues: (testValues ?? calibrations.map(\.restValue)).map { Int8(clamping: $0) },
            saveOnExit: saveOnExit,
            timestamp: Int64(Date().timeIntervalSince1970)
        )
        guard let data = Data(hexEncoded: wire.FrontendPackets.shared.encode(packet: packet)) else { return false }
        let previous = servoCalibrationWrite
        let write = Task {
            _ = await previous?.value
            do {
                try await bluetooth.write(data: data)
                Log.requests.info("Sent servo calibration to plane \(planeId, privacy: .public), test mode: \(testValues != nil)")
                return true
            } catch {
                Log.requests.error("Sending servo calibration to plane \(planeId, privacy: .public) failed: \(error.localizedDescription, privacy: .public)")
                return false
            }
        }
        servoCalibrationWrite = write
        return await write.value
    }

    /// Refreshes `PlaneInfo.servoCalibrations` from the base station's cache and the plane.
    func requestServoCalibration(_ sourceId: PlaneID) {
        Task { await bluetooth.requestRefresh(.SERVO_CALIBRATION) }
        requestUpdate(sourceId, wire.PacketType.SERVO_CALIBRATION)
    }

    /// Refreshes `PlaneInfo.availableRouteAlgorithms` from the base station's cache and the plane.
    func requestAvailableRouteAlgorithms(_ sourceId: PlaneID) {
        Task { await bluetooth.requestRefresh(.AVAILABLE_ROUTE_ALGORITHMS) }
        requestUpdate(sourceId, wire.PacketType.AVAILABLE_ROUTE_ALGORITHMS)
    }

    private func requestUpdate(_ sourceId: PlaneID, _ type: wire.PacketType){
        Task {
            guard let data = Data(hexEncoded: wire.FrontendPackets.shared.encode(packet: wire.DataRequestPacket(id: sourceId, requestedType: type, timestamp: 0))) else {
                return
            }
            do {
                try await bluetooth.write(data: data)
                Log.requests.info("Requested \(String(describing: type), privacy: .public) from plane \(sourceId, privacy: .public)")
            } catch {
                Log.requests.error("Failed to request \(String(describing: type), privacy: .public) from plane \(sourceId, privacy: .public): \(error.localizedDescription, privacy: .public)")
            }
        }
    }
    
    private func requestAndReadUpdate(_ sourceId: PlaneID, _ type: wire.PacketType) async -> Data? {
        requestUpdate(sourceId, type)
        
        let key = WaitRequestKey(
            type: type,
            sourceId: sourceId
        )
        return await withCheckedContinuation { continuation in
            waitingRequests[key, default: []].append { data in
                continuation.resume(returning: data)
            }
            /// unlike readCache we don't want to just read the cache we want to wait for the plane to answer. The base station will relay any information it gets to us automatically, so no need to trigger a notify request
        }
    }
    
    func queryArea(_ sourceId: PlaneID) async -> wire.PlannedAreaPacket? {
        guard let data = await requestAndReadUpdate(
            sourceId,
            wire.PacketType.PLANNED_AREA
        ) else { return nil }
        return wire.FrontendPackets.shared
            .decodePlannedArea(hex: data.hexEncoded)
    }
    
    func requestArea(_ sourceId: PlaneID) {
        requestUpdate(sourceId, wire.PacketType.PLANNED_AREA)
    }
    
    func requestCNNMetadata(_ sourceId: PlaneID) {
        Task{
            await cache.readCNNMetadata(sourceId)
        }
        requestUpdate(sourceId, wire.PacketType.CNN_CLASSIFIER_METADATA)
    }
    
    func requestBasicCNNMetadata(_ sourceId: PlaneID) {
        Task{
            await cache.readBasicCNNMetadata(sourceId)
        }
        requestUpdate(sourceId, wire.PacketType.CNN_CLASSIFIER_METADATA_BASIC)
    }
    
    @ObservationIgnored
    lazy private(set) var cache = BluetoothCache(connectionManager: self)

    /// Resumes a continuation at most once, for waits that can end either by an answer or by a timeout.
    @MainActor
    private final class ResumeOnce {
        private var continuation: CheckedContinuation<Data?, Never>?

        init(_ continuation: CheckedContinuation<Data?, Never>) {
            self.continuation = continuation
        }

        /// - Returns: whether this call resumed the continuation (false if it already was).
        @discardableResult
        func resume(_ data: Data?) -> Bool {
            guard let continuation else { return false }
            self.continuation = nil
            continuation.resume(returning: data)
            return true
        }
    }

    @MainActor
    final class BluetoothCache {
        unowned let connectionManager: ConnectionManager
        
        init(connectionManager: ConnectionManager) {
            self.connectionManager = connectionManager
        }
        
        /// How long `readCache` waits for the base station's answer before giving up with nil.
        private static let readTimeout: Duration = .seconds(5)

        /// Asks the base station for its cached packet of `type` from `sourceId` and returns it,
        /// or nil if it has none (header-only answer, which the typed decoders reject), the link
        /// drops, or no answer arrives within `readTimeout`.
        internal func readCache(_ sourceId: PlaneID, _ type: wire.PacketType) async -> Data?{
            let key = WaitRequestKey(
                type: type,
                sourceId: sourceId
            )
            return await withCheckedContinuation { continuation in
                let once = ResumeOnce(continuation)
                connectionManager.waitingRequests[key, default: []].append { data in
                    once.resume(data)
                }
                Task {
                    await connectionManager.bluetooth.requestRefresh(type)
                    try? await Task.sleep(for: Self.readTimeout)
                    if once.resume(nil) {
                        Log.requests.warning("[\(type.logName, privacy: .public)] plane \(sourceId, privacy: .public): no answer from the base station, giving up")
                    }
                }
            }
        }
        
        func readRoute(_ sourceId: PlaneID) async -> wire.PlannedRoutePacket? {
            guard let data = await readCache(
                sourceId,
                wire.PacketType.PLANNED_ROUTE
            ) else { return nil }
            return wire.FrontendPackets.shared
                .decodePlannedRoute(hex: data.hexEncoded)
        }
        
        func readConnection(_ sourceId: PlaneID) async -> wire.ComponentStatus? {
            guard let data = await readCache(
                sourceId,
                wire.PacketType.COMPONENT_STATUS
            ) else { return nil }
            return wire.FrontendPackets.shared
                .decodeComponentStatus(hex: data.hexEncoded)
        }
        
        func readArea(_ sourceId: PlaneID) async -> wire.PlannedAreaPacket? {
            guard let data = await readCache(
                sourceId,
                wire.PacketType.PLANNED_AREA
            ) else { return nil }
            return wire.FrontendPackets.shared
                .decodePlannedArea(hex: data.hexEncoded)
        }
        
        func readCNNMetadata(_ sourceId: PlaneID) async -> wire.CNNClassifierMetadata? {
            guard let data = await readCache(
                sourceId,
                wire.PacketType.CNN_CLASSIFIER_METADATA
            ) else { return nil }
            return wire.FrontendPackets.shared
                .decodeCNNClassifierMetadata(hex: data.hexEncoded)
        }
        
        func readBasicCNNMetadata(_ sourceId: PlaneID) async -> wire.BasicCNNClassifierMetadata? {
            guard let data = await readCache(
                sourceId,
                wire.PacketType.CNN_CLASSIFIER_METADATA_BASIC
            ) else { return nil }
            return wire.FrontendPackets.shared
                .decodeBasicCNNClassifierMetadata(hex: data.hexEncoded)
        }
    }
}
