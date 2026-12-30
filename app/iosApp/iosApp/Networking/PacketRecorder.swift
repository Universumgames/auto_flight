//
//  PacketRecorder.swift
//  iosApp
//

import Foundation
@preconcurrency import SharedLogic

/// Records every packet sent to and received from the base station to a plain text log in
/// `Documents/PacketLogs/`. Made to be read as is, e.g. in Console.app or a text editor: a short
/// `#` header, then one line per packet in aligned columns, starting with its sender:
///
///     # SENDER       TIME                     PACKET TYPE                    PACKET (JSON)
///     APP            2026-12-30 14:03:22.123  DATA_REQUEST                   {"timestamp": 0, "type": 7, "id": 2742, "requestedType": 9}
///     PLANE-AB6      2026-12-30 14:03:22.456  SENSOR_UPDATE                  {"timestamp": 1767099802, "type": 2, "id": 2742, …}
///     BASE           2026-12-30 14:03:22.789  SERVO_CALIBRATION              {"timestamp": 0, "type": 9, "id": 2742}
///
/// Senders are `APP` for everything this app sends, `BASE` for packets from the base station
/// itself (`id` is `BASE_ID`, or a header-only "nothing cached" answer to a refresh, which
/// carries the plane's id) and `PLANE-<id in hex>` for packets a plane sent, relayed or cached
/// by the base station. The hex id matches the plane names in the UI. Times are local.
///
/// The CBOR packets are converted to JSON (`CBORJSON`). A refresh request, a single raw byte
/// rather than a packet, is written with the type `REFRESH` as `{"requestedType": "<type>"}`.
/// Fed by `BluetoothManager.onPacket`, owned by `ConnectionManager`. Recording is off at every launch.
@MainActor
@Observable
final class PacketRecorder {
    enum Direction {
        /// Written by this app.
        case sent
        /// Received from the base station.
        case received
    }

    /// Sender column width: fits `PLANE-` and a 32-bit id in hex.
    private nonisolated static let senderWidth = 14
    private nonisolated static let refreshTypeName = "REFRESH"
    private nonisolated static let undecodableTypeName = "UNDECODABLE"

    private(set) var isRecording = false
    private(set) var messageCount = 0
    private(set) var byteCount: Int64 = 0
    /// The file being written, or the last one written, which stays exportable after stopping.
    private(set) var fileURL: URL?

    /// File writes and the CBOR → JSON conversion run here, off the main thread, in order.
    @ObservationIgnored private let queue = DispatchQueue(label: "PacketRecorder", qos: .utility)
    /// Written to on `queue` only; closed there too, after every queued write.
    @ObservationIgnored private var fileHandle: FileHandle?
    /// Bumped by every start, so a write finishing late can't update a newer recording's counters.
    @ObservationIgnored private var session = 0
    /// Packet type names by wire value, for the type column.
    @ObservationIgnored private let typeNames: [UInt64: String]
    /// Packet type column width: fits every name in `typeNames`.
    @ObservationIgnored private let typeWidth: Int

    init() {
        let names = Dictionary(
            wire.PacketType.allCases.map { (UInt64($0.wireValue), $0.logName) },
            uniquingKeysWith: { first, _ in first }
        )
        typeNames = names
        typeWidth = (names.values + [Self.refreshTypeName, Self.undecodableTypeName]).map(\.count).max() ?? 0
    }

    static var logDirectory: URL {
        URL.documentsDirectory.appending(path: "PacketLogs", directoryHint: .isDirectory)
    }

    func start() {
        guard !isRecording else { return }
        let directory = Self.logDirectory
        let url = directory.appending(path: "packets_\(Self.fileNameFormatter.string(from: Date())).log")
        do {
            try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
            guard FileManager.default.createFile(atPath: url.path(percentEncoded: false), contents: nil) else {
                throw CocoaError(.fileWriteUnknown)
            }
            let handle = try FileHandle(forWritingTo: url)
            let header = Data(header(startedAt: Date()).utf8)
            try handle.write(contentsOf: header)
            fileHandle = handle
            byteCount = Int64(header.count)
        } catch {
            Log.packets.error("Could not start packet recording at \(url.path(percentEncoded: false), privacy: .public): \(error.localizedDescription, privacy: .public)")
            return
        }
        session += 1
        fileURL = url
        messageCount = 0
        isRecording = true
        Log.packets.notice("Recording packets to \(url.lastPathComponent, privacy: .public)")
    }

    /// Stops recording once every queued line is written.
    /// - Returns: the finished log file, if there was a recording
    @discardableResult
    func stop() -> URL? {
        guard isRecording else { return fileURL }
        isRecording = false
        if let handle = fileHandle {
            fileHandle = nil
            // The queue is serial: this runs after every write queued before it.
            queue.sync {
                try? handle.synchronize()
                try? handle.close()
            }
        }
        Log.packets.notice("Stopped packet recording after \(self.messageCount) packet(s)")
        return fileURL
    }

    func record(_ direction: Direction, data: Data) {
        guard isRecording, let handle = fileHandle else { return }
        let timestamp = Date()
        let session = session
        let typeNames = typeNames
        let typeWidth = typeWidth
        queue.async { [weak self] in
            let line = Self.line(direction, timestamp: timestamp, data: data, typeNames: typeNames, typeWidth: typeWidth)
            let bytes = Data(line.utf8)
            do {
                try handle.write(contentsOf: bytes)
            } catch {
                Log.packets.error("Writing the packet log failed: \(error.localizedDescription, privacy: .public)")
                return
            }
            Task { @MainActor [weak self] in
                guard let self, self.session == session else { return }
                self.messageCount += 1
                self.byteCount += Int64(bytes.count)
            }
        }
    }

    /// The `#` lines at the top of a log: when it was started and what the columns are.
    private func header(startedAt date: Date) -> String {
        let info = Bundle.main.infoDictionary
        let app = info?["CFBundleDisplayName"] as? String ?? info?["CFBundleName"] as? String ?? "App"
        let version = info?["CFBundleShortVersionString"] as? String ?? "?"
        let build = info?["CFBundleVersion"] as? String ?? "?"
        let zone = TimeZone.current
        let offset = zone.secondsFromGMT(for: date)
        let utcOffset = String(format: "UTC%@%02d:%02d", offset < 0 ? "-" : "+", abs(offset) / 3600, abs(offset) % 3600 / 60)
        let columns = Self.columns(
            sender: "# SENDER",
            time: "TIME".padding(toLength: Self.timestampFormatter.dateFormat.count, withPad: " ", startingAt: 0),
            type: "PACKET TYPE",
            typeWidth: typeWidth,
            json: "PACKET (JSON)"
        )
        return """
        # \(app) \(version) (\(build)) packet log
        # Started \(Self.timestampFormatter.string(from: date)), times are local (\(zone.identifier), \(utcOffset))
        # Senders: APP = this app, BASE = the base station itself, PLANE-<id> = a plane (id in hex)
        \(columns)

        """
    }

    private nonisolated static func line(
        _ direction: Direction,
        timestamp: Date,
        data: Data,
        typeNames: [UInt64: String],
        typeWidth: Int
    ) -> String {
        var sender = direction == .sent ? "APP" : "BASE"
        let type: String
        let json: String
        if data.count == 1 {
            let rawType = data[data.startIndex]
            let requested = rawType == BLEProtocolConstants.refreshAllTypes ? "ALL" : typeNames[UInt64(rawType)] ?? String(rawType)
            type = refreshTypeName
            json = "{\"requestedType\": \"\(requested)\"}"
        } else if let converted = CBORJSON.convert(data, spaced: true) {
            json = converted.json
            let rawType = converted.topLevelUInts["type"]
            type = rawType.map { typeNames[$0] ?? "TYPE-\($0)" } ?? "?"
            // A bare header (timestamp, type, id) is the base station's own "nothing cached" answer.
            if direction == .received, let id = converted.topLevelUInts["id"], id != UInt64(BASE_ID), converted.entryCount != 3 {
                sender = "PLANE-" + String(id, radix: 16, uppercase: true)
            }
        } else {
            type = undecodableTypeName
            json = "{\"hex\": \"\(data.hexEncoded)\"}"
        }
        return columns(sender: sender, time: timestampFormatter.string(from: timestamp), type: type, typeWidth: typeWidth, json: json) + "\n"
    }

    /// One line of aligned columns, separated by two spaces so they stand apart.
    private nonisolated static func columns(sender: String, time: String, type: String, typeWidth: Int, json: String) -> String {
        func pad(_ text: String, _ width: Int) -> String {
            text.padding(toLength: max(width, text.count), withPad: " ", startingAt: 0)
        }
        return "\(pad(sender, senderWidth))  \(time)  \(pad(type, typeWidth))  \(json)"
    }

    private static let fileNameFormatter: DateFormatter = {
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        formatter.dateFormat = "yyyy-MM-dd_HH-mm-ss"
        return formatter
    }()

    /// Local time with milliseconds, e.g. `2026-12-30 14:03:22.123`; the time zone is in the
    /// header. `DateFormatter` is thread safe once configured.
    private nonisolated static let timestampFormatter: DateFormatter = {
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        formatter.dateFormat = "yyyy-MM-dd HH:mm:ss.SSS"
        return formatter
    }()
}
