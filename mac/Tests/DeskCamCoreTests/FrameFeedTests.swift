import CoreMedia
import CoreVideo
import Foundation
import Testing
import DeskCamCore

/// Y, Cb, Cr of BT.709 video range, from the standard, not from the code under test.
struct Colour: Equatable, CustomStringConvertible {
    var y, cb, cr: Int
    static let black = Colour(y: 16, cb: 128, cr: 128)
    static let white = Colour(y: 235, cb: 128, cr: 128)
    static let red = Colour(y: 63, cb: 102, cr: 240)
    static let green = Colour(y: 173, cb: 42, cr: 26)
    func isNear(_ o: Colour) -> Bool { abs(y - o.y) <= 3 && abs(cb - o.cb) <= 3 && abs(cr - o.cr) <= 3 }
    var description: String { "(\(y) \(cb) \(cr))" }
}

func colour(of buffer: CVPixelBuffer, _ x: Int, _ y: Int) -> Colour {
    CVPixelBufferLockBaseAddress(buffer, .readOnly)
    defer { CVPixelBufferUnlockBaseAddress(buffer, .readOnly) }
    let luma = CVPixelBufferGetBaseAddressOfPlane(buffer, 0)!.assumingMemoryBound(to: UInt8.self)
    let chroma = CVPixelBufferGetBaseAddressOfPlane(buffer, 1)!.assumingMemoryBound(to: UInt8.self)
    let c = y / 2 * CVPixelBufferGetBytesPerRowOfPlane(buffer, 1) + x / 2 * 2
    return Colour(y: Int(luma[y * CVPixelBufferGetBytesPerRowOfPlane(buffer, 0) + x]), cb: Int(chroma[c]), cr: Int(chroma[c + 1]))
}

/// A captured window: a red title bar, then green content with 4 white rows at the bottom, in a surface with white left over.
func window(_ width: Int, _ height: Int, titleBar: Int, surface: (Int, Int)? = nil) -> SourcePicture {
    let (w, h) = surface ?? (width, height)
    var made: CVPixelBuffer?
    CVPixelBufferCreate(nil, w, h, kCVPixelFormatType_32BGRA, [kCVPixelBufferIOSurfacePropertiesKey: [:]] as CFDictionary, &made)
    let buffer = made!
    CVPixelBufferLockBaseAddress(buffer, [])
    let base = CVPixelBufferGetBaseAddress(buffer)!
    for y in 0..<h {
        let row = (base + y * CVPixelBufferGetBytesPerRow(buffer)).assumingMemoryBound(to: UInt32.self)
        for x in 0..<w {
            row[x] = x >= width || y >= height - 4 ? 0xFFFF_FFFF : y < titleBar ? 0xFFFF_0000 : 0xFF00_FF00
        }
    }
    CVPixelBufferUnlockBaseAddress(buffer, [])
    return SourcePicture(pixelBuffer: buffer, content: CGRect(x: 0, y: 0, width: width, height: height), pixelsPerPoint: 1, contentScale: 1)
}

final class Recorder: FrameSink {
    private let lock = NSLock()
    private var stored: [VideoFrame] = []
    private var stopCount = 0
    var frames: [VideoFrame] { lock.withLock { stored } }
    var stops: Int { lock.withLock { stopCount } }
    func receive(_ frame: VideoFrame) { lock.withLock { stored.append(frame) } }
    func feedDidStop() { lock.withLock { stopCount += 1 } }

    /// The next frame that was started after this call.
    func next() async throws -> CVPixelBuffer {
        let seen = frames.count
        for _ in 0..<200 where frames.count < seen + 2 { try await Task.sleep(for: .milliseconds(5)) }
        return try #require(frames.count >= seen + 2 ? frames.last : nil).pixelBuffer
    }
}

@Suite struct Feeding {
    let feed = FrameFeed(size: .hd720)
    let sink = Recorder()

    @Test func aWindowIsShownWithoutItsTitleBarAndWithBlackBars() async throws {
        feed.add(sink)
        feed.titleBar = 40
        feed.start()
        feed.show(window(800, 640, titleBar: 40, surface: (900, 700)))
        let f = try await sink.next()
        #expect(CVPixelBufferGetWidth(f) == 1280 && CVPixelBufferGetHeight(f) == 720)
        // 800x600 is shown at 960x720 from x = 160.
        #expect(colour(of: f, 80, 360).isNear(.black))
        #expect(colour(of: f, 157, 360).isNear(.black))
        #expect(colour(of: f, 162, 0).isNear(.green))
        #expect(colour(of: f, 640, 360).isNear(.green))
        #expect(colour(of: f, 1117, 360).isNear(.green))
        #expect(colour(of: f, 640, 719).isNear(.white))
        #expect(colour(of: f, 1122, 360).isNear(.black))
        feed.stop()
    }

    @Test func turningHideTitleBarOffShowsItAgainOnAWindowThatDoesNotChange() async throws {
        feed.add(sink)
        feed.titleBar = 40
        feed.start()
        feed.show(window(1280, 760, titleBar: 40))
        #expect(colour(of: try await sink.next(), 640, 2).isNear(.green))
        feed.titleBar = 0
        #expect(colour(of: try await sink.next(), 640, 2).isNear(.red))
        feed.stop()
    }

    @Test func aStillWindowKeepsSendingThirtyFramesASecond() async throws {
        feed.add(sink)
        feed.start()
        feed.show(window(640, 360, titleBar: 0))
        _ = try await sink.next()
        let first = sink.frames.count
        try await Task.sleep(for: .seconds(1))
        let frames = sink.frames[first...]
        #expect((28...32).contains(frames.count))
        #expect(zip(frames, frames.dropFirst()).allSatisfy { $0.time < $1.time })
        feed.stop()
    }

    @Test func aLostSourceTurnsThePictureBlackButFramesGoOn() async throws {
        feed.add(sink)
        feed.start()
        #expect(colour(of: try await sink.next(), 640, 360).isNear(.black))
        feed.show(window(640, 360, titleBar: 0))
        #expect(colour(of: try await sink.next(), 640, 360).isNear(.green))
        feed.showBlack()
        #expect(colour(of: try await sink.next(), 640, 360).isNear(.black))
        feed.stop()
    }

    @Test func theSizeCanChangeWhileRunning() async throws {
        feed.add(sink)
        feed.start()
        feed.show(window(640, 360, titleBar: 0))
        _ = try await sink.next()
        feed.size = .hd1080
        let f = try await sink.next()
        #expect(CVPixelBufferGetWidth(f) == 1920 && CVPixelBufferGetHeight(f) == 1080)
        #expect(colour(of: f, 1900, 1000).isNear(.green))
        feed.stop()
    }

    @Test func afterStopNothingIsSentAndStartBeginsBlack() async throws {
        feed.add(sink)
        feed.start()
        feed.show(window(640, 360, titleBar: 0))
        _ = try await sink.next()
        feed.stop()
        let count = sink.frames.count
        #expect(sink.stops == 1)
        try await Task.sleep(for: .milliseconds(150))
        #expect(sink.frames.count == count)
        feed.start()
        #expect(colour(of: try await sink.next(), 640, 360).isNear(.black))
        feed.stop()
    }

    @Test func everySinkGetsThePictureUntilItLeaves() async throws {
        let other = Recorder()
        feed.add(sink)
        feed.add(other)
        feed.start()
        _ = try await other.next()
        feed.remove(other)
        let left = other.frames.count
        _ = try await sink.next()
        #expect(other.frames.count == left)
        feed.stop()
    }
}
