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
        let characteristic: CharacteristicUUID
        let sourceId: PlaneID
    }

    /// Callers waiting for the next message on a characteristic from a specific plane.
    @ObservationIgnored internal var waitingRequests: [WaitRequestKey: [(Data?) -> Void]] = [:]

    init() {
        bluetooth.onMessage = { [weak self] topic, data in
            self?.onNotify(topic, data)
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
            // Pull a fresh value for every topic so the UI fills in right away.
            for char in CharacteristicUUID.allCases {
                Task { _ = await bluetooth.requestRefresh(char) }
            }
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
        pending.values.joined().forEach { $0(nil) }
    }

    func onNotify(_ topic: CharacteristicUUID, _ data: Data) {
        switch topic {
            case .position:
                onFramePositionData(data: data)
            case .componentStatus:
                onFrameConnectionUpdate(data: data)
            case .sensorUpdate:
                onFrameSensorUpdate(data: data)
            case .plannedArea:
                onFrameAreaDefine(data: data)
            case .plannedRoute:
                onFrameRoutePlanned(data: data)
            case .flightData:
                onFrameFlightData(data: data)
            case .routeHistory:
                print("route history unhandles")
            case .routeHistoryRequest:
                print("route request unhandled")
            case .plannedRouteConfirmation:
                print("route confirm unhandled")
            case .dataRequest:
                print("data request unhandled")
            case .cnnClassifierMetadataBasic:
                onBasicCNNClassifierMetadataData(data: data)
            case .cnnClassifierMetadata:
                onCNNClassifierMetadataData(data: data)
        }
        guard let base = wire.FrontendPackets.shared.decodeBase(
            hex: data.hexEncoded
        ) else { return }
        print(
            "Received notification for topic \(topic) from source \(base.id) with timestamp \(base.timestamp)"
        )
        let key = WaitRequestKey(characteristic: topic, sourceId: base.id)
        guard let callbacks = waitingRequests.removeValue(forKey: key) else { return }
        print("Calling \(callbacks.count) waiting callbacks for \(key)")
        callbacks.forEach { $0(data) }
    }

    // MARK: - Notifications
    
    private func onFrameConnectionUpdate(data: Data) {
        guard let packet = wire.FrontendPackets.shared.decodeComponentStatus(hex: data.hexEncoded) else {
            return
        }
        PacketParsing.applyConnectionPacket(state, packet)
        print("Connection update received: \(packet)")
    }
    
    private func onFrameSensorUpdate(data: Data) {
        guard let packet = wire.FrontendPackets.shared.decodeSensorUpdate(hex: data.hexEncoded) else {
            return
        }
        PacketParsing.applySensorPacket(state, packet)
        print("Sensor update received: \(packet)")
    }
    
    private func onFramePositionData(data: Data) {
        guard let packet = wire.FrontendPackets.shared.decodePositionUpdate(hex: data.hexEncoded) else {
            return
        }
        PacketParsing.applyPositionPacket(packet)
        print("Flight update received: \(packet)")
    }
    
    private func onFrameRoutePlanned(data: Data) {
        guard let packet = wire.FrontendPackets.shared.decodePlannedRoute(
            hex: data.hexEncoded
        ) else { return }
        PacketParsing.applyRoutePlannedPacket(state, packet)
        print("Route plan update received: \(packet)")
    }
    
    private func onFrameAreaDefine(data: Data) {
        guard let packet = wire.FrontendPackets.shared.decodePlannedArea(
            hex: data.hexEncoded
        ) else { return }
        PacketParsing.applyAreaDefinePacket(state, packet)
        print("Area define update received: \(packet)")
    }
    
    private func onFrameFlightData(data: Data) {
        guard let packet = wire.FrontendPackets.shared.decodeFlightPacket(
            hex: data.hexEncoded
        ) else { return }
        PacketParsing.applyFlightDataPacket(state, packet)
        print("Flight data received: \(packet)")
    }
    
    private func onCNNClassifierMetadataData(data: Data) {
        guard let packet = wire.FrontendPackets.shared.decodeCNNClassifierMetadata(
            hex: data.hexEncoded
        ) else { return }
        PacketParsing.applyCNNMetadataPacket(state, packet)
        print("CNN Metadata received: \(packet)")
    }
    
    private func onBasicCNNClassifierMetadataData(data: Data) {
        guard let packet = wire.FrontendPackets.shared.decodeBasicCNNClassifierMetadata(
            hex: data.hexEncoded
        ) else { return }
        PacketParsing.applyBasicCNNMetadataPacket(state, packet)
        print("Basic CNN Metadata received: \(packet)")
    }
    
    // MARK: - Manual fetching
    
    func submitArea(planeId: PlaneID, polygon: [Coordinate], routeSettings: wire.RouteSettings, onResult: @escaping (AreaSubmitResult) -> Void) {
        Task {
            guard let data = Data(hexEncoded: wire.FrontendPackets.shared.encode(packet: wire.PlannedAreaPacket(id: planeId, shape: polygon, settings: routeSettings, timestamp: 0))) else {
                onResult(.FAILED); return
            }
            do {
                try await bluetooth.write(.plannedArea, data: data)
                Task { @MainActor in onResult(.ACCEPTED) }
            } catch {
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
            try await bluetooth.write(.plannedRouteConfirmation, data: data)
            var con2 = await cache.readConnection(planeId)
            for _ in 0 ..< 10 {
                try await Task.sleep(nanoseconds: 500000000)
                con2 = await cache.readConnection(planeId)
                if con1?.flightState != con2?.flightState {
                    break
                }
            }
            if con2?.flightState == .FLYING {
                return .ACCEPTED
            }
        } catch {
            print("Failed to confirm route: \(error)")
        }
        return .FAILED
    }
    
    private func requestUpdate(_ sourceId: PlaneID, _ type: wire.PacketType){
        Task {
            guard let data = Data(hexEncoded: wire.FrontendPackets.shared.encode(packet: wire.DataRequestPacket(id: sourceId, requestedType: type, timestamp: 0))) else {
                return
            }
            do {
                try await bluetooth.write(.dataRequest, data: data)
            } catch {
                print("Failed to request update for \(type): \(error)")
            }
        }
    }
    
    private func requestAndReadUpdate(_ sourceId: PlaneID, _ type: wire.PacketType) async -> Data? {
        requestUpdate(sourceId, type)
        
        let key = WaitRequestKey(
            characteristic: type.characteristic,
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

    @MainActor
    final class BluetoothCache {
        unowned let connectionManager: ConnectionManager
        
        init(connectionManager: ConnectionManager) {
            self.connectionManager = connectionManager
        }
        
        internal func readCache(_ sourceId: PlaneID, _ type: wire.PacketType) async -> Data?{
            let key = WaitRequestKey(
                characteristic: type.characteristic,
                sourceId: sourceId
            )
            return await withCheckedContinuation { continuation in
                connectionManager.waitingRequests[key, default: []].append { data in
                    continuation.resume(returning: data)
                }
                Task {
                    let _ = await connectionManager.bluetooth.requestRefresh(type.characteristic)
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
