import SharedLogic
import SwiftUI

/// Single flat route type for `BaseConnectedView`'s one `NavigationStack`.
///
/// Nesting a second `NavigationStack` inside a `navigationDestination(for:)`
/// closure doesn't work on iOS for push-style navigation: both stacks end up
/// sharing the same underlying `UINavigationController` push list, but SwiftUI
/// tracks them as two separately-typed path bindings (`[PlaneID]` outer,
/// `[ConfigurationState]` inner) and crashes reconciling them
/// (`AnyNavigationPath.Error.comparisonTypeMismatch`). Flattening both into one
/// path of one type avoids that entirely.
///
/// The selected plane (`appState.navigationPath`) is not a screen of its own: each
/// route carries its plane ID, so the stack holds exactly one screen per wizard step.
private enum ConnectedRoute: Hashable {
    case configuration(PlaneID, ConfigurationState)
}

struct PlaneSelectionView: View {
    @Environment(ConnectionManager.self) private var connectionManager: ConnectionManager
    @Environment(AppState.self) private var appState

    /// Combines `appState.navigationPath` (which plane is selected) with that
    /// plane's own `wizardStep` (its progress through the wizard) into one path,
    /// and splits edits back into those two underlying sources of truth so each
    /// plane keeps its own wizard progress independently.
    private var routePath: Binding<[ConnectedRoute]> {
        Binding(
            get: {
                guard let planeID = appState.navigationPath.last,
                      let plane = appState.planes[planeID] else { return [] }
                return plane.wizardStep.map { ConnectedRoute.configuration(planeID, $0) }
            },
            set: { newPath in
                // Popping past the first step returns to the plane list: deselect the
                // plane but keep its wizard progress for the card's progress bar.
                guard let planeID = appState.navigationPath.last, !newPath.isEmpty else {
                    appState.navigationPath = []
                    return
                }
                appState.planes[planeID]?.wizardStep = newPath.map {
                    switch $0 {
                    case let .configuration(_, state): state
                    }
                }
            }
        )
    }

    @ViewBuilder
    var planesDetails: some View {
        ForEach(
            appState.planes
                .sorted(
                    by: { (
                        $0.value.wizardStep.last ?? .CONNECTING
                    ) > ($1.value.wizardStep.last ?? .CONNECTING)
                    }),
            id: \.key
        ) {
            pair in
            ConnectionItemList(item: pair.value.connectionItem, collapsable: true) { collapsed in
                WizardProgressBar(
                    wizardStep: ConfigurationState.Companion.shared
                        .fromFlightState(flightState: pair.value.flightState))
                if !collapsed {
                    HStack {
                        Button(String(localized: "connection.btn.nextStep")) {
                            if pair.value.availableRouteAlgorithms == nil {
                                connectionManager.requestAvailableRouteAlgorithms(pair.value.id)
                            }
                            pair.value
                                .wizardStep = [ConfigurationState.Companion.shared
                                    .fromFlightState(flightState: pair.value.flightState)]
                            appState.navigationPath = [pair.key]
                        }
                        .buttonStyle(.borderedProminent)
                        .disabled(!appState.totalIsConnected)

                        Button {
                            appState.infoSheetPlane = pair.key
                        } label: {
                            Label(String(localized: "planeInfo.navTitle"), systemImage: "info.circle")
                        }
                        .buttonStyle(.bordered)
                    }
                    .padding(.top, 8)
                }
            }
            .onAppear {
                if pair.value.cnnClassifierInfo == nil {
                    connectionManager.requestCNNMetadata(pair.value.id)
                }
            }
        }
    }

    var body: some View {
        NavigationStack(path: routePath) {
            ScrollView {
                VStack(alignment: .leading, spacing: 16) {
                    ConnectionItemList(item: appState.baseStationItem, collapsable: false) { _ in
                        EmptyView()
                    }

                    planesDetails

                    if appState.planeItems.isEmpty {
                        Text("connection.planes.empty")
                    }
                }
                .padding()
            }
            .connectedToolbar(planeId: nil)
            .navigationTitle(Text(String(localized: "connection.navTitle")))
            .navigationDestination(for: ConnectedRoute.self) { route in
                switch route {
                case let .configuration(planeID, state):
                    switch state {
                    case .AREA_SELECTION:
                        AreaView(planeId: planeID)
                    case .ROUTE_APPROVAL:
                        RouteView(planeId: planeID)
                    case .FLYING:
                        FlightView(planeId: planeID)
                    case .FINISHING:
                        FlightView(planeId: planeID)
                    default:
                        EmptyView()
                    }
                }
            }
        }
        .planeInfoSheet(appState)
    }
}

#Preview {
    PlaneSelectionView()
        .environment(ConnectionManager())
        .environment(AppState.shared)
}
