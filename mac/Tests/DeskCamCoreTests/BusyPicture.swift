import AppKit
import CoreVideo
@testable import DeskCamCore

/// The picture of the busy window of `bun run measure` (Tests/e2e/busy.swift), drawn without a window: small text
/// that scrolls up, a grainy picture that moves sideways, all of it somewhere else every 5 seconds, and a clock as
/// squares in the top left corner. The same for the same seed.
final class BusyPicture: @unchecked Sendable {
    let size: FrameSize
    private let words: CGImage, cloth: CGImage
    private let lock = NSLock()
    private let composer: Composer

    init(_ size: FrameSize, seed: UInt64) {
        self.size = size
        composer = Composer(size: size)
        var random = Random(state: seed)
        let left = Int((Double(size.width) * 0.62).rounded())
        words = Self.words(left, size.height, &random)
        cloth = Self.cloth(size.width - left, size.height, &random)
    }

    /// As it is at this time, in milliseconds since 1970, which the squares then say. With `shift`, all of it is
    /// somewhere else that many milliseconds earlier. In the form that the app's sender gets from its source.
    func picture(at ms: Int64, shift: Int64 = 0) -> CVPixelBuffer {
        var made: CVPixelBuffer?
        CVPixelBufferCreate(nil, size.width, size.height, kCVPixelFormatType_32BGRA,
                            [kCVPixelBufferIOSurfacePropertiesKey: [:] as CFDictionary] as CFDictionary, &made)
        let surface = made!
        CVPixelBufferLockBaseAddress(surface, [])
        let context = CGContext(data: CVPixelBufferGetBaseAddress(surface), width: size.width, height: size.height, bitsPerComponent: 8,
                                bytesPerRow: CVPixelBufferGetBytesPerRow(surface), space: CGColorSpace(name: CGColorSpace.sRGB)!,
                                bitmapInfo: CGImageAlphaInfo.noneSkipFirst.rawValue | CGBitmapInfo.byteOrder32Little.rawValue)!
        context.interpolationQuality = .none
        let width = CGFloat(size.width), height = CGFloat(size.height), left = CGFloat(words.width)
        let time = Double(ms + shift) / 1000, now = time.truncatingRemainder(dividingBy: 1e6) + (time / 5).rounded(.down) * 1.7
        let up = CGFloat(Int((now * 180).truncatingRemainder(dividingBy: Double(size.height))))
        let aside = CGFloat(Int((now * 120).truncatingRemainder(dividingBy: Double(cloth.width))))
        // This counts y from the bottom.
        context.saveGState()
        context.clip(to: CGRect(x: 0, y: 0, width: left, height: height))
        for y in [up, up - height] { context.draw(words, in: CGRect(x: 0, y: y, width: left, height: height)) }
        context.restoreGState()
        context.saveGState()
        context.clip(to: CGRect(x: left, y: 0, width: width - left, height: height))
        for x in [left - aside, left - aside + width - left] { context.draw(cloth, in: CGRect(x: x, y: 0, width: width - left, height: height)) }
        context.restoreGState()
        let cell = CGFloat(size.width / 80)
        let code = Self.squares(UInt64(ms))
        for i in 0..<48 {
            context.setFillColor(gray: code >> (47 - UInt64(i)) & 1 == 1 ? 1 : 0, alpha: 1)
            context.fill(CGRect(x: CGFloat(i) * cell, y: height - cell, width: cell, height: cell))
        }
        CVPixelBufferUnlockBaseAddress(surface, [])
        return lock.withLock { composer.compose(surface, visible: CGRect(x: 0, y: 0, width: width, height: height))! }
    }

    /// 42 bits of milliseconds, the highest first, and 6 bits to check them: the sum of its groups of 6.
    static func squares(_ time: UInt64) -> UInt64 {
        time << 6 | (0..<7).reduce(UInt64(0)) { $0 + (time >> (6 * UInt64($1)) & 63) } & 63
    }

    /// The time in the squares of a picture, or 0 when they cannot be read.
    static func timeShown(_ picture: CVPixelBuffer) -> Int64 {
        CVPixelBufferLockBaseAddress(picture, .readOnly)
        defer { CVPixelBufferUnlockBaseAddress(picture, .readOnly) }
        let luma = CVPixelBufferGetBaseAddressOfPlane(picture, 0)!.assumingMemoryBound(to: UInt8.self)
        let cell = CVPixelBufferGetWidth(picture) / 80
        let line = cell / 2 * CVPixelBufferGetBytesPerRowOfPlane(picture, 0)
        var code: UInt64 = 0
        for i in 0..<48 {
            let y = luma[line + i * cell + cell / 2]
            if y > 90, y < 160 { return 0 }
            code = code << 1 | (y > 125 ? 1 : 0)
        }
        return squares(code >> 6) == code ? Int64(code >> 6) : 0
    }

    /// The brightness of every fourth pixel of every fourth row: enough to say how far a picture is from another.
    static func sample(_ picture: CVPixelBuffer) -> [UInt8] {
        CVPixelBufferLockBaseAddress(picture, .readOnly)
        defer { CVPixelBufferUnlockBaseAddress(picture, .readOnly) }
        let luma = CVPixelBufferGetBaseAddressOfPlane(picture, 0)!.assumingMemoryBound(to: UInt8.self)
        let row = CVPixelBufferGetBytesPerRowOfPlane(picture, 0), width = CVPixelBufferGetWidth(picture), height = CVPixelBufferGetHeight(picture)
        var out = [UInt8]()
        out.reserveCapacity(width * height / 16)
        for y in stride(from: 0, to: height, by: 4) {
            for x in stride(from: 0, to: width, by: 4) { out.append(luma[y * row + x]) }
        }
        return out
    }

    /// How far the brightness of a pixel is from what was drawn, on average. The words are thin lines, so a picture
    /// that is coarse is far off wherever there is text.
    static func blur(_ drawn: [UInt8], _ shown: [UInt8]) -> Double {
        var sum = 0
        for i in 0..<min(drawn.count, shown.count) { sum += abs(Int(drawn[i]) - Int(shown[i])) }
        return Double(sum) / Double(max(1, drawn.count))
    }

    private struct Random: RandomNumberGenerator {
        var state: UInt64
        mutating func next() -> UInt64 {
            state &+= 0x9E37_79B9_7F4A_7C15
            var z = state
            z = (z ^ z >> 30) &* 0xBF58_476D_1CE4_E5B9
            z = (z ^ z >> 27) &* 0x94D0_49BB_1331_11EB
            return z ^ z >> 31
        }
    }

    /// Small coloured text, as in an editor.
    private static func words(_ width: Int, _ height: Int, _ random: inout Random) -> CGImage {
        let some = ["let", "frame", "if", "return", "decoder", "=", "size.width", "+", "func", "0x47653", "queue", "{", "}", "await",
                    "// why", "\"text\"", "guard", "->", "picture", "[i]"]
        let colours: [NSColor] = [.white, .systemTeal, .systemPink, .systemYellow, .systemGreen, .lightGray]
        let font = NSFont.monospacedSystemFont(ofSize: 12, weight: .regular)
        return draw(width, height) { _ in
            NSColor(srgbRed: 0.11, green: 0.12, blue: 0.15, alpha: 1).setFill()
            NSRect(x: 0, y: 0, width: width, height: height).fill()
            for y in stride(from: 0, to: height - 15, by: 16) {
                var x = CGFloat(8 + 24 * Int.random(in: 0..<5, using: &random))
                while x < CGFloat(width) {
                    let word = NSAttributedString(string: some.randomElement(using: &random)! + " ",
                                                  attributes: [.font: font, .foregroundColor: colours.randomElement(using: &random)!])
                    word.draw(at: NSPoint(x: x, y: CGFloat(y)))
                    x += word.size().width
                }
            }
        }
    }

    /// Soft colours with fine grain over them, as in a photo.
    private static func cloth(_ width: Int, _ height: Int, _ random: inout Random) -> CGImage {
        draw(width, height) { context in
            let pixels = context.data!.assumingMemoryBound(to: UInt8.self)
            for y in 0..<height {
                for x in 0..<width {
                    let a = Double(x) / Double(width) * 2 * .pi, b = Double(y) / Double(height) * 2 * .pi
                    let grain = Double.random(in: -14...14, using: &random)
                    for i in 0..<3 {
                        let phase = Double(i) * 2.1
                        let v = 128 + 60 * sin(3 * a + phase + 2 * sin(2 * b)) + 30 * sin(11 * a + 7 * b + phase) + grain
                        pixels[y * context.bytesPerRow + x * 4 + i] = UInt8(min(max(v, 0), 255))
                    }
                }
            }
        }
    }

    private static func draw(_ width: Int, _ height: Int, _ body: (CGContext) -> Void) -> CGImage {
        let context = CGContext(data: nil, width: width, height: height, bitsPerComponent: 8, bytesPerRow: width * 4,
                                space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue)!
        let before = NSGraphicsContext.current
        NSGraphicsContext.current = NSGraphicsContext(cgContext: context, flipped: false)
        body(context)
        NSGraphicsContext.current = before
        return context.makeImage()!
    }
}
