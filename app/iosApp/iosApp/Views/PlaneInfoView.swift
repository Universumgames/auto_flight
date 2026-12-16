import Charts
import SharedLogic
import SwiftUI

/// `sheet(item:)` needs an `Identifiable` value; `PlaneID` is a bare `UInt32`.
struct PlaneInfoSheetTarget: Identifiable, Hashable {
    let id: PlaneID
}

extension View {
    /// Presents `PlaneInfoView` whenever `AppState.infoSheetPlane` is set. Attached once
    /// at the root `NavigationStack`, so every pushed plane screen can open it by
    /// assigning `appState.infoSheetPlane`.
    func planeInfoSheet(_ appState: AppState) -> some View {
        sheet(item: Binding(
            get: { appState.infoSheetPlane.map(PlaneInfoSheetTarget.init) },
            set: { appState.infoSheetPlane = $0?.id }
        )) { target in
            PlaneInfoView(planeId: target.id)
                .presentationDetents([.medium, .large])
                .presentationDragIndicator(.visible)
        }
    }
}

/// Metadata pane for one plane: identity, live state, component connections and the
/// camera's CNN classifier metadata.
struct PlaneInfoView: View {
    let planeId: PlaneID
    @Environment(AppState.self) private var appState
    @Environment(ConnectionManager.self) private var connectionManager
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            Group {
                if let plane = appState.planes[planeId] {
                    List {
                        planeSection(plane)
                        Section {
                            ConnectionItemList(item: plane.connectionItem, collapsable: false) { _ in
                                EmptyView()
                            }
                        } header: {
                            Text("planeInfo.section.connection")
                        }
                        if let cnn = plane.cnnClassifierInfo {
                            ClassifierSections(cnn: cnn)
                        } else {
                            missingClassifierSection
                        }
                    }
                } else {
                    ContentUnavailableView(
                        String(localized: "planeInfo.missingPlane"),
                        systemImage: "airplane"
                    )
                }
            }
            .navigationTitle(Text("planeInfo.navTitle"))
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button(String(localized: "planeInfo.btn.done")) { dismiss() }
                }
            }
        }
        .task {
            if appState.planes[planeId]?.cnnClassifierInfo == nil {
                connectionManager.requestCNNMetadata(planeId)
            }
        }
    }

    private func planeSection(_ plane: PlaneInfo) -> some View {
        Section {
            LabeledContent("planeInfo.id", value: String(plane.id))
            LabeledContent("planeInfo.flightState", value: String(describing: plane.flightState))
            if let position = plane.position {
                LabeledContent(
                    "planeInfo.position",
                    value: String(format: "%.6f, %.6f", position.latitude, position.longitude)
                )
            } else {
                LabeledContent(
                    "planeInfo.position",
                    value: "INVALID"
                )
            }
            LabeledContent("planeInfo.altitude", value: String(format: "%.1f m", plane.calculatedAltitude))
            LabeledContent("planeInfo.heading", value: String(format: "%.0f°", plane.heading))
            if plane.batteryPercentage >= 0 {
                LabeledContent("planeInfo.battery", value: "\(plane.batteryPercentage) %")
            }
        } header: {
            Text("planeInfo.section.plane")
        }
    }

    private var missingClassifierSection: some View {
        Section {
            Text("planeInfo.cnn.missing")
                .foregroundStyle(.secondary)
            Button(String(localized: "planeInfo.cnn.request")) {
                connectionManager.requestCNNMetadata(planeId)
            }
        } header: {
            Text("planeInfo.section.classifier")
        }
    }
}

/// All sections derived from `wire.CNNClassifierMetadata`.
private struct ClassifierSections: View {
    let cnn: wire.CNNClassifierMetadata

    var body: some View {
        Section {
            LabeledContent("planeInfo.cnn.name", value: cnn.name)
            if let architecture = cnn.architecture {
                LabeledContent("planeInfo.cnn.architecture", value: architecture)
            }
            if let created = cnn.created {
                LabeledContent("planeInfo.cnn.created", value: created)
            }
            LabeledContent("planeInfo.cnn.input", value: "\(cnn.image_size) × \(cnn.image_size) × \(cnn.channels)")
            if cnn.input_range.count == 2 {
                LabeledContent(
                    "planeInfo.cnn.inputRange",
                    value: "[\(format(cnn.input_range[0])), \(format(cnn.input_range[1]))]"
                )
            }
        } header: {
            Text("planeInfo.section.classifier")
        }

        Section {
            ForEach(Array(cnn.labels.enumerated()), id: \.offset) { index, label in
                LabeledContent(label, value: "#\(index)")
            }
        } header: {
            Text("planeInfo.section.labels \(cnn.labels.count)")
        }

        if !cnn.history.isEmpty {
            Section {
                TrainingHistoryView(history: cnn.history)
            } header: {
                Text("planeInfo.section.history")
            }
        }

        if let config = cnn.config {
            Section {
                DisclosureGroup("planeInfo.section.config") {
                    configRows(config)
                }
            }
        }

        if let split = cnn.split {
            Section {
                DisclosureGroup("planeInfo.section.split") {
                    splitRows(split)
                }
            }
        }

        if !cnn.files.isEmpty {
            Section {
                ForEach(cnn.files.sorted(by: { $0.key < $1.key }), id: \.key) { kind, path in
                    LabeledContent(kind, value: path)
                }
            } header: {
                Text("planeInfo.section.files")
            }
        }
    }

    // Field names below are the training config's own identifiers and stay verbatim.

    @ViewBuilder
    private func configRows(_ config: wire.CNNClassifierMetadataConfig) -> some View {
        row("name", config.name)
        if let tag = config.tag { row("tag", tag) }
        if let positive = config.positive_class { row("positive_class", positive) }
        row("data.slug", config.data.slug)
        row("data.split_ratios", config.data.split_ratios.map(format).joined(separator: " / "))
        row("data.split_seed", "\(config.data.split_seed)")
        row("data.cosine_threshold", format(config.data.cosine_threshold))
        row("data.hash_threshold", format(config.data.hash_threshold))
        row("model.architecture", config.model.architecture)
        row("model.image_size", "\(config.model.image_size)")
        row("model.channels", "\(config.model.channels)")
        row("train.epochs", "\(config.train.epochs)")
        row("train.batch_size", "\(config.train.batch_size)")
        row("train.learning_rate", "\(config.train.learning_rate)")
        row("train.early_stopping_patience", "\(config.train.early_stopping_patience)")
        row("train.reduce_lr_patience", "\(config.train.reduce_lr_patience)")
        row("train.reduce_lr_factor", format(config.train.reduce_lr_factor))
        row("quant.calibration_samples", "\(config.quant.calibration_samples)")
        if let seed = config.quant.seed { row("quant.seed", "\(seed)") }
        row("paths.root", config.paths.root)
    }

    @ViewBuilder
    private func splitRows(_ split: wire.CNNClassifierMetadataSplit) -> some View {
        let settings = split.settings
        row("ratios", settings.ratios.map(format).joined(separator: " / "))
        row("seed", "\(settings.seed)")
        row("stratify", settings.stratify ? "true" : "false")
        row("source", settings.source)
        ForEach(split.counts.sorted(by: { $0.key < $1.key }), id: \.key) { splitName, perClass in
            VStack(alignment: .leading, spacing: 2) {
                Text(verbatim: "\(splitName) (\(perClass.values.reduce(0, +)))")
                    .font(.subheadline.bold())
                ForEach(perClass.sorted(by: { $0.key < $1.key }), id: \.key) { label, count in
                    LabeledContent(label, value: "\(count)")
                        .font(.caption)
                }
            }
        }
        let operations = settings.source_history + settings.history
        if !operations.isEmpty {
            ForEach(Array(operations.enumerated()), id: \.offset) { _, op in
                VStack(alignment: .leading, spacing: 2) {
                    Text(verbatim: op.op).font(.subheadline.bold())
                    Text(verbatim: describe(op))
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
            }
        }
    }

    private func row(_ key: String, _ value: String) -> some View {
        LabeledContent(key, value: value)
            .font(.callout)
    }

    private func describe(_ op: wire.CNNDatasetOperation) -> String {
        var parts: [String] = []
        if let filter = op.filter { parts.append("filter=\(filter)") }
        if let threshold = op.threshold { parts.append("threshold=\(format(threshold))") }
        if let hashSize = op.hash_size { parts.append("hash_size=\(hashSize)") }
        if let perClass = op.per_class { parts.append("per_class=\(perClass)") }
        if let split = op.split { parts.append("split=\(split)") }
        if let mapping = op.mapping {
            parts.append(mapping.sorted(by: { $0.key < $1.key }).map { "\($0.key)→\($0.value)" }.joined(separator: ", "))
        }
        if let other = op.other { parts.append("other=\(other)") }
        if let removed = op.removed { parts.append("removed=\(removed)") }
        return parts.joined(separator: " · ")
    }
}

/// Per-epoch training metrics with the final value of each and a chart of one metric.
private struct TrainingHistoryView: View {
    let history: [String: [Float]]
    @State private var selected: String?

    private var metrics: [String] { history.keys.sorted() }

    var body: some View {
        ForEach(metrics, id: \.self) { metric in
            if let last = history[metric]?.last {
                LabeledContent(metric, value: format(last))
                    .font(.callout)
            }
        }
        let metric = selected ?? metrics.first ?? ""
        Picker("planeInfo.history.metric", selection: Binding(
            get: { metric },
            set: { selected = $0 }
        )) {
            ForEach(metrics, id: \.self) { Text(verbatim: $0).tag($0) }
        }
        Chart(Array((history[metric] ?? []).enumerated()), id: \.offset) { epoch, value in
            LineMark(x: .value("Epoch", epoch + 1), y: .value(metric, value))
        }
        .chartXAxisLabel(String(localized: "planeInfo.history.epoch"))
        .frame(height: 160)
    }
}

private func format(_ value: Float) -> String {
    String(format: "%.4g", value)
}

#Preview {
    let state = AppState()
    state.planes[1] = PlaneInfo(id: 1)
    return PlaneInfoView(planeId: 1)
        .environment(state)
        .environment(ConnectionManager())
}
