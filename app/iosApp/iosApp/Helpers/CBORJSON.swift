//
//  CBORJSON.swift
//  iosApp
//

import Foundation

/// Converts CBOR (as the firmware's nlohmann encoder writes packets) to a JSON string, for the
/// human readable packet log (`PacketRecorder`). Generic on purpose: it needs no knowledge of
/// the packet types, so packets this app can't decode yet are still logged in full.
///
/// Map keys keep their wire order. Byte strings become hex strings, tags are dropped (their
/// content is kept), `undefined` and non-finite floats become `null`, and map keys that aren't
/// text are written as their JSON text, since JSON keys must be strings.
enum CBORJSON {
    /// The JSON text of the single CBOR item in `data`, or nil if `data` isn't exactly one
    /// well-formed CBOR item.
    /// - Parameter spaced: a space after every `:` and `,`, easier to read in a log
    static func jsonString(from data: Data, spaced: Bool = false) -> String? {
        convert(data, spaced: spaced)?.json
    }

    /// Converts `data` like `jsonString(from:)` and also returns what the packet log needs to
    /// know about a top-level map: its entries whose value is an unsigned integer (such as
    /// `id` and `type`) and its number of entries.
    static func convert(_ data: Data, spaced: Bool = false) -> (json: String, topLevelUInts: [String: UInt64], entryCount: Int?)? {
        var reader = Reader(bytes: [UInt8](data), spaced: spaced)
        var out = ""
        do {
            try reader.item(into: &out)
        } catch {
            return nil
        }
        guard reader.isAtEnd else { return nil }
        return (out, reader.topLevelUInts, reader.topLevelEntryCount)
    }

    private enum DecodeError: Error {
        case truncated
        case invalid
        case tooDeep
    }

    private struct Reader {
        let bytes: [UInt8]
        let spaced: Bool
        var pos = 0
        var depth = 0
        /// The entries of a top-level map whose value is an unsigned integer.
        var topLevelUInts: [String: UInt64] = [:]
        /// The number of entries of a top-level map.
        var topLevelEntryCount: Int?

        private var separator: String { spaced ? ", " : "," }

        /// Guards against stack overflow on hostile input; real packets nest a few levels.
        private static let maxDepth = 64

        var isAtEnd: Bool { pos == bytes.count }

        private mutating func byte() throws -> UInt8 {
            guard pos < bytes.count else { throw DecodeError.truncated }
            defer { pos += 1 }
            return bytes[pos]
        }

        private mutating func take(_ count: Int) throws -> ArraySlice<UInt8> {
            guard count >= 0, count <= bytes.count - pos else { throw DecodeError.truncated }
            defer { pos += count }
            return bytes[pos ..< pos + count]
        }

        private mutating func uint(_ count: Int) throws -> UInt64 {
            try take(count).reduce(0) { $0 << 8 | UInt64($1) }
        }

        /// The argument of an initial byte; nil for the indefinite-length marker (31).
        private mutating func argument(_ info: UInt8) throws -> UInt64? {
            switch info {
            case 0 ..< 24: return UInt64(info)
            case 24: return try uint(1)
            case 25: return try uint(2)
            case 26: return try uint(4)
            case 27: return try uint(8)
            case 31: return nil
            default: throw DecodeError.invalid
            }
        }

        private mutating func length(_ info: UInt8) throws -> Int? {
            guard let value = try argument(info) else { return nil }
            guard value <= UInt64(bytes.count - pos) else { throw DecodeError.truncated }
            return Int(value)
        }

        /// Consumes the "break" stop code if it is next.
        private mutating func consumeBreak() throws -> Bool {
            guard pos < bytes.count else { throw DecodeError.truncated }
            if bytes[pos] == 0xFF {
                pos += 1
                return true
            }
            return false
        }

        mutating func item(into out: inout String) throws {
            depth += 1
            defer { depth -= 1 }
            guard depth <= Self.maxDepth else { throw DecodeError.tooDeep }

            let initial = try byte()
            let major = initial >> 5
            let info = initial & 0x1F
            switch major {
            case 0:
                guard let value = try argument(info) else { throw DecodeError.invalid }
                out += String(value)
            case 1:
                guard let value = try argument(info) else { throw DecodeError.invalid }
                // -1 - value, which may not fit an Int64.
                out += value < UInt64(Int64.max) ? String(-1 - Int64(value)) : negativeBig(value)
            case 2:
                out += "\"" + (try byteString(info)).hexEncoded + "\""
            case 3:
                appendEscaped(try textString(info), to: &out)
            case 4:
                out += "["
                var first = true
                if let count = try length(info) {
                    for _ in 0 ..< count {
                        if !first { out += separator }
                        first = false
                        try item(into: &out)
                    }
                } else {
                    while try !consumeBreak() {
                        if !first { out += separator }
                        first = false
                        try item(into: &out)
                    }
                }
                out += "]"
            case 5:
                out += "{"
                var entries = 0
                if let count = try length(info) {
                    for _ in 0 ..< count {
                        if entries > 0 { out += separator }
                        entries += 1
                        try entry(into: &out)
                    }
                } else {
                    while try !consumeBreak() {
                        if entries > 0 { out += separator }
                        entries += 1
                        try entry(into: &out)
                    }
                }
                out += "}"
                if depth == 1 { topLevelEntryCount = entries }
            case 6:
                guard try argument(info) != nil else { throw DecodeError.invalid }
                try item(into: &out)
            default:
                try simple(info, into: &out)
            }
        }

        private func negativeBig(_ value: UInt64) -> String {
            // -1 - value for value >= Int64.max, which overflows Int64: add the 1 in decimal text.
            var digits = Array(String(value))
            var index = digits.count - 1
            while index >= 0 {
                if digits[index] == "9" {
                    digits[index] = "0"
                    index -= 1
                } else {
                    digits[index] = Character(String(digits[index].wholeNumberValue! + 1))
                    break
                }
            }
            return "-" + (index < 0 ? "1" : "") + String(digits)
        }

        private mutating func entry(into out: inout String) throws {
            // JSON keys must be strings: text keys are used as they are, anything else as its JSON text.
            if pos < bytes.count, bytes[pos] >> 5 == 3 {
                let info = try byte() & 0x1F
                let key = try textString(info)
                appendEscaped(key, to: &out)
                if depth == 1, pos < bytes.count, bytes[pos] >> 5 == 0 {
                    var probe = self
                    topLevelUInts[key] = try probe.argument(probe.byte() & 0x1F)
                }
            } else {
                var key = ""
                try item(into: &key)
                appendEscaped(key, to: &out)
            }
            out += spaced ? ": " : ":"
            try item(into: &out)
        }

        private mutating func byteString(_ info: UInt8) throws -> Data {
            if let count = try length(info) {
                return Data(try take(count))
            }
            var data = Data()
            while try !consumeBreak() {
                let initial = try byte()
                guard initial >> 5 == 2, let count = try length(initial & 0x1F) else { throw DecodeError.invalid }
                data.append(contentsOf: try take(count))
            }
            return data
        }

        private mutating func textString(_ info: UInt8) throws -> String {
            if let count = try length(info) {
                return String(decoding: try take(count), as: UTF8.self)
            }
            var text = ""
            while try !consumeBreak() {
                let initial = try byte()
                guard initial >> 5 == 3, let count = try length(initial & 0x1F) else { throw DecodeError.invalid }
                text += String(decoding: try take(count), as: UTF8.self)
            }
            return text
        }

        private mutating func simple(_ info: UInt8, into out: inout String) throws {
            switch info {
            case 20: out += "false"
            case 21: out += "true"
            case 22, 23: out += "null"
            case 24: _ = try byte(); out += "null"
            case 25: appendNumber(Double(Float16(bitPattern: UInt16(try uint(2)))), to: &out)
            case 26: appendNumber(Double(Float(bitPattern: UInt32(try uint(4)))), to: &out)
            case 27: appendNumber(Double(bitPattern: try uint(8)), to: &out)
            case 0 ..< 20: out += "null"
            default: throw DecodeError.invalid
            }
        }

        private func appendNumber(_ value: Double, to out: inout String) {
            guard value.isFinite else {
                out += "null"
                return
            }
            // Whole numbers without ".0" read like the firmware's JSON; Swift's description is
            // the shortest text that round-trips, so floats aren't padded with noise digits.
            if value == value.rounded(), abs(value) < 1e15 {
                out += String(Int64(value))
            } else {
                out += String(value)
            }
        }

        private func appendEscaped(_ text: String, to out: inout String) {
            out += "\""
            for scalar in text.unicodeScalars {
                switch scalar {
                case "\"": out += "\\\""
                case "\\": out += "\\\\"
                case "\n": out += "\\n"
                case "\r": out += "\\r"
                case "\t": out += "\\t"
                case _ where scalar.value < 0x20:
                    out += String(format: "\\u%04x", scalar.value)
                default:
                    out.unicodeScalars.append(scalar)
                }
            }
            out += "\""
        }
    }
}
