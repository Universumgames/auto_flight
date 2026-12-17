//
//  SwiftServoCalibration.swift
//  iosApp
//

import SharedLogic

/// Editable counterpart of `wire.ServoCalibration`. All values are raw motor controller
/// commands in [-100, 100]. The setters below keep the invariants the plane checks in
/// `ServoConfigClass::isValid`: min <= neutral <= max, min < max, thrust never reversed.
struct SwiftServoCalibration: Identifiable, Equatable {
    static let commandRange = -100 ... 100

    let type: wire.ControlCommand
    private(set) var min: Int = commandRange.lowerBound
    private(set) var max: Int = commandRange.upperBound
    private(set) var neutral: Int = 0
    var reverse = false

    var id: wire.ControlCommand { type }

    /// The plane rejects a reversed thrust, it would turn "more thrust" into less.
    var canReverse: Bool { type != .THRUST }

    /// Raw value at which the servo is at rest. For thrust that is the lower end of the
    /// range (motor off): 0 is already half throttle.
    var restValue: Int { type == .THRUST ? Self.commandRange.lowerBound : neutral }

    init(type: wire.ControlCommand) {
        self.type = type
    }

    init(calibration: wire.ServoCalibration) {
        type = calibration.type
        min = Int(calibration.min)
        max = Int(calibration.max)
        neutral = Int(calibration.neutral)
        reverse = calibration.reverse
    }

    /// Moves the minimum, stopping below `max` and pushing `neutral` along if needed.
    mutating func setMin(_ value: Int) {
        min = Swift.max(Self.commandRange.lowerBound, Swift.min(value, max - 1))
        neutral = Swift.max(neutral, min)
    }

    /// Moves the maximum, stopping above `min` and pushing `neutral` along if needed.
    mutating func setMax(_ value: Int) {
        max = Swift.min(Self.commandRange.upperBound, Swift.max(value, min + 1))
        neutral = Swift.min(neutral, max)
    }

    mutating func setNeutral(_ value: Int) {
        neutral = Swift.max(min, Swift.min(value, max))
    }

    func toWire() -> wire.ServoCalibration {
        .init(type: type, min: Int32(min), max: Int32(max), neutral: Int32(neutral), reverse: reverse)
    }

    /// Same defaults as `ServoConfigClass::defaultCalibrations` on the plane.
    static var defaults: [SwiftServoCalibration] {
        wire.ControlCommand.allCases.map { SwiftServoCalibration(type: $0) }
    }
}
