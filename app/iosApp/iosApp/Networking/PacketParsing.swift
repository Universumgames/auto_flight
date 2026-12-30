import Foundation
import SwiftUI
import SharedLogic

/// Key used for the single plane reported by the current base-station protocol,
/// which doesn't yet tag packets with a plane id. Mirrors the Kotlin side's
/// `DEFAULT_PLANE_ID` (`sharedLogic/.../Models.kt`).
let defaultPlaneID: PlaneID = SharedLogic.DEFAULT_PLANE_ID

enum PacketParsing {
    /// Returns the plane's existing entry in `current.planes`, creating and inserting one if absent.
    static func plane(_ current: AppState, id: PlaneID) -> PlaneInfo {
        if let existing = current.planes[id] { return existing }
        let created = PlaneInfo(id: id)
        current.planes[id] = created
        return created
    }
    
    /// Strips a leading BOM and any NUL characters, then trims whitespace.
    static func normalize(_ raw: String) -> String {
        var s = raw
        if s.hasPrefix("\u{FEFF}") { s.removeFirst() }
        s = s.replacingOccurrences(of: "\u{0000}", with: "")
        return s.trimmingCharacters(in: .whitespacesAndNewlines)
    }
    
    /// Returns nil for the (0,0) sentinel and coordinates below -200.
    private static func toCoordinate(_ coord: Coordinate) -> Coordinate? {
        if coord.latitude == 0 && coord.longitude == 0 { return nil }
        if coord.latitude < -200 || coord.longitude < -200 { return nil }
        return coord
    }
    
    static func applyPositionPacket(
        _ packet: wire.PositionUpdate
    ) {
        if packet.sourceId == SharedLogic.BASE_ID {
            AppState.shared.basePosition = packet.position.validOrNull()
            AppState.shared.basePositionUpdateTime = packet.timestamp
        } else {
            let plane = self.plane(AppState.shared, id: packet.sourceId)
            plane.position = packet.position.validOrNull()
            plane.positionUpdateTime = packet.timestamp
        }
    }
    
    static func applyConnectionPacket(
        _ current: AppState,
        _ packet: wire.ComponentStatus
    ) {
        if packet.sourceId == SharedLogic.BASE_ID {
            current.gpsConnectionBase = packet.gps
            current.barometerConnectionBase = packet.barometer
        } else {
            let plane = self.plane(current, id: packet.sourceId)
            plane.connectionState = .CONNECTED
            plane.gpsConnection = packet.gps
            plane.barometerConnection = packet.barometer
            plane.motorComConnection = packet.motorControl
            plane.cameraComConnection = packet.camera
            plane.magnetometerConnection = packet.magnetometer
            plane.accelerometerConnection = packet.accelerometer
            plane.batteryConnection = packet.battery
            plane.manualOverride = packet.manualOverride
            let previousFlightState = plane.flightState
            plane.flightState = packet.flightState
            if plane.wizardStep.isEmpty {
                plane.wizardStep = [ConfigurationState.AREA_SELECTION]
            }
            if previousFlightState != packet.flightState {
                applyFlightStateChange(current, plane)
            }
        }
    }

    /// Moves the plane's wizard to the screen matching its new flight state. Only reacts to
    /// changes, so the user can still navigate back by hand while the state stays the same.
    /// A grounded plane's wizard is closed, returning to the plane list if it was open.
    private static func applyFlightStateChange(_ current: AppState, _ plane: PlaneInfo) {
        let step = ConfigurationState.Companion.shared.fromFlightState(flightState: plane.flightState)
        withAnimation {
            if step == .GROUNDED {
                plane.wizardStep = []
                if current.navigationPath.last == plane.id {
                    current.navigationPath = []
                }
            } else {
                plane.jumpToConfigurationState(step)
            }
        }
    }
    
    static func applySensorPacket(
        _ current: AppState,
        _ packet: wire.SensorUpdate
    ) {
        if packet.sourceId == SharedLogic.BASE_ID {
            current.pressureBase = Double(packet.pressure)
            current.batteryPercentageBase = Int(packet.batteryPercent)
        } else {
            let plane = self.plane(current, id: packet.sourceId)
            plane.pressure = Double(packet.pressure)
            plane.calculatedAltitude = Double(packet.altitude)
            plane.heading = Double(packet.heading)
            plane.batteryPercentage = Int(packet.batteryPercent)
        }
    }
    
    static func applyRoutePlannedPacket(_ current: AppState, _ packet: wire.PlannedRoutePacket) {
        if packet.sourceId == SharedLogic.BASE_ID {
            return
        }
        let plane = self.plane(current, id: packet.sourceId)
        plane.plannedRoute = packet.route
        plane.plannedRouteUpdateTime = -1 // TODO: update packet to include timestamp
    }
    
    static func applyAreaDefinePacket(
        _ current: AppState,
        _ packet: wire.PlannedAreaPacket
    ) {
        if packet.sourceId == SharedLogic.BASE_ID {
            return
        }
        let plane = self.plane(current, id: packet.sourceId)
        plane.area = AreaData(
            areaPoints: packet.shape,
            settings: packet.settings
        )
        // TODO: implement area define, add to storage as well
    }
    
    /// Ignores test mode packets (the base station can echo our own) and empty ones that only end
    /// test mode: neither says what the plane's saved calibration is.
    static func applyServoCalibrationPacket(
        _ current: AppState,
        _ packet: wire.ServoCalibrationPacket
    ) {
        if packet.sourceId == SharedLogic.BASE_ID || packet.enterCalibrationMode || packet.calibrations.isEmpty {
            return
        }
        let plane = self.plane(current, id: packet.sourceId)
        let received = packet.calibrations.map(SwiftServoCalibration.init(calibration:))
        plane.servoCalibrations = (plane.servoCalibrations ?? SwiftServoCalibration.defaults).map { calibration in
            received.first { $0.type == calibration.type } ?? calibration
        }
    }

    static func applyFlightDataPacket(
        _ current: AppState,
        _ packet: wire.FlightPacket
    ){
        if packet.sourceId == SharedLogic.BASE_ID {
            return
        }
        let plane = self.plane(current, id: packet.sourceId)
        plane.nextRouteWaypoint = toCoordinate(packet.nextWaypoint)
    }
    
    static func applyCNNMetadataPacket(
        _ current: AppState,
        _ packet: wire.CNNClassifierMetadata
    ){
        if packet.sourceId == SharedLogic.BASE_ID {
            return
        }
        let plane = self.plane(current, id: packet.sourceId)
        plane.cnnClassifierInfo = packet
    }
    
    static func applyAvailableRouteAlgorithmsPacket(
        _ current: AppState,
        _ packet: wire.AvailableRouteAlgorithmsPacket
    ){
        if packet.sourceId == SharedLogic.BASE_ID {
            return
        }
        let plane = self.plane(current, id: packet.sourceId)
        plane.availableRouteAlgorithms = packet.algorithms
    }

    static func applyBasicCNNMetadataPacket(
        _ current: AppState,
        _ packet: wire.BasicCNNClassifierMetadata
    ){
        if packet.sourceId == SharedLogic.BASE_ID {
            return
        }
        let plane = self.plane(current, id: packet.sourceId)
        Log.state.fault("NOT IMPLEMENTED: apply basic CNN metadata packet for plane \(packet.sourceId, privacy: .public)")
    }
}
