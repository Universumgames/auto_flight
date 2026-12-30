import SharedLogic
import SwiftUI

struct AreaView: View {
    let planeId: PlaneID

    @Environment(ConnectionManager.self) private var connectionManager: ConnectionManager
    @Environment(AppState.self) private var appState

    @State private var polygon: [Coordinate] = []
    @State private var routeSettings: SwiftRouteSettings = .standard
    @State private var loading = false
    @State private var showServoCalibration = false

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack{
                InlineWizardProgressBar(wizardStep: .AREA_SELECTION)
                Spacer()
                Button(String(localized: "area.btn.nextStep")) {
                    submit()
                }
                .buttonStyle(.borderedProminent)
                .disabled(polygon.count < 3 || loading)
            }
            .padding(.horizontal)

            VStack(alignment: .leading, spacing: 12) {
                Text(String(localized: "area.instructions")).font(.subheadline).foregroundStyle(.secondary)
                CollapsableRouteSettingsView(
                    routeSettings: $routeSettings,
                    availableAlgorithms: appState.planes[planeId]?.availableRouteAlgorithms,
                    readOnly: false
                )
                Button {
                    showServoCalibration = true
                } label: {
                    HStack {
                        Text("area.btn.servoCalibration")
                        Spacer()
                        Image(systemName: "slider.horizontal.3")
                            .foregroundStyle(.secondary)
                    }
                    .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
            }
            .padding()
            .background(Color(.secondarySystemBackground))
            .clipShape(RoundedRectangle(cornerRadius: 10))
            .padding(.horizontal)

            ZStack {
                PolygonMapView(
                    polygon: $polygon,
                    basePosition: appState.basePosition,
                    planePosition: appState.planes[planeId]?.position,
                    planeHeading: appState.planes[planeId]?.heading
                )

                if loading {
                    ProgressView().padding().background(.thinMaterial).clipShape(RoundedRectangle(cornerRadius: 12))
                }
            }
            .clipShape(RoundedRectangle(cornerRadius: 12))
            .padding(.horizontal)
        }
        .navigationTitle(String(localized: "area.navTitle"))
        .navigationBarTitleDisplayMode(.inline)
        .padding(.bottom)
        .connectedToolbar(planeId: planeId)
        .bottomWizardProgressBar(.AREA_SELECTION)
        .sheet(isPresented: $showServoCalibration) {
            ServoCalibrationView(planeId: planeId)
        }
        .task {
            loading = true
            let areaDefinition = await connectionManager.cache.readArea(planeId)
            if let areaDefinition {
                polygon = areaDefinition.shape
            }
            connectionManager.requestArea(planeId)
            loading = false
        }
    }

    private func submit() {
        guard !polygon.isEmpty, !loading else { return }
        loading = true
        connectionManager
            .submitArea(
                planeId: planeId,
                polygon: polygon,
                routeSettings: routeSettings.toWire()
            ) { result in
                loading = false
                if result == .ACCEPTED {
                    appState
                        .planes[planeId]?.area = AreaData(
                            areaPoints: polygon,
                            settings: routeSettings.toWire()
                        )
                    appState.planes[planeId]?.advanceWizard(to: .ROUTE_APPROVAL)
                }
            }
    }
}

#Preview {
    VStack {
        NavigationStack {
            AreaView(planeId: DEFAULT_PLANE_ID)
        }
    }
    .environment(AppState.shared)
    .environment(ConnectionManager())
}
