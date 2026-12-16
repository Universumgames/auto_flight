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

    // Defaults match the C++ RouteSettings defaults generated from packets.jtd.json
    init(algorithm: wire.RouteAlgorithm, overlapPercent: Int, cornerOption: wire.RouteCornerOption = .NONE, laneAlignment: wire.LaneAlignment = .HORIZONTAL, considerPointDistance: Bool = true) {
        self.routeAlgorithm = algorithm
        self.overlapPercentage = overlapPercent
        self.cornerOption = cornerOption
        self.laneAlignment = laneAlignment
        self.considerPointDistance = considerPointDistance
    }

    init(settings: wire.RouteSettings) {
        self.init(algorithm: settings.routeAlgorithm, overlapPercent: Int(settings.overlapPercentage), cornerOption: settings.cornerOption, laneAlignment: settings.laneAlignment, considerPointDistance: settings.considerPointDistance)
    }

    func toWire() -> wire.RouteSettings{
        return .init(routeAlgorithm: routeAlgorithm, overlapPercentage: Int32(overlapPercentage), cornerOption: cornerOption, laneAlignment: laneAlignment, considerPointDistance: considerPointDistance)
    }

    static var standard: SwiftRouteSettings {
        .init(algorithm: .BOUSTROPHEDON, overlapPercent: 20)
    }
}
