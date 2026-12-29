import SharedLogic
import SwiftUI

/// Mirrors `RoutePreviewView.vue`: poll for the planned route until the base
/// station has one ready, then show it alongside the live flight history.
struct RouteView: View {
    let planeId: PlaneID
    @Environment(ConnectionManager.self) private var connectionManager: ConnectionManager
    @Environment(AppState.self) private var appState

    @State private var plannedRoute: [wire.Waypoint] = []
    @State private var hash: UInt64 = 0
    @State private var pollTask: Task<Void, Never>?
    @State private var routeSettings: SwiftRouteSettings = .standard

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack{
                Button(String(localized: "area.btn.back"), role: .cancel) {
                    withAnimation{
                        appState
                            .planes[planeId]?.wizardStep = [.AREA_SELECTION]
                    }
                }
                .buttonStyle(.borderedProminent)
                InlineWizardProgressBar(wizardStep: .ROUTE_APPROVAL)
                Spacer()
                Button(String(localized: "area.btn.nextStep")) {
                    Task{
                        await submit()
                    }
                }
                .buttonStyle(.borderedProminent)
            }
            .padding(.horizontal)
            
            VStack(alignment: .leading, spacing: 12) {
                CollapsableRouteSettingsView(
                    routeSettings: .constant(routeSettings),
                    availableAlgorithms: appState.planes[planeId]?.availableRouteAlgorithms,
                    readOnly: true
                )
            }
            .padding()
            .background(Color(.secondarySystemBackground))
            .clipShape(RoundedRectangle(cornerRadius: 10))
            .padding(.horizontal)
            
            ZStack {
                RouteMapView(
                    plannedRoute: plannedRoute,
                    flightHistory: appState.planes[planeId]?.flightRoute ?? [],
                    areaPolygon: appState
                        .planes[planeId]?.area?.areaPoints ?? [],
                    basePosition: appState.basePosition,
                    planePosition: appState.planes[planeId]?.position,
                    planeHeading: appState.planes[planeId]?.heading ?? 0
                )
            }
            .frame(minHeight: 400, maxHeight: .infinity)
            .clipShape(RoundedRectangle(cornerRadius: 12))
            .padding(.horizontal)
            
            if plannedRoute.isEmpty {
                HStack {
                    ProgressView()
                    Text(String(localized: "route.waitingForRoute")).foregroundStyle(.secondary)
                }
                .padding(.horizontal)
            }
        }
        .navigationTitle(String(localized: "route.navTitle"))
        .padding(.bottom)
        .connectedToolbar(planeId: planeId)
        .bottomWizardProgressBar(.ROUTE_APPROVAL)
        .onAppear {
            startPolling()
        }
        .onDisappear {
            pollTask?.cancel()
        }
        .onChange(of: appState.planes[planeId]?.plannedRoute, initial: false){
            _,_  in
            if let route = appState.planes[planeId]?.plannedRoute, !route.isEmpty{
                plannedRoute = route
            }
        }
    }

    private func startPolling() {
        pollTask?.cancel()
        pollTask = Task {
            var tries = 0
            while !Task.isCancelled && plannedRoute.isEmpty && tries < 50 {
                let route = await connectionManager.cache.readRoute(planeId)
                if let route, !route.route.isEmpty {
                    plannedRoute = route.route
                    hash = route.routeHash
                    routeSettings = SwiftRouteSettings(settings: route.settings)
                    return
                }
                tries += 1
                try? await Task.sleep(nanoseconds: 1000000000)
            }
        }
    }
    
    private func submit() async {
        let result = await connectionManager.confirmRoute(planeId: planeId, hash: hash)
        if result == .ACCEPTED{
            // Keep the confirmed route on the plane so `FlightView` can show it.
            appState.planes[planeId]?.plannedRoute = plannedRoute
            appState.planes[planeId]?.wizardStep.append(.FLYING)
        }
    }
}

#Preview {
    VStack {
        NavigationStack {
            RouteView(planeId: DEFAULT_PLANE_ID)
        }
    }
    .environment(ConnectionManager())
    .environment(AppState.shared)
}
