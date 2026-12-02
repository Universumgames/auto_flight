import CoreBluetooth
import Foundation
@preconcurrency import SharedLogic
import SwiftUI

/// Native Swift counterpart to `sharedLogic`'s (Android-only) `KtorFlightRepository`.
/// Talks to the base station with `URLSession` directly - see the module-level
/// comment in `sharedLogic/build.gradle.kts` for why the Ktor implementation can't
/// be shared with iOS. Mirrors the same websocket + heartbeat + REST behavior.
@MainActor
@Observable
final class ConnectionManager: NSObject {
    let state = AppState.shared
    
    private var shouldReconnect = false
    private var reconnectTask: Task<Void, Never>?
    internal var centralManager: CBCentralManager?
    
    // Bluetooth scanning state — updated by BluetoothManager extension
    var bluetoothState: CBManagerState = .unknown
    var discoveredBaseStations: [DiscoveredBaseStation] = []
    var isScanning = false
    internal var pendingStartScan = false
    internal var staleBaseStationTimer: Timer?
    
    // Bluetooth connection state — updated by BluetoothManager extension
    var connectedPeripheral: CBPeripheral?
    internal var discoveredCharacteristics: [CBUUID: CBCharacteristic] = [:]
    internal var readCompletions: [CBUUID: (Data?) -> Void] = [:]
    internal var writeCompletions: [CBUUID: (Error?) -> Void] = [:]
    internal var notificationHandlers: [CBUUID: (Data) -> Void] = [:]
    /// Per-characteristic fragment reassembly state for notified values.
    internal var reassemblyBuffers: [CBUUID: FragmentReassemblyBuffer] = [:]
    
    internal struct WaitRequestKey: Hashable {
        let characteristic: CharacteristicUUID
        let sourceId: PlaneID
        
        static func == (lhs: WaitRequestKey, rhs: WaitRequestKey) -> Bool {
            return lhs.characteristic == rhs.characteristic && lhs.sourceId == rhs.sourceId
        }
        
        func hash(into hasher: inout Hasher) {
            hasher.combine(characteristic)
            hasher.combine(sourceId)
        }
    }
    
    internal var waitingRequests: [WaitRequestKey: [(Data?) -> Void]] = [:]
    
    override init() {
        super.init()
    }
    
    func tryConnectToPeripheral(_ peripheral: CBPeripheral) {
        stopBluetoothScan()
        shouldReconnect = true
        state.connectionStateBaseStation = .CONNECTING
        centralManager?.connect(peripheral, options: nil)
    }
    
    func afterFullyConnected(service: CBService) {
        for topic in CharacteristicUUID.allCases {
            subscribe(to: topic, handler: { data in self.onNotify(topic, data) })
        }
        
        CharacteristicUUID.allCases.forEach { uuid in
            Task {
                await requestNotify(uuid)
            }
        }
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
                print("basic classifier metadata")
            case .cnnClassifierMetadata:
                onCNNClassifierMetadataData(data: data)
        }
        guard let base = wire.FrontendPackets.shared.decodeBase(
            hex: data.hexEncoded
        ) else { return }
        print(
            "Received notification for topic \(topic) from source \(base.id) with timestamp \(base.timestamp)"
        )
        // print(data.hexEncoded)
        let key = WaitRequestKey(characteristic: topic, sourceId: base.id)
        let callbacks = waitingRequests[key]
        waitingRequests[key] = []
        print("Calling \(callbacks?.count ?? 0) waiting callbacks for \(key)")
        callbacks?.forEach { callback in
            callback(data)
        }
    }
    
    func disconnect() {
        shouldReconnect = false
        reconnectTask?.cancel()
        if let peripheral = connectedPeripheral {
            centralManager?.cancelPeripheralConnection(peripheral)
        }
        clearSubscriptions()
        state.connectionStateBaseStation = .DISCONNECTED
    }
    
    func handleDisconnect(from peripheral: CBPeripheral) {
        connectedPeripheral = nil
        discoveredCharacteristics = [:]
        state.connectionStateBaseStation = .DISCONNECTED
        state.planes.values.forEach { $0.connectionState = .CONNECTING }
        
        guard shouldReconnect else { return }
        // CoreBluetooth retries in the background until cancelPeripheralConnection is called
        clearSubscriptions()
        centralManager?.connect(peripheral, options: nil)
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
        // TODO: Handle the CNN classifier metadata packet appropriately
        print("CNN Metadata received: \(packet)")
    }
    
    // MARK: - Manual fetching
    
    /// Waits for the next already-subscribed notification on `char` — every topic is
    /// only ever served over the fragmented notify path now (see BluetoothManager.swift's
    /// `didUpdateValueFor`), so this is the one way to pull a value on demand.
    func awaitNextUpdate(_ char: CharacteristicUUID) async -> Data? {
        guard discoveredCharacteristics[char.uuid] != nil else { return nil }
        return await withCheckedContinuation { continuation in
            readCompletions[char.uuid] = { continuation.resume(returning: $0) }
        }
    }
    
    func submitArea(planeId: PlaneID, polygon: [Coordinate], routeSettings: wire.RouteSettings, onResult: @escaping (AreaSubmitResult) -> Void) {
        Task {
            guard let data = Data(hexEncoded: wire.FrontendPackets.shared.encode(packet: wire.PlannedAreaPacket(id: planeId, shape: polygon, settings: routeSettings, timestamp: 0))) else {
                onResult(.FAILED); return
            }
            do {
                try await writeCharacteristic(.plannedArea, data: data)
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
            try await writeCharacteristic(.plannedRouteConfirmation, data: data)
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
                try await writeCharacteristic(.dataRequest, data: data)
            } catch {
                print("Failed to request update for \(type): \(error)")
            }
        }
    }
    
    private func requestAndReadUpdate(_ sourceId: PlaneID, _ type: wire.PacketType) async -> Data? {
        guard let existingData = await cache.readCache(sourceId, type) else{
            return nil
        }
        let messageId = wire.FrontendPackets.shared.decodeBase(
            hex: existingData.hexEncoded)?.id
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
                    let _ = await connectionManager.requestNotify(type.characteristic)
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
    }
}
