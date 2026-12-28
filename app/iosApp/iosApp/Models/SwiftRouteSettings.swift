//
//  SwiftRouteSettings.swift
//  iosApp
//
//  Created by Tom Arlt on 05.10.26.
//
import SharedLogic

struct SwiftRouteSettings{
    var routeAlgorithm: wire.RouteAlgorithm
    var overlapPercentage: Int
    var cornerOption: wire.RouteCornerOption
    var laneAlignment: wire.LaneAlignment
    var considerPointDistance: Bool
    var insetRouteForCorners: Bool
    var returnToStart: wire.RouteReturnToStart

    // Defaults match the C++ RouteSettings defaults generated from packets.jtd.json
    init(algorithm: wire.RouteAlgorithm, overlapPercent: Int, cornerOption: wire.RouteCornerOption = .NONE, laneAlignment: wire.LaneAlignment = .HORIZONTAL, considerPointDistance: Bool = true, insetRouteForCorners: Bool = true, returnToStart: wire.RouteReturnToStart = .NONE) {
        self.routeAlgorithm = algorithm
        self.overlapPercentage = overlapPercent
        self.cornerOption = cornerOption
        self.laneAlignment = laneAlignment
        self.considerPointDistance = considerPointDistance
        self.insetRouteForCorners = insetRouteForCorners
        self.returnToStart = returnToStart
    }

    init(settings: wire.RouteSettings) {
        self.init(algorithm: settings.routeAlgorithm, overlapPercent: Int(settings.overlapPercentage), cornerOption: settings.cornerOption, laneAlignment: settings.laneAlignment, considerPointDistance: settings.considerPointDistance, insetRouteForCorners: settings.insetRouteForCorners, returnToStart: settings.returnToStart)
    }

    func toWire() -> wire.RouteSettings{
        return .init(routeAlgorithm: routeAlgorithm, overlapPercentage: Int32(overlapPercentage), cornerOption: cornerOption, laneAlignment: laneAlignment, considerPointDistance: considerPointDistance, insetRouteForCorners: insetRouteForCorners, returnToStart: returnToStart)
    }

    static var standard: SwiftRouteSettings {
        .init(algorithm: .BOUSTROPHEDON, overlapPercent: 20)
    }
}
