import Foundation

/// One of the formats a camera offers.
public struct CameraFormat: Equatable, Sendable {
    public let size: FrameSize
    /// Pictures a second. A camera with fixed rates has a range for each, with equal ends.
    public let rates: [ClosedRange<Double>]
    public let isCompressed: Bool

    public init(size: FrameSize, rates: [ClosedRange<Double>], isCompressed: Bool) {
        self.size = size
        self.rates = rates
        self.isCompressed = isCompressed
    }
}

/// A format, and a rate in one of its ranges.
public struct CameraFormatChoice: Equatable, Sendable {
    public let format: Int
    public let range: Int
    public let rate: Double

    public init(format: Int, range: Int, rate: Double) {
        self.format = format
        self.range = range
        self.rate = rate
    }
}

/// The best format for a frame of this size, by the rules in docs/spec.md, or nil if there is none.
public func bestFormat(of formats: [CameraFormat], for frame: FrameSize) -> CameraFormatChoice? {
    let enough = 29.0, wanted = Double(FrameFeed.framesPerSecond)
    var best: (choice: CameraFormatChoice, rank: [Double])?
    for (index, format) in formats.enumerated() {
        // Every range gives the rate in it that is nearest to 30. One that ends below 29 only counts if there is no other.
        let rates = format.rates.enumerated().map { (range: $0.offset, rate: min(max(wanted, $0.element.lowerBound), $0.element.upperBound)) }
        guard let rate = rates.min(by: { a, b in
            (a.rate < enough ? 1 : 0, abs(a.rate - wanted)) < (b.rate < enough ? 1 : 0, abs(b.rate - wanted))
        }) else { continue }
        let width = Double(format.size.width), height = Double(format.size.height)
        let isLarge = format.size.width >= frame.width && format.size.height >= frame.height
        let isWide = abs(width / height - 16.0 / 9) < 0.02 // 1366x768 and 1920x1088 are meant as 16:9 too
        // The rules in their order; the smallest wins.
        let rank = [
            -min(rate.rate, enough),
            isLarge ? 0 : 1,
            isWide ? 0 : 1,
            isLarge ? width * height : -width * height,
            abs(rate.rate - wanted),
            format.isCompressed ? 1 : 0,
        ]
        if best.map({ rank.lexicographicallyPrecedes($0.rank) }) ?? true {
            best = (CameraFormatChoice(format: index, range: rate.range, rate: rate.rate), rank)
        }
    }
    return best?.choice
}

/// DeskCam's own camera, or that of its test copy: showing it would be a loop. Windows adds " (...)" to the name.
public func isOwnCamera(_ name: String) -> Bool {
    ["DeskCam", "DeskCam test copy"].contains { name == $0 || name.hasPrefix($0 + " (") }
}
