//
//  ServoCalibrationView.swift
//  iosApp
//

import SharedLogic
import SwiftUI

/// Sheet to calibrate every servo of one plane (`wire.ServoCalibrationPacket`).
///
/// Edits stay local until "Save". With test mode on, the plane stops steering and moves its
/// servos to `testValues` instead. Test mode always ends when the sheet closes.
struct ServoCalibrationView: View {
    let planeId: PlaneID

    @Environment(ConnectionManager.self) private var connectionManager: ConnectionManager
    @Environment(AppState.self) private var appState
    @Environment(\.dismiss) private var dismiss
    @Environment(\.scenePhase) private var scenePhase

    @State private var calibrations = SwiftServoCalibration.defaults
    /// Set by the first user edit, from then on incoming packets no longer replace the values.
    @State private var edited = false
    @State private var testing = false
    @State private var testValues: [wire.ControlCommand: Int] = [:]
    @State private var pendingTest: Task<Void, Never>?
    @State private var saving = false
    @State private var sendFailed = false
    @State private var saveUnconfirmed = false

    /// The calibration last reported by or saved to the plane, nil if unknown.
    private var known: [SwiftServoCalibration]? { appState.planes[planeId]?.servoCalibrations }

    /// The plane ignores calibration packets while flying.
    private var isFlying: Bool { appState.planes[planeId]?.flightState == .FLYING }

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    Toggle("servo.testMode", isOn: Binding(
                        get: { testing },
                        set: { $0 ? startTesting() : stopTesting() }
                    ))
                } footer: {
                    VStack(alignment: .leading, spacing: 8) {
                        Text("servo.testMode.description")
                        Label("servo.testMode.warning", systemImage: "exclamationmark.triangle.fill")
                            .foregroundStyle(.orange)
                        if isFlying {
                            Text("servo.flying")
                        } else if known == nil {
                            Text("servo.unknownCalibration")
                        }
                    }
                }

                ForEach($calibrations) { $calibration in
                    servoSection($calibration)
                }

                Section {
                    Button("servo.btn.reset", role: .destructive) {
                        edited = true
                        calibrations = SwiftServoCalibration.defaults
                    }
                }
            }
            .disabled(isFlying || saving)
            .navigationTitle(Text("servo.navTitle"))
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("servo.btn.cancel") { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button("servo.btn.save") { save() }
                        .disabled(isFlying || saving)
                }
            }
            .alert("servo.sendFailed", isPresented: $sendFailed) {}
            .alert("servo.saveUnconfirmed", isPresented: $saveUnconfirmed) {}
        }
        .task {
            adoptKnownCalibration()
            connectionManager.requestServoCalibration(planeId)
        }
        .onChange(of: known) { adoptKnownCalibration() }
        .onChange(of: scenePhase) {
            if scenePhase == .background { stopTesting() }
        }
        .onDisappear { stopTesting() }
    }

    private func servoSection(_ calibration: Binding<SwiftServoCalibration>) -> some View {
        let servo = calibration.wrappedValue
        return Section {
            CommandSlider(label: "servo.min", value: servo.min) {
                edit(calibration, $0) { $0.setMin($1) }
            } onCommit: { follow(calibration.wrappedValue, \.min) }
            CommandSlider(label: "servo.neutral", value: servo.neutral) {
                edit(calibration, $0) { $0.setNeutral($1) }
            } onCommit: { follow(calibration.wrappedValue, \.neutral) }
            CommandSlider(label: "servo.max", value: servo.max) {
                edit(calibration, $0) { $0.setMax($1) }
            } onCommit: { follow(calibration.wrappedValue, \.max) }
            if servo.canReverse {
                Toggle("servo.reverse", isOn: Binding(
                    get: { servo.reverse },
                    set: { edited = true; calibration.wrappedValue.reverse = $0 }
                ))
            }
            if testing {
                CommandSlider(label: "servo.testValue", value: testValue(servo)) {
                    testValues[servo.type] = $0
                } onCommit: { scheduleTest() }
                .tint(.orange)
            }
        } header: {
            Text(servo.type.displayName)
        }
    }

    private func edit(
        _ calibration: Binding<SwiftServoCalibration>,
        _ value: Int,
        _ change: (inout SwiftServoCalibration, Int) -> Void
    ) {
        edited = true
        change(&calibration.wrappedValue, value)
    }

    private func adoptKnownCalibration() {
        guard !edited, let known else { return }
        calibrations = known
    }

    // MARK: - Test mode

    private func testValue(_ servo: SwiftServoCalibration) -> Int {
        testValues[servo.type] ?? servo.restValue
    }

    /// Moves the servo to the limit that was just edited, so its effect is visible on the plane.
    /// Not for thrust: editing a limit must never start the motor.
    private func follow(_ servo: SwiftServoCalibration, _ limit: KeyPath<SwiftServoCalibration, Int>) {
        guard testing, servo.type != .THRUST else { return }
        testValues[servo.type] = servo[keyPath: limit]
        scheduleTest()
    }

    private func startTesting() {
        testing = true
        testValues = [:]
        scheduleTest()
    }

    /// Sends the test values once they stop changing, a held stepper would flood the LoRa link.
    private func scheduleTest() {
        pendingTest?.cancel()
        pendingTest = Task {
            try? await Task.sleep(for: .milliseconds(250))
            guard !Task.isCancelled, testing else { return }
            // Test values are raw, so the edited calibration isn't needed on the plane before
            // saving. Send the known one to leave the plane's calibration unchanged.
            let sent = await connectionManager.sendServoCalibration(
                planeId: planeId,
                calibrations: known ?? calibrations,
                testValues: calibrations.map(testValue)
            )
            if !sent { sendFailed = true }
        }
    }

    private func stopTesting() {
        guard testing else { return }
        testing = false
        pendingTest?.cancel()
        // Without a known calibration there is nothing to restore, an empty list only ends test mode.
        let calibrations = known ?? []
        Task {
            let sent = await connectionManager.sendServoCalibration(planeId: planeId, calibrations: calibrations)
            if !sent { sendFailed = true }
        }
    }

    // MARK: - Saving

    private func save() {
        pendingTest?.cancel()
        saving = true
        Task {
            // Also ends test mode, even if the plane never confirms the save
            let confirmed = await connectionManager.saveServoCalibration(
                planeId: planeId,
                calibrations: calibrations
            )
            saving = false
            testing = false
            guard confirmed else {
                // Stay open with the edits, so saving can be retried
                saveUnconfirmed = true
                return
            }
            appState.planes[planeId]?.servoCalibrations = calibrations
            dismiss()
        }
    }
}

/// Slider plus stepper for one raw command value. `onCommit` fires when an adjustment is finished.
private struct CommandSlider: View {
    let label: LocalizedStringKey
    let value: Int
    let onChange: (Int) -> Void
    let onCommit: () -> Void

    private let range = SwiftServoCalibration.commandRange

    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            Stepper {
                LabeledContent(label) {
                    Text(verbatim: "\(value)").monospacedDigit()
                }
            } onIncrement: {
                step(1)
            } onDecrement: {
                step(-1)
            }
            Slider(
                value: Binding(get: { Double(value) }, set: { onChange(Int($0.rounded())) }),
                in: Double(range.lowerBound) ... Double(range.upperBound)
            ) {
                Text(label)
            } onEditingChanged: { editing in
                if !editing { onCommit() }
            }
        }
    }

    private func step(_ delta: Int) {
        let next = value + delta
        guard range.contains(next) else { return }
        onChange(next)
        onCommit()
    }
}

private extension wire.ControlCommand {
    var displayName: LocalizedStringKey {
        switch self {
        case .THRUST: "servo.command.thrust"
        case .PITCH: "servo.command.pitch"
        case .RUDDER: "servo.command.rudder"
        case .AILERON_DIFF: "servo.command.aileronDiff"
        }
    }
}

#Preview {
    ServoCalibrationView(planeId: DEFAULT_PLANE_ID)
        .environment(AppState.preview)
        .environment(ConnectionManager())
}
