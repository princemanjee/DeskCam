import CoreMedia
import Foundation
import Testing
import TestReceiver
@testable import DeskCamCore

/// The real sender on a real connection to the test receiver on this Mac. Only Tailscale's answers are made up.
@Suite(.fewEncoders) struct FeedSenderTests {
    static let machine = Machine(id: "nPC", name: "example-pc", address: "100.64.0.2", isOnline: true, isRelayed: false)

    /// What Tailscale says; may change during a test.
    final class Answers: @unchecked Sendable {
        private let lock = NSLock()
        private var values = (running: true, id: "nPC", user: 7)
        private var count = 0
        func set(running: Bool = true, id: String = "nPC", user: Int = 7) { lock.withLock { values = (running, id, user) } }
        var asked: Int { lock.withLock { count } }

        var tailscale: Tailscale {
            Tailscale { [self] arguments in
                let (running, id, user) = lock.withLock {
                    count += 1
                    return values
                }
                let text = arguments[0] == "status"
                    ? #"{ "BackendState": "\#(running ? "Running" : "Stopped")", "Self": { "ID": "nSELF", "UserID": 7 } }"#
                    : #"{ "Node": { "StableID": "\#(id)", "User": \#(user), "Addresses": ["127.0.0.1/32"] }, "UserProfile": { "ID": \#(user) } }"#
                return Data(text.utf8)
            }
        }
    }

    /// A sender with a picture that is given 30 times a second.
    final class Setup: @unchecked Sendable {
        let receiver: TestReceiver
        let answers = Answers()
        let sender: FeedSender
        private let ticks = DispatchSource.makeTimerSource()
        private let lock = NSLock()
        private var source: () -> CVPixelBuffer?
        private var log: [FeedSender.State] = []

        init(_ receiver: TestReceiver, over detour: Detour? = nil, picture first: CVPixelBuffer? = picture(.hd720, luma: 100), limits change: (inout FeedSender.Limits) -> Void = { _ in }) {
            self.receiver = receiver
            var limits = FeedSender.Limits()
            limits.retry = [0.05, 0.1]
            change(&limits)
            let port = detour?.port ?? receiver.port
            sender = FeedSender(tailscale: answers.tailscale, limits: limits, detour: detour.map { d in { d.load } }) { _ in ("127.0.0.1", port) }
            source = { first }
            sender.onChange = { [weak self] status in
                guard let self else { return }
                lock.withLock { if self.log.last != status.state { self.log.append(status.state) } }
            }
            ticks.schedule(deadline: .now(), repeating: 1.0 / 30)
            // A tick may be on its way when `finish` returns and this object goes.
            ticks.setEventHandler { [weak self] in
                guard let self, let picture = lock.withLock({ self.source })() else { return }
                sender.receive(VideoFrame(pixelBuffer: picture, time: CMClockGetTime(CMClockGetHostTimeClock())))
            }
            ticks.resume()
        }

        func show(_ next: @escaping () -> CVPixelBuffer?) { lock.withLock { source = next } }
        var states: [FeedSender.State] { lock.withLock { log } }

        func finish() {
            ticks.cancel()
            sender.stopAndWait()
            receiver.finish()
        }
    }

    /// For pictures. How soon they come depends on what else the Mac does, so this only ends a test that hangs.
    /// The tests that promise a speed measure it themselves.
    static let busy = 30.0

    static func until(_ seconds: Double = 5, _ done: () -> Bool) async -> Bool {
        let end = ContinuousClock.now + .seconds(seconds)
        while ContinuousClock.now < end {
            if done() { return true }
            try? await Task.sleep(for: .milliseconds(5))
        }
        return done()
    }

    // MARK: - Consent

    @Test func nothingConnectsUntilAMachineIsChosen() async throws {
        let s = Setup(try TestReceiver())
        defer { s.finish() }
        try await Task.sleep(for: .milliseconds(300))
        #expect(s.receiver.events.isEmpty && s.answers.asked == 0)
        #expect(s.sender.current == FeedSender.Status())
    }

    @Test func thePictureArrivesAndStopClosesTheLink() async throws {
        let s = Setup(try TestReceiver())
        defer { s.finish() }
        s.sender.send(to: Self.machine)
        #expect(await Self.until(Self.busy) { s.receiver.frames.last.map { abs(Int($0.luma) - 100) <= 3 } ?? false })
        #expect(s.receiver.frames.first?.isKey == true)
        #expect(s.sender.current == FeedSender.Status(state: .connected, machine: Self.machine, wanted: .hd720))

        s.show { picture(.hd720, luma: 180) }
        #expect(await Self.until(Self.busy) { s.receiver.frames.last.map { abs(Int($0.luma) - 180) <= 3 } ?? false })

        s.sender.stop()
        #expect(await Self.until { s.receiver.events == ["connected", "hello", "close 1", "ended"] }, "\(s.receiver.events)")
        #expect(s.sender.current.state == .off(nil))
        let count = s.receiver.frames.count
        try await Task.sleep(for: .milliseconds(300))
        #expect(s.receiver.frames.count == count && s.receiver.events.count == 4, "and it does not come back")
    }

    @Test func quittingTellsTheOtherSideBeforeItReturns() async throws {
        let s = Setup(try TestReceiver())
        defer { s.finish() }
        s.sender.send(to: Self.machine)
        #expect(await Self.until(Self.busy) { s.receiver.frames.count > 3 })
        s.sender.stopAndWait()
        #expect(s.receiver.events.contains("close 1"))
    }

    @Test func aStrangerGetsNotOneByte() async throws {
        for (id, user) in [("nPC", 8), ("nOTHER", 7), ("nSELF", 7)] {
            let s = Setup(try TestReceiver())
            defer { s.finish() }
            s.answers.set(id: id, user: user)
            s.sender.send(to: Self.machine)
            #expect(await Self.until { s.receiver.events == ["connected", "ended"] }, "\(id) \(user): \(s.receiver.events)")
            #expect(await Self.until { if case .off(_?) = s.sender.current.state { true } else { false } })
        }
    }

    @Test func aMachineThatIsNoLongerTheOwnersIsLeft() async throws {
        let s = Setup(try TestReceiver()) { $0.identity = 0.1 }
        defer { s.finish() }
        s.sender.send(to: Self.machine)
        #expect(await Self.until(Self.busy) { s.receiver.frames.count > 3 })
        s.answers.set(user: 8)
        #expect(await Self.until { s.sender.current.state == .off("example-pc is not one of your own machines.") })
        #expect(await Self.until { s.receiver.events.last == "ended" })
    }

    // MARK: - Answers

    @Test func itWaitsForApproval() async throws {
        let s = Setup(try TestReceiver(answer: .ask))
        defer { s.finish() }
        s.sender.send(to: Self.machine)
        #expect(await Self.until { s.sender.current.state == .waiting })
        try await Task.sleep(for: .milliseconds(200))
        #expect(s.receiver.frames.isEmpty)
        s.receiver.allow()
        #expect(await Self.until(Self.busy) { s.receiver.frames.count > 3 })
        #expect(s.sender.current.state == .connected)
    }

    @Test(arguments: [(CloseReason.switchedOff, "example-pc switched Receive off."), (.notApproved, "example-pc does not allow this Mac to send."),
                      (.busy, "example-pc already gets a picture from another machine."), (.otherVersion, "example-pc has another version of DeskCam.")])
    func aNoIsFinal(_ reason: CloseReason, _ text: String) async throws {
        let s = Setup(try TestReceiver(answer: .close(reason)))
        defer { s.finish() }
        s.sender.send(to: Self.machine)
        #expect(await Self.until { s.sender.current.state == .off(text) }, "\(s.sender.current)")
        try await Task.sleep(for: .milliseconds(300))
        #expect(s.receiver.events.filter { $0 == "connected" }.count == 1, "it does not try again")
    }

    @Test func nobodyThereTheFirstTimeIsFinal() async throws {
        let text = "example-pc refused, is off or does not have Receive on."
        let s = Setup(try TestReceiver(answer: .hangUp))
        defer { s.finish() }
        s.sender.send(to: Self.machine)
        #expect(await Self.until { s.sender.current.state == .off(text) })
        s.receiver.finish() // now nothing listens
        s.sender.send(to: Self.machine)
        #expect(await Self.until { s.sender.current.state == .connecting || s.states.count > 2 })
        #expect(await Self.until { s.sender.current.state == .off(text) })
    }

    @Test func noAnswerToHelloEndsIt() async throws {
        let s = Setup(try TestReceiver(answer: .nothing)) { $0.answer = 0.3; $0.ping = 0.1 }
        defer { s.finish() }
        s.receiver.setPings(false)
        s.sender.send(to: Self.machine)
        #expect(await Self.until { s.sender.current.state == .off("example-pc refused, is off or does not have Receive on.") })
        #expect(await Self.until { s.receiver.events == ["connected", "hello", "close 7", "ended"] }, "\(s.receiver.events)")
    }

    @Test func badBytesEndIt() async throws {
        let s = Setup(try TestReceiver())
        defer { s.finish() }
        s.sender.send(to: Self.machine)
        #expect(await Self.until(Self.busy) { s.receiver.frames.count > 3 })
        s.receiver.send(raw: Data([99, 0, 0, 0, 0, 0, 0, 0]))
        #expect(await Self.until { s.receiver.events.contains("close 6") }, "\(s.receiver.events)")
        #expect(s.sender.current.state == .off("example-pc sent something this Mac does not understand (wrong-message)."))
    }

    // MARK: - Trouble on the way

    @Test func aLostConnectionComesBack() async throws {
        let s = Setup(try TestReceiver())
        defer { s.finish() }
        s.sender.send(to: Self.machine)
        #expect(await Self.until(Self.busy) { s.receiver.frames.count > 3 })
        let before = s.receiver.frames.count
        s.receiver.hangUp()
        #expect(await Self.until(Self.busy) { s.receiver.events.filter { $0 == "hello" }.count == 2 && s.receiver.frames.count > before + 3 })
        #expect(s.states.contains(.retrying("The connection to example-pc was lost.")))
        #expect(s.receiver.frames.last(where: \.isKey)!.time > s.receiver.frames[before - 1].time, "it begins with a key frame again")
    }

    @Test func silenceEndsItAndItTriesAgain() async throws {
        let s = Setup(try TestReceiver()) { $0.silence = 0.8; $0.ping = 0.2 }
        defer { s.finish() }
        s.sender.send(to: Self.machine)
        #expect(await Self.until(Self.busy) { s.receiver.frames.count > 3 })
        s.receiver.setPings(false)
        #expect(await Self.until { s.receiver.events.contains("close 7") }, "\(s.receiver.events)")
        s.receiver.setPings(true)
        #expect(await Self.until { s.sender.current.state == .connected })
    }

    @Test func sleepClosesAndWakeConnectsAgain() async throws {
        let s = Setup(try TestReceiver())
        defer { s.finish() }
        s.sender.send(to: Self.machine)
        #expect(await Self.until(Self.busy) { s.receiver.frames.count > 3 })
        s.sender.sleep()
        #expect(s.receiver.events.contains("close 9"))
        try await Task.sleep(for: .milliseconds(300))
        #expect(s.receiver.events.filter { $0 == "connected" }.count == 1, "not while asleep")
        s.sender.wake()
        #expect(await Self.until { s.receiver.events.filter { $0 == "hello" }.count == 2 })
        s.sender.sleep()
        s.sender.stop()
        s.sender.wake()
        try await Task.sleep(for: .milliseconds(300))
        #expect(s.receiver.events.filter { $0 == "hello" }.count == 2, "stopped while asleep stays stopped")
    }

    // MARK: - Frames

    @Test func framesOnlyWhileTheCameraIsInUseAndInItsSize() async throws {
        let s = Setup(try TestReceiver(inUse: false))
        defer { s.finish() }
        s.sender.send(to: Self.machine)
        #expect(await Self.until { s.sender.current.state == .connected })
        try await Task.sleep(for: .milliseconds(300))
        #expect(s.receiver.frames.isEmpty && s.sender.current.wanted == nil)

        s.receiver.camera(.hd720, inUse: true)
        #expect(await Self.until(Self.busy) { s.receiver.frames.count > 3 })
        #expect(s.receiver.frames[0].isKey && s.sender.current.wanted == .hd720)

        s.receiver.camera(.hd1080, inUse: true)
        #expect(await Self.until { s.sender.current.wanted == .hd1080 })
        s.show { picture(.hd1080, luma: 100) } // the feed follows
        #expect(await Self.until(Self.busy) { s.receiver.frames.last?.size == .hd1080 })
        #expect(s.receiver.frames.first { $0.size == .hd1080 }!.isKey)

        s.receiver.camera(.hd1080, inUse: false)
        #expect(await Self.until { s.sender.current.wanted == nil })
        // Until all that was sent has been read: no picture for 300 ms.
        var count = -1, since = ContinuousClock.now
        #expect(await Self.until(Self.busy) {
            if s.receiver.frames.count != count { (count, since) = (s.receiver.frames.count, .now) }
            return .now - since >= .milliseconds(300)
        })
        try await Task.sleep(for: .milliseconds(200))
        #expect(s.receiver.frames.count == count)
        s.receiver.camera(.hd1080, inUse: true)
        #expect(await Self.until(Self.busy) { s.receiver.frames.count > count })
        #expect(s.receiver.frames[count].isKey)
    }

    @Test func aKeyFrameWhenAskedAndNoneOtherwise() async throws {
        let s = Setup(try TestReceiver())
        defer { s.finish() }
        var luma: UInt8 = 60
        s.show { luma = luma > 180 ? 60 : luma + 1; return picture(.hd720, luma: luma) }
        s.sender.send(to: Self.machine)
        #expect(await Self.until(Self.busy) { s.receiver.frames.count > 20 })
        #expect(s.receiver.frames.filter(\.isKey).count == 1)
        s.receiver.send(.key)
        #expect(await Self.until(Self.busy) { s.receiver.frames.filter(\.isKey).count == 2 })
        #expect(!s.receiver.events.contains { $0.hasPrefix("error") })
    }

    @Test func aStillPictureIsNotSentForever() async throws {
        let s = Setup(try TestReceiver())
        defer { s.finish() }
        s.sender.send(to: Self.machine)
        #expect(await Self.until(Self.busy) { s.receiver.frames.count >= 31 })
        try await Task.sleep(for: .milliseconds(500))
        #expect(s.receiver.frames.count == 31, "the first and a second of better ones")
        s.show { picture(.hd720, luma: 180) }
        #expect(await Self.until(Self.busy) { s.receiver.frames.last.map { abs(Int($0.luma) - 180) <= 3 } ?? false })
    }

    /// On a link of 4 Mbit/s a frame may be 100 KB, and a page of small text at 1920x1080 needs many such frames
    /// until it is fine: more than fit in the first seconds. The sender goes on until it is, and only then stops.
    @Test func onASlowLinkAStillPictureIsSentUntilItIsFineAndThenNoMore() async throws {
        final class Shown: @unchecked Sendable {
            private let lock = NSLock()
            private var blurs: [Double] = []
            func add(_ blur: Double) { lock.withLock { blurs.append(blur) } }
            var all: [Double] { lock.withLock { blurs } }
        }
        let page = BusyPicture(.hd1080, seed: 47653).picture(at: 1_800_000_000_000)
        let drawn = BusyPicture.sample(page)
        let receiver = try TestReceiver(size: .hd1080)
        let shown = Shown()
        receiver.onPicture { shown.add(BusyPicture.blur(drawn, BusyPicture.sample($0))) }
        let slow = try Detour(to: "127.0.0.1", port: receiver.port, kbits: 4000, wait: 0.016)
        let s = Setup(receiver, over: slow, picture: nil)
        defer { s.finish() }
        s.show { page }
        s.sender.send(to: Self.machine)
        #expect(await Self.until(Self.busy) { receiver.frames.count > 5 })

        // It has stopped when a second and a half bring nothing more.
        var counts = [receiver.frames.count]
        for _ in 0..<40 where counts.count < 4 || counts[counts.count - 4] != counts.last! {
            try await Task.sleep(for: .milliseconds(500))
            counts.append(receiver.frames.count)
        }
        let frames = receiver.frames, blurs = shown.all
        print(String(format: "      %d frames in %.1f seconds; blur %.1f at first, %.1f after a second, %.1f in the end", frames.count,
                     Double(counts.count - 4) / 2, blurs.first ?? -1, blurs.count > 30 ? blurs[30] : -1, blurs.last ?? -1))
        #expect(counts.count >= 4 && counts[counts.count - 4] == counts.last!, "it is still sending after 20 seconds")
        #expect(frames.count { $0.isKey } == 1, "it was made coarse again, as a key frame")
        #expect(frames.allSatisfy { $0.bytes <= 200_000 }, "the largest frame has \(frames.map(\.bytes).max() ?? 0) bytes")
        // On a fast link this picture ends at 0.4 to 0.5. After its first second on this link it is at 2.4 to 4, and
        // after three seconds, where the sender used to stop, at 0.9 or more.
        #expect((blurs.last ?? 99) <= 0.6, "blur \(blurs.last ?? 99) in the end")
    }

    @Test func withoutASourceItSendsBlack() async throws {
        let s = Setup(try TestReceiver(), picture: nil)
        defer { s.finish() }
        s.sender.send(to: Self.machine)
        #expect(await Self.until(Self.busy) { s.receiver.frames.last.map { $0.luma <= 18 } ?? false }, "nothing chosen yet")
        s.show { picture(.hd720, luma: 100) }
        #expect(await Self.until(Self.busy) { s.receiver.frames.last.map { abs(Int($0.luma) - 100) <= 3 } ?? false })
        s.show { nil }
        try await Task.sleep(for: .milliseconds(100))
        s.sender.feedDidStop()
        #expect(await Self.until(Self.busy) { s.receiver.frames.last.map { $0.luma <= 18 } ?? false }, "stopped")
    }

    /// The network stands still for two and a half seconds. Without skipping, all 75 pictures of that time would come late.
    @Test func whenTheNetworkFallsBehindPicturesAreSkippedNotQueued() async throws {
        let s = Setup(try TestReceiver(receiveBuffer: 32 * 1024))
        defer { s.finish() }
        let hard = (0..<8).map { _ in picture(.hd720, luma: 0, noise: true) }
        var n = 0
        s.show { n += 1; return hard[n % 8] }
        s.sender.send(to: Self.machine)
        #expect(await Self.until(Self.busy) { s.receiver.frames.count > 15 })

        s.receiver.setReads(false)
        let stalled = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000
        try await Task.sleep(for: .milliseconds(2500))
        let again = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000
        let arrived = s.receiver.unread
        s.receiver.setReads(true)
        #expect(await Self.until(Self.busy) { s.receiver.frames.last!.time > again + 500_000 })

        let frames = s.receiver.frames
        let usual = frames.prefix(15).reduce(0) { $0 + $1.bytes } / 15
        #expect(usual > 15_000, "the pictures must be large enough to fill the buffers: \(usual) bytes")
        let queued = frames.filter { $0.time > stalled + 50_000 && $0.time < again - 50_000 }
        #expect(queued.count < 65, "\(queued.count) of 75 pictures were sent late, usually \(usual) bytes")
        // What the receiver's system already holds is out of the sender's hands. The rest waited here.
        let waited = queued.reduce(0) { $0 + $1.bytes } - arrived
        #expect(waited < 64 * 1024 + 2 * usual, "\(waited) bytes waited in the sender")
        #expect(!s.receiver.events.contains { $0.hasPrefix("error") || $0 == "ended" }, "every frame that was encoded came: \(s.receiver.events)")
        let late = frames.filter { $0.time > again + 300_000 }.map { Int($0.arrived) - Int($0.time) }.max()!
        #expect(late < 150_000, "\(late / 1000) ms behind afterwards")
    }

    /// The encoder would like to send more than gets through.
    @Test func onASlowNetworkThePictureGetsCoarserAndNotOlder() async throws {
        let receiver = try TestReceiver()
        let slow = try Detour(to: "127.0.0.1", port: receiver.port, kbits: 1200, wait: 0.02)
        let s = Setup(receiver, over: slow)
        defer { s.finish() }
        let pages = (0..<6).map { _ in picture(.hd720, luma: 0, noise: true) }
        var n = 0
        s.show { n += 1; return pages[n / 8 % 6] } // another page four times a second
        s.sender.send(to: Self.machine)
        #expect(await Self.until(Self.busy) { s.receiver.frames.count > 5 })
        try await Task.sleep(for: .seconds(4)) // to find out
        let from = s.receiver.frames.count
        try await Task.sleep(for: .seconds(3))
        let frames = s.receiver.frames.dropFirst(from), late = frames.map { Int($0.arrived) - Int($0.time) }.sorted()
        #expect(frames.count > 13, "\(frames.count) pictures in 3 seconds")
        #expect(late.count > 1 && late[late.count / 2] < 300_000, "usually \((late.isEmpty ? 0 : late[late.count / 2]) / 1000) ms old")
    }
}
