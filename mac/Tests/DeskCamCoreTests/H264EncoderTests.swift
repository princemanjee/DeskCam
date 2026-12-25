import CoreVideo
import Foundation
import Testing
import TestReceiver
@testable import DeskCamCore

/// A picture of one grey, with noise over it when it should be hard to compress.
func picture(_ size: FrameSize, luma: UInt8, noise: Bool = false) -> CVPixelBuffer {
    var made: CVPixelBuffer?
    CVPixelBufferCreate(nil, size.width, size.height, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
                        [kCVPixelBufferIOSurfacePropertiesKey: [:] as CFDictionary] as CFDictionary, &made)
    let buffer = made!
    CVPixelBufferLockBaseAddress(buffer, [])
    defer { CVPixelBufferUnlockBaseAddress(buffer, []) }
    let y = CVPixelBufferGetBaseAddressOfPlane(buffer, 0)!
    let bytes = CVPixelBufferGetBytesPerRowOfPlane(buffer, 0) * size.height
    memset(y, Int32(luma), bytes)
    if noise {
        // Blocks, because an encoder short of bits leaves out noise that is finer.
        let row = CVPixelBufferGetBytesPerRowOfPlane(buffer, 0)
        for top in stride(from: 0, to: size.height, by: 8) {
            for left in stride(from: 0, to: size.width, by: 8) { memset(y + top * row + left, Int32.random(in: 20...230), 8) }
            for line in 1..<8 { memcpy(y + (top + line) * row, y + top * row, row) }
        }
    }
    memset(CVPixelBufferGetBaseAddressOfPlane(buffer, 1)!, 128, CVPixelBufferGetBytesPerRowOfPlane(buffer, 1) * size.height / 2)
    return buffer
}

func middle(_ buffer: CVPixelBuffer) -> Int {
    CVPixelBufferLockBaseAddress(buffer, .readOnly)
    defer { CVPixelBufferUnlockBaseAddress(buffer, .readOnly) }
    let y = CVPixelBufferGetBaseAddressOfPlane(buffer, 0)!.assumingMemoryBound(to: UInt8.self)
    return Int(y[CVPixelBufferGetHeight(buffer) / 2 * CVPixelBufferGetBytesPerRowOfPlane(buffer, 0) + CVPixelBufferGetWidth(buffer) / 2])
}

@Suite(.fewEncoders) struct H264EncoderTests {
    /// The checks a receiver makes, and the pictures come back in the order they went in.
    @Test(arguments: [FrameSize.hd720, .hd1080])
    func whatItMakesFollowsTheProtocol(_ size: FrameSize) async throws {
        let encoder = try H264Encoder(size: size, bitRate: 8_000_000)
        let decoder = H264Decoder()
        var reader = FeedReader(side: .receiver)
        reader.add(FeedMessage.hello.bytes)
        _ = try reader.next()
        for i in 0..<12 {
            let luma = UInt8(60 + i * 10)
            let frame = try await withCheckedThrowingContinuation { done in
                encoder.encode(picture(size, luma: luma), time: UInt64(1000 + i * 33_333), asKey: i == 0 || i == 7) { done.resume(with: $0) }
            }
            let made = try #require(frame, "one frame in, one frame out")
            #expect(made.isKey == (i == 0 || i == 7))
            reader.add(FeedMessage.frame(made).bytes)
            guard case .frame(let read)? = try reader.next() else { throw FeedReader.Refused.wrongMessage }
            #expect(read.time == UInt64(1000 + i * 33_333) && read.size == size)
            let shown = try decoder.decode(read)
            #expect(CVPixelBufferGetWidth(shown) == size.width && CVPixelBufferGetHeight(shown) == size.height)
            #expect(abs(middle(shown) - Int(luma)) <= 3)
        }
    }

    /// The decoder is only for tests, but if it were wrong they would prove nothing.
    @Test func theDecoderShowsTheSamplesAsDescribed() throws {
        for (file, lumas) in [("720p", [138, 138]), ("1080p", [118]), ("second-key-frame", [138, 118])] {
            var reader = FeedReader(side: .receiver)
            reader.add(try Samples.data("to-receiver/good/\(file).bin"))
            let decoder = H264Decoder()
            var seen: [Int] = []
            while let message = try reader.next() {
                if case .frame(let frame) = message { seen.append(middle(try decoder.decode(frame))) }
            }
            #expect(abs(seen.first! - lumas.first!) <= 1 && abs(seen.last! - lumas.last!) <= 1, "\(file): \(seen)")
        }
    }
}
