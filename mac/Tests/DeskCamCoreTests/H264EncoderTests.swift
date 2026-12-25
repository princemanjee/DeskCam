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

    /// More of them bring long-term references with this encoder, and then Linux shows a smeared picture.
    @Test(arguments: [FrameSize.hd720, .hd1080])
    func eachPictureBuildsOnlyOnTheOneBefore(_ size: FrameSize) async throws {
        let encoder = try H264Encoder(size: size, bitRate: 8_000_000)
        let frame = try await withCheckedThrowingContinuation { done in
            encoder.encode(picture(size, luma: 100), time: 1000, asKey: true) { done.resume(with: $0) }
        }
        let units = try #require(frame).picture
        #expect(Array(units.prefix(4)) == [0, 0, 0, 1] && units[units.startIndex + 4] & 31 == 7)
        #expect(try referenceFrames(units.dropFirst(5)) == 1)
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

    /// `max_num_ref_frames` of a High profile SPS, read from after its first byte.
    private func referenceFrames(_ sps: Data) throws -> Int {
        let bytes = Array(sps.prefix(16))
        #expect(bytes[0] == 100)
        var at = 24 // Profile, flags and level.
        func bit() -> Int {
            defer { at += 1 }
            return Int(bytes[at / 8] >> (7 - at % 8) & 1)
        }
        func number() -> Int {
            var zeros = 0
            while bit() == 0 { zeros += 1 }
            return (0..<zeros).reduce(1) { value, _ in value * 2 + bit() } - 1
        }
        _ = number() // Id.
        #expect(number() == 1) // 4:2:0.
        _ = number() // Bits of luma and chroma.
        _ = number()
        #expect(bit() == 0 && bit() == 0) // Lossless, scaling matrix.
        _ = number() // Digits of the frame number.
        let order = number()
        if order == 0 { _ = number() }
        return number()
    }
}
