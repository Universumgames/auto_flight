import SwiftUI
import SharedLogic

private struct ConnectedToolbar: ViewModifier {
    let planeId: PlaneID?
    @Environment(AppState.self) private var appState

    func body(content: Content) -> some View {
        content
            .toolbar {
                ToolbarItem(placement: .topBarTrailing) {
                    PacketRecordingButton()
                }
                ToolbarItem(placement: .topBarTrailing) {
                    ConnectionStatusButton(planeId: planeId)
                }
                ToolbarItem(placement: .topBarTrailing) {
                    if let planeId {
                        Button {
                            appState.infoSheetPlane = planeId
                        } label: {
                            Label(String(localized: "planeInfo.btn.open"), systemImage: "info.circle")
                        }
                    }
                }
                ToolbarItem(placement: .topBarLeading) {
                    BaseDisconnectButton()
                }
            }
    }
}

extension View {
    func connectedToolbar(planeId: PlaneID?) -> some View {
        modifier(ConnectedToolbar(planeId: planeId))
    }
}
