//
//  RouteSettingsView.swift
//  FlightPlanner
//
//  Created by Tom Arlt on 30.11.26.
//

import SwiftUI
import SharedLogic

extension wire.AvailableRouteAlgorithm {
    /// `features`, read one by one: Swift Export can't cast the elements of a Kotlin List of
    /// enums, so reading `features` directly crashes at runtime.
    var featureList: [wire.RouteAlgorithmFeature] {
        (0 ..< featureCount).map { feature(index: $0) }
    }
}

/// Editor for all fields of `RouteSettings` as defined in packets.jtd.json.
struct RouteSettingsView: View {
    @Binding var routeSettings: SwiftRouteSettings

    /// Algorithms the plane reported (`PlaneInfo.availableRouteAlgorithms`), nil = not known yet.
    var availableAlgorithms: [wire.AvailableRouteAlgorithm]? = nil
    
    let readOnly: Bool

    /// The plane's algorithms, or every known one while the plane hasn't answered.
    private var algorithms: [wire.RouteAlgorithm] {
        availableAlgorithms?.map(\.algorithm) ?? [wire.RouteAlgorithm.BASIC]
    }

    /// Comma-separated features of the selected algorithm, nil if there are none (or unknown).
    private var selectedFeatures: String? {
        guard let features = availableAlgorithms?
            .first(where: { $0.algorithm == routeSettings.routeAlgorithm })?
            .featureList,
            !features.isEmpty
        else { return nil }
        return features.map { displayName($0.description) }.joined(separator: ", ")
    }

    var body: some View {
        VStack {
            LabeledContent {
                Picker(
                    "area.settings.algorithm",
                    selection: $routeSettings.routeAlgorithm
                ) {
                    ForEach(algorithms, id: \.self) { algorithm in
                        Text(displayName(algorithm.description))
                            .tag(algorithm)
                    }
                }
            } label: {
                Text("area.settings.algorithm")
            }
            if let selectedFeatures {
                Text(selectedFeatures)
                    .font(.footnote)
                    .foregroundStyle(.secondary)
                    .frame(maxWidth: .infinity, alignment: .trailing)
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
        .disabled(readOnly)
        .onChange(of: algorithms, initial: true) { _, available in
            // Keep the picker from showing an empty selection the plane doesn't support.
            guard !readOnly, !available.isEmpty, !available.contains(routeSettings.routeAlgorithm) else { return }
            routeSettings.routeAlgorithm = available[0]
        }
    }

    /// Turns a Kotlin enum name like `FOUR_POINT_INTERPOLATION` into `Four Point Interpolation`.
    private func displayName(_ raw: String) -> String {
        raw.replacingOccurrences(of: "_", with: " ").lowercased().capitalized
    }
}

struct CollapsableRouteSettingsView: View{
    @Binding var routeSettings: SwiftRouteSettings

    var availableAlgorithms: [wire.AvailableRouteAlgorithm]? = nil
    
    let readOnly: Bool
    
    @State private var settingsOpen = false
    
    var body: some View{
        Section(isExpanded: $settingsOpen) {
            RouteSettingsView(routeSettings: $routeSettings, availableAlgorithms: availableAlgorithms, readOnly: readOnly)
        } header: {
            Button {
                withAnimation {
                    settingsOpen.toggle()
                }
            } label: {
                HStack{
                    Text("area.settings")
                    Spacer()
                    Image(systemName: settingsOpen ? "chevron.up" : "chevron.down")
                        .foregroundStyle(.secondary)
                }
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
        }
    }
}

#Preview {
    RouteSettingsView(
        routeSettings: .constant(SwiftRouteSettings(algorithm: .BOUSTROPHEDON_CELL_DECOMPOSITION, overlapPercent: 20)),
        availableAlgorithms: [
            wire.AvailableRouteAlgorithm(algorithm: .BOUSTROPHEDON, features: []),
            wire.AvailableRouteAlgorithm(algorithm: .BOUSTROPHEDON_CELL_DECOMPOSITION, features: [.HANDLES_NO_FLY_ZONES]),
        ],
        readOnly: false
    )
}
