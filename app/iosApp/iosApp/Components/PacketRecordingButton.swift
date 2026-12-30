import SwiftUI
import UIKit

/// Toolbar button for `PacketRecorder`: shows whether packets are being recorded and pops over
/// the controls (start / stop, message count, log size, export). Stopping opens the share
/// sheet for the finished log right away.
///
/// When the iPad app runs on a Mac, starting a recording also opens the log in the Mac's
/// default app for `.log` files, normally Console.app, which follows the file as it grows. An
/// iPad app can't name the app to open it with (that needs AppKit's `NSWorkspace`). If macOS
/// refuses, the popover shows the file's path and a Terminal command to open it instead.
struct PacketRecordingButton: View {
    @Environment(ConnectionManager.self) private var connectionManager
    @State private var showPopover = false
    @State private var shareFile: ShareFile?
    /// The log macOS refused to open, see `openOnMac(_:)`.
    @State private var openFailedURL: URL?

    private let isMac = ProcessInfo.processInfo.isiOSAppOnMac

    private var recorder: PacketRecorder { connectionManager.recorder }

    var body: some View {
        Button {
            showPopover = true
        } label: {
            HStack(spacing: 4) {
                Image(systemName: recorder.isRecording ? "record.circle.fill" : "record.circle")
                    .foregroundStyle(recorder.isRecording ? .red : .secondary)
                    .symbolEffect(.pulse, isActive: recorder.isRecording)
                if recorder.isRecording {
                    Text(recorder.messageCount, format: .number)
                        .font(.caption.monospacedDigit())
                        .foregroundStyle(.red)
                }
            }
            .accessibilityLabel(String(localized: "recording.btn.label"))
        }
        .popover(isPresented: $showPopover) {
            popoverContent
                .padding()
                .frame(minWidth: 260)
                .presentationCompactAdaptation(.popover)
        }
        .sheet(item: $shareFile) { file in
            ActivityView(items: [file.url])
                .presentationDetents([.medium, .large])
        }
    }

    private var popoverContent: some View {
        VStack(alignment: .leading, spacing: 12) {
            Label(
                String(localized: recorder.isRecording ? "recording.status.active" : "recording.status.inactive"),
                systemImage: recorder.isRecording ? "record.circle.fill" : "record.circle"
            )
            .font(.headline)
            .foregroundStyle(recorder.isRecording ? .red : .primary)

            if let url = recorder.fileURL {
                LabeledContent(String(localized: "recording.messages"), value: recorder.messageCount, format: .number)
                LabeledContent(String(localized: "recording.size")) {
                    Text(ByteCountFormatter.string(fromByteCount: recorder.byteCount, countStyle: .file))
                }
                Text(url.lastPathComponent)
                    .font(.caption.monospaced())
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
                    .truncationMode(.middle)
            }

            if recorder.isRecording {
                Button(role: .destructive) {
                    share(recorder.stop())
                } label: {
                    Label(String(localized: "recording.btn.stop"), systemImage: "stop.circle")
                }
            } else {
                Button {
                    recorder.start()
                    if isMac, recorder.isRecording, let url = recorder.fileURL {
                        openOnMac(url)
                    }
                } label: {
                    Label(String(localized: "recording.btn.start"), systemImage: "record.circle")
                }
            }

            Button {
                share(recorder.fileURL)
            } label: {
                Label(String(localized: "recording.btn.export"), systemImage: "square.and.arrow.up")
            }
            .disabled(recorder.fileURL == nil)

            if isMac, let url = recorder.fileURL {
                Button {
                    openOnMac(url)
                } label: {
                    Label(String(localized: "recording.btn.openConsole"), systemImage: "doc.text.magnifyingglass")
                }
                if openFailedURL == url {
                    openFailedHint(url)
                }
            }
        }
    }

    /// Path and Terminal command for a log macOS refused to open.
    private func openFailedHint(_ url: URL) -> some View {
        let path = url.path(percentEncoded: false)
        return VStack(alignment: .leading, spacing: 6) {
            Text(String(localized: "recording.openFailed"))
                .font(.caption)
                .foregroundStyle(.secondary)
            Text(path)
                .font(.caption2.monospaced())
                .textSelection(.enabled)
            Button {
                UIPasteboard.general.string = "open -a Console \"\(path)\""
            } label: {
                Label(String(localized: "recording.btn.copyCommand"), systemImage: "doc.on.doc")
            }
            .font(.caption)
        }
    }

    /// Opens `url` in the Mac's default app for `.log` files (Console.app unless changed).
    private func openOnMac(_ url: URL) {
        UIApplication.shared.open(url) { success in
            if success {
                openFailedURL = nil
            } else {
                Log.packets.warning("macOS refused to open the packet log \(url.path(percentEncoded: false), privacy: .public)")
                openFailedURL = url
            }
        }
    }

    /// Closes the popover, then presents the share sheet for `url`.
    private func share(_ url: URL?) {
        showPopover = false
        guard let url else { return }
        // Let the popover finish dismissing before the sheet presents.
        Task {
            try? await Task.sleep(for: .milliseconds(350))
            shareFile = ShareFile(url: url)
        }
    }
}

private struct ShareFile: Identifiable {
    let url: URL
    var id: URL { url }
}

/// `UIActivityViewController` for SwiftUI: unlike `ShareLink` it can be presented from code.
private struct ActivityView: UIViewControllerRepresentable {
    let items: [Any]

    func makeUIViewController(context: Context) -> UIActivityViewController {
        UIActivityViewController(activityItems: items, applicationActivities: nil)
    }

    func updateUIViewController(_ uiViewController: UIActivityViewController, context: Context) {}
}

#Preview {
    PacketRecordingButton()
        .environment(ConnectionManager())
}
