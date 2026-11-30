//
//  RouteSettingsView.swift
//  FlightPlanner
//
//  Created by Tom Arlt on 30.11.26.
//

import SwiftUI
import SharedLogic

/// Editor for all fields of `RouteSettings` as defined in packets.jtd.json.
struct RouteSettingsView: View {
    @Binding var routeSettings: SwiftRouteSettings

    var body: some View {
        VStack {
            LabeledContent {
                Picker(
                    "area.settings.algorithm",
                    selection: $routeSettings.routeAlgorithm
                ) {
                    ForEach(wire.RouteAlgorithm.allCases, id: \.self) { algorithm in
                        Text(displayName(algorithm.description))
                            .tag(algorithm)
                    }
                }
            } label: {
                Text("area.settings.algorithm")
            }
            LabeledContent {
                HStack {
                    Slider(
                        value: Binding(
                            get: { Double(routeSettings.overlapPercentage) },
                            set: { routeSettings.overlapPercentage = Int($0) }
                        ),
                        in: 0 ... 100,
                        step: 1
                    )
                    Text("\(routeSettings.overlapPercentage)%")
                        .frame(width: 40, alignment: .leading)
                }
            } label: {
                Text("area.settings.overlap")
            }
            LabeledContent {
                Picker(
                    "area.settings.cornerOption",
                    selection: $routeSettings.cornerOption
                ) {
                    ForEach(wire.RouteCornerOption.allCases, id: \.self) { option in
                        Text(displayName(option.description))
                            .tag(option)
                    }
                }
            } label: {
                Text("area.settings.cornerOption")
            }
            LabeledContent {
                Picker(
                    "area.settings.laneAlignment",
                    selection: $routeSettings.laneAlignment
                ) {
                    ForEach(wire.LaneAlignment.allCases, id: \.self) { alignment in
                        Text(displayName(alignment.description))
                            .tag(alignment)
                    }
                }
            } label: {
                Text("area.settings.laneAlignment")
            }
            Toggle(
                "area.settings.considerPointDistance",
                isOn: $routeSettings.considerPointDistance
            )
        }
    }

    /// Turns a Kotlin enum name like `FOUR_POINT_INTERPOLATION` into `Four Point Interpolation`.
    private func displayName(_ raw: String) -> String {
        raw.replacingOccurrences(of: "_", with: " ").lowercased().capitalized
    }
}

#Preview {
    RouteSettingsView(routeSettings: .constant(SwiftRouteSettings.standard))
}
