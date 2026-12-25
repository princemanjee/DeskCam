import CoreVideo
import Foundation
import Testing
import TestReceiver
@testable import DeskCamCore

/// The app's sender on a way that gets slow: 16 Mbit/s, 32 ms there and back, and 4 Mbit/s for 10 seconds in the
/// middle. It sends the busy window of `bun run measure` at 1920x1080, and the picture must never be half a second
/// old. The same test as linux/tests/slow_way_tests.cpp, with the same numbers.
///
/// The way is the detour of the other tests, which loses nothing. macOS lets nobody but root slow down its own
/// network, so the bytes that wait are in the detour, and it tells the sender how many there are.
/// It measures time, so it runs by itself: `bun run slow`, and `bun run check` after the other tests.
@Suite(.fewEncoders, .enabled(if: ProcessInfo.processInfo.environment["DESKCAM_SLOW_WAY"] != nil)) struct SlowWayTests {
    static let fast = 16_000, slow = 4_000 // kbit/s
    static let eachWay = 0.016
    static let before = 10, during = 10, after = 10 // seconds
    static let mostLate: Int64 = 500 // ms
    static let sharpAgain = 5 // seconds after the way is fast again

    /// What the other machine showed.
    final class Shown: @unchecked Sendable {
        struct Picture {
            var arrived: Int64, drawn: Int64 // ms since 1970; drawn is 0 when the clock cannot be read
            var sample: [UInt8]
        }
        private let lock = NSLock()
        private var pictures: [Picture] = []
        func add(_ picture: Picture) { lock.withLock { pictures.append(picture) } }
        var all: [Picture] { lock.withLock { pictures } }
        var readable: Int { lock.withLock { pictures.count { $0.drawn != 0 } } }
    }

    static func now() -> Int64 { Int64(Date().timeIntervalSince1970 * 1000) }

    @Test func onAWayThatGetsSlowThePictureIsNeverHalfASecondOldAndSoonSharpAgain() async throws {
        let busy = BusyPicture(.hd1080, seed: 47653)
        // All of the picture is somewhere else 2.5 seconds from now, and every 5 seconds after that: twice before the
        // slow time, twice in it and twice after it.
        let shift = 2500 - Self.now() % 5000
        let receiver = try TestReceiver(size: .hd1080)
        let way = try Detour(to: "127.0.0.1", port: receiver.port, kbits: Self.fast, wait: Self.eachWay)
        let shown = Shown()
        receiver.onPicture { picture in
            let arrived = Self.now(), drawn = BusyPicture.timeShown(picture)
            shown.add(.init(arrived: arrived, drawn: drawn, sample: drawn == 0 ? [] : BusyPicture.sample(picture)))
        }
        let s = FeedSenderTests.Setup(receiver, over: way, picture: nil)
        s.show { busy.picture(at: Self.now(), shift: shift) }
        s.sender.send(to: FeedSenderTests.machine)
        guard await FeedSenderTests.until(FeedSenderTests.busy, { shown.readable > 2 }) else {
            s.finish()
            Issue.record("no picture came: \(receiver.events)")
            return
        }
        let start = Self.now()
        try await Task.sleep(for: .seconds(Self.before))
        way.kbits = Self.slow
        try await Task.sleep(for: .seconds(Self.during))
        way.kbits = Self.fast
        try await Task.sleep(for: .seconds(Self.after))
        s.show { nil }
        let pictures = shown.all, frames = receiver.frames
        let events = receiver.events
        s.finish()
        #expect(events == ["connected", "hello"], "it never gave up and came again: \(events)")

        // Second by second.
        struct Second {
            var pictures = 0, bytes = 0, largest = 0
            var late: Int64 = 0, old: Int64 = 0
            var blur: [Double] = []
        }
        let all = Self.before + Self.during + Self.after
        var seconds = [Second](repeating: Second(), count: all + 1)
        var late: Int64 = 0, old: Int64 = 0, unreadable = 0, count = 0
        var last: Int64? // when the picture before was drawn
        for (i, p) in pictures.enumerated() where p.arrived >= start {
            guard p.drawn != 0 else {
                // Left out, so the one before it counts as shown for longer.
                unreadable += 1
                continue
            }
            let at = Int(min((p.arrived - start) / 1000, Int64(all)))
            let bytes = i < frames.count ? frames[i].bytes : 0
            seconds[at].pictures += 1
            seconds[at].bytes += bytes
            seconds[at].largest = max(seconds[at].largest, bytes)
            seconds[at].blur.append(BusyPicture.blur(BusyPicture.sample(busy.picture(at: p.drawn, shift: shift)), p.sample))
            seconds[at].late = max(seconds[at].late, p.arrived - p.drawn)
            // Until this one came, the one before was there.
            if let last { seconds[at].old = max(seconds[at].old, p.arrived - last) }
            last = p.drawn
            late = max(late, seconds[at].late)
            old = max(old, seconds[at].old)
            count += 1
        }
        let middle = { (values: [Double]) -> Double in values.isEmpty ? 0 : values.sorted()[values.count / 2] }
        var lines = ["      second  pictures  Mbit/s  largest, KB  latest, ms  oldest shown, ms  blur"]
        for (i, s) in seconds.prefix(all).enumerated() {
            let mark = i >= Self.before && i < Self.before + Self.during ? "slow" : "    "
            lines.append(String(format: "      %4d %@ %7d  %6.1f  %11d  %10lld  %16lld  %4.1f", i, mark, s.pictures, Double(s.bytes) * 8 / 1e6, s.largest / 1024,
                                s.late, s.old, middle(s.blur)))
        }
        // Sharp again: within 5 seconds after the slow time there is a second in which the picture is as sharp as it
        // usually was before. Not every second is, on any way: every 5 seconds all of the picture is somewhere else,
        // and it is coarse for a moment then.
        let sharp = middle(seconds[..<Self.before].map { middle($0.blur) })
        let fastAgain = Self.before + Self.during
        let again = seconds[fastAgain..<fastAgain + Self.sharpAgain].filter { !$0.blur.isEmpty }.map { middle($0.blur) }.min() ?? .infinity
        lines.append("      \(count) pictures; never more than \(late) ms late; the picture shown never older than \(old) ms; \(unreadable) not readable")
        lines.append(String(format: "      blur usually %.1f in a second before the slow time, and %.1f within %d seconds after it", sharp, again, Self.sharpAgain))
        print(lines.joined(separator: "\n"))

        #expect(count > 30)
        #expect(late < Self.mostLate, "\(late) ms late")
        #expect(old < Self.mostLate, "a picture was shown until it was \(old) ms old")
        #expect(unreadable * 100 <= count, "\(unreadable) pictures whose clock cannot be read")
        // From one run to the next, the same seconds of this picture differ by a quarter in this number.
        #expect(again <= sharp * 1.5, "blur \(again) afterwards, \(sharp) before")
    }
}
