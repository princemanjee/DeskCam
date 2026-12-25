import CoreMedia
import Foundation
import Testing
@testable import DeskCamCore

/// The real receiver on 127.0.0.1. Only Tailscale's answers are made up. The other side is the real sender or bare bytes.
@Suite struct FeedReceiverTests {
    /// What Tailscale says about whoever connects; may change during a test.
    final class Answers: @unchecked Sendable {
        private let lock = NSLock()
        private var values = (id: "nMAC", user: 7, relayed: false)
        func set(id: String = "nMAC", user: Int = 7, relayed: Bool = false) { lock.withLock { values = (id, user, relayed) } }

        var tailscale: Tailscale {
            Tailscale { [self] arguments in
                let (id, user, relayed) = lock.withLock { values }
                let text = arguments[0] == "status"
                    ? #"{ "BackendState": "Running", "Self": { "ID": "nSELF", "UserID": 7 }, "Peer": { "k": { "ID": "\#(id)", "CurAddr": "\#(relayed ? "" : "192.0.2.2:41641")", "Relay": "fra" } } }"#
                    : #"{ "Node": { "StableID": "\#(id)", "User": \#(user), "Addresses": ["127.0.0.1/32"], "ComputedName": "example-mac" }, "UserProfile": { "ID": \#(user) } }"#
                return Data(text.utf8)
            }
        }
    }

    /// Stands in for the preview.
    final class Screen: FrameSink, @unchecked Sendable {
        private let lock = NSLock()
        private var shown: (size: FrameSize, luma: UInt8)?
        private var number = 0

        func receive(_ frame: VideoFrame) {
            let b = frame.pixelBuffer
            CVPixelBufferLockBaseAddress(b, .readOnly)
            defer { CVPixelBufferUnlockBaseAddress(b, .readOnly) }
            let size = FrameSize(width: CVPixelBufferGetWidth(b), height: CVPixelBufferGetHeight(b))
            let middle = size.height / 2 * CVPixelBufferGetBytesPerRowOfPlane(b, 0) + size.width / 2
            let luma = CVPixelBufferGetBaseAddressOfPlane(b, 0)!.assumingMemoryBound(to: UInt8.self)[middle]
            lock.withLock {
                shown = (size, luma)
                number += 1
            }
        }
        func feedDidStop() { lock.withLock { shown = nil } }

        var isBlack: Bool { lock.withLock { shown == nil } }
        var count: Int { lock.withLock { number } }
        func shows(_ luma: Int, _ size: FrameSize = .hd720) -> Bool {
            lock.withLock { shown.map { $0.size == size && abs(Int($0.luma) - luma) <= 3 } ?? false }
        }
    }

    /// Settings that leave no file behind. That the real ones last is shown by `bun run e2e`.
    final class Memory: UserDefaults, @unchecked Sendable {
        private let lock = NSLock()
        private var values: [String: Any] = [:]
        override func dictionary(forKey key: String) -> [String: Any]? { lock.withLock { values[key] as? [String: Any] } }
        override func set(_ value: Any?, forKey key: String) { lock.withLock { values[key] = value } }
    }

    final class Setup: @unchecked Sendable {
        let answers = Answers()
        let screen = Screen()
        let allowed: AllowedMachines
        let receiver: FeedReceiver
        let port = Setup.freePort()

        init(allow: Bool = true, inUse: Bool = true, limits change: (inout FeedReceiver.Limits) -> Void = { _ in }) {
            allowed = AllowedMachines(settings: Memory())
            if allow { allowed.add(.init(id: "nMAC", user: 7, name: "example-mac")) }
            var limits = FeedReceiver.Limits()
            change(&limits)
            let port = port
            receiver = FeedReceiver(tailscale: answers.tailscale, allowed: allowed, limits: limits, place: { .success(("127.0.0.1", port)) })
            receiver.sink = screen
            receiver.want(.hd720, inUse: inUse)
        }

        private static func freePort() -> UInt16 {
            let fd = socket(AF_INET, SOCK_STREAM, 0)
            defer { close(fd) }
            var here = sockaddr_in(), length = socklen_t(MemoryLayout<sockaddr_in>.size)
            here.sin_family = sa_family_t(AF_INET)
            here.sin_addr.s_addr = inet_addr("127.0.0.1")
            _ = withUnsafeMutablePointer(to: &here) {
                $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { bind(fd, $0, length) + getsockname(fd, $0, &length) }
            }
            return UInt16(bigEndian: here.sin_port)
        }

        /// Switches Receive on and waits until it listens.
        func on() async -> Bool {
            receiver.switchOn()
            return await until { self.receiver.current.state == .waiting }
        }

        /// A sender that has said HELLO.
        func greet() -> RawSender {
            let raw = RawSender(port: port)
            raw.send(.hello)
            return raw
        }

        /// A sender that was let in and knows what is wanted.
        func connect() async -> RawSender {
            let raw = greet()
            let isIn = await until { raw.heard.count == 2 }
            #expect(isIn && raw.heard[0] == "welcome", "\(raw.heard)")
            return raw
        }

        var why: String? { receiver.current.why }

        func finish() { receiver.stopAndWait() }
    }

    static func pause(_ ms: Int) async { try? await Task.sleep(for: .milliseconds(ms)) }

    static func frames(_ sample: String) throws -> [EncodedFrame] {
        var reader = FeedReader(side: .receiver), all: [EncodedFrame] = []
        reader.add(try Samples.data("to-receiver/good/\(sample).bin"))
        while let message = try reader.next() { if case .frame(let frame) = message { all.append(frame) } }
        return all
    }

    // MARK: - Consent

    @Test func nothingListensBeforeAndAfter() async {
        let s = Setup()
        defer { s.finish() }
        #expect(s.receiver.current.state == .off && !RawSender(port: s.port).isConnected)
        #expect(await s.on())
        let raw = await s.connect()
        #expect(raw.heard == ["welcome", "camera 720 1"])
        s.receiver.stopAndWait()
        #expect(await until { raw.heard.suffix(2) == ["close 1", "ended"] }, "\(raw.heard)")
        #expect(s.receiver.current.state == .off && !RawSender(port: s.port).isConnected)
        #expect(await s.on(), "and it can be switched on again")
    }

    @Test func aNewMachineIsAskedAboutOnce() async {
        let s = Setup(allow: false)
        defer { s.finish() }
        #expect(await s.on())
        let raw = s.greet()
        #expect(await until { s.receiver.current.question != nil && raw.heard == ["wait"] })
        #expect(s.receiver.current.name == "example-mac")
        s.receiver.answer(s.receiver.current.question ?? 0, allow: true)
        #expect(await until { raw.heard == ["wait", "welcome", "camera 720 1"] }, "\(raw.heard)")
        #expect(s.allowed.all == [.init(id: "nMAC", user: 7, name: "example-mac")])
        raw.hangUp()
        #expect(await until { s.receiver.current.state == .waiting })
        _ = await s.connect()
    }

    @Test func aRefusedMachineIsNotAskedAboutAgainUntilTheNextTime() async {
        let s = Setup(allow: false)
        defer { s.finish() }
        #expect(await s.on())
        let raw = s.greet()
        #expect(await until { s.receiver.current.question != nil })
        s.receiver.answer(s.receiver.current.question ?? 0, allow: false)
        #expect(await until { raw.heard == ["wait", "close 3", "ended"] }, "\(raw.heard)")
        #expect(s.why == "You refused example-mac." && s.allowed.all.isEmpty)
        let again = s.greet()
        #expect(await until { again.heard == ["close 3", "ended"] }, "\(again.heard)")
        s.receiver.stopAndWait()
        #expect(await s.on())
        let later = s.greet()
        #expect(await until { later.heard == ["wait"] }, "\(later.heard)")
    }

    @Test func anUnansweredQuestionEndsAndALateAnswerDoesNothing() async {
        let s = Setup(allow: false) { $0.approval = 0.3 }
        defer { s.finish() }
        #expect(await s.on())
        let raw = s.greet()
        #expect(await until { s.receiver.current.question != nil })
        let question = s.receiver.current.question ?? 0
        #expect(await until { raw.heard == ["wait", "close 4", "ended"] }, "\(raw.heard)")
        s.receiver.answer(question, allow: true)
        #expect(s.receiver.current.state == .waiting && s.allowed.all.isEmpty)
    }

    @Test func anApprovalCountsOnlyForTheSameTailscaleUser() async {
        let s = Setup(allow: false)
        defer { s.finish() }
        s.allowed.add(.init(id: "nMAC", user: 8, name: "example-mac"))
        #expect(await s.on())
        let raw = s.greet()
        #expect(await until { raw.heard == ["wait"] }, "\(raw.heard)")
    }

    @Test func aRemovedMachineIsClosed() async {
        let s = Setup()
        defer { s.finish() }
        #expect(await s.on())
        let raw = await s.connect()
        s.receiver.forget("nMAC")
        #expect(await until { raw.heard.suffix(2) == ["close 3", "ended"] }, "\(raw.heard)")
        #expect(s.allowed.all.isEmpty && s.why == "You removed example-mac.")
    }

    // MARK: - Who is it

    @Test(arguments: [("nMAC", 8), ("nSELF", 7)])
    func aStrangerIsClosedWithoutAByte(_ id: String, _ user: Int) async {
        let s = Setup()
        defer { s.finish() }
        s.answers.set(id: id, user: user)
        #expect(await s.on())
        let raw = s.greet()
        #expect(await until { raw.heard == ["ended"] }, "\(raw.heard)")
        #expect(raw.bytes == 0 && s.receiver.current.state == .waiting && s.why != nil)
    }

    @Test func aMachineThatStopsBeingMineIsClosed() async {
        let s = Setup { $0.firstIdentity = 0.1; $0.identity = 0.1 }
        defer { s.finish() }
        #expect(await s.on())
        let raw = await s.connect()
        s.answers.set(user: 8)
        #expect(await until { raw.heard.last == "ended" })
        #expect(s.why == "Tailscale no longer says that example-mac is yours.")
    }

    @Test func aSecondSenderIsToldThatThereIsOne() async {
        let s = Setup()
        defer { s.finish() }
        #expect(await s.on())
        let first = await s.connect()
        s.answers.set(id: "nOTHER")
        let second = s.greet()
        #expect(await until { second.heard == ["close 5", "ended"] }, "\(second.heard)")
        #expect(first.heard.count == 2 && s.receiver.current.state == .connected)
    }

    @Test func aMachineThatComesBackTakesThePlaceOfItsOldConnection() async {
        let s = Setup()
        defer { s.finish() }
        #expect(await s.on())
        let first = await s.connect()
        _ = await s.connect()
        #expect(await until { first.heard.suffix(2) == ["close 5", "ended"] }, "\(first.heard)")
    }

    @Test func aStrangerDoesNotHideWhyThePictureEnded() async {
        let s = Setup()
        defer { s.finish() }
        #expect(await s.on())
        let raw = await s.connect()
        raw.send(.close(.switchedOff))
        #expect(await until { s.why == "example-mac stopped sending." })
        s.answers.set(user: 8)
        let stranger = s.greet()
        #expect(await until { stranger.heard == ["ended"] })
        #expect(s.why == "example-mac stopped sending.")
    }

    @Test func itSaysDirectOrRelayedAndFollowsIt() async {
        let s = Setup { $0.firstIdentity = 0.1; $0.identity = 0.1 }
        defer { s.finish() }
        #expect(await s.on())
        let raw = await s.connect()
        #expect(s.receiver.current.lines == ["Receiving from example-mac - direct"])
        s.answers.set(relayed: true)
        #expect(await until { s.receiver.current.lines == ["Receiving from example-mac - relayed, slower"] })
        #expect(raw.heard.count == 2)
    }

    @Test func aNameFromElsewhereFitsInOneLine() {
        #expect(shownName("a\u{202E}b\nc\u{200B}") == "abc")
        #expect(shownName("\u{7}") == "A machine without a name")
        #expect(shownName(String(repeating: "x", count: 100)).count == 40)
    }

    // MARK: - Where it listens

    @Test func onlyAnAddressOfTailscaleIsEverGiven() async {
        func address(_ ips: String, state: String = "Running", more: String = "") async -> Result<String, Stranger> {
            let status = #"{ "BackendState": "\#(state)", "Self": { "ID": "nSELF", "UserID": 7, "TailscaleIPs": \#(ips)\#(more) } }"#
            return await Tailscale { _ in Data(status.utf8) }.ownAddress()
        }
        #expect(await address(#"["fd7a::1", "100.64.0.9"]"#) == .success("100.64.0.9"))
        for ips in ["[]", "null", #"["0.0.0.0"]"#, #"["127.0.0.1"]"#, #"["192.168.1.4"]"#, #"["::"]"#, #"["100.128.0.1"]"#] {
            #expect(await address(ips) == .failure(.tailscaleOff), "\(ips)")
        }
        #expect(await address(#"["100.64.0.9"]"#, state: "Stopped") == .failure(.tailscaleOff))
        #expect(await address(#"["100.64.0.9"]"#, more: #", "Tags": ["tag:x"]"#) == .failure(.selfTagged))
    }

    /// 127.0.0.1 here; `isThere` stands in for Tailscale coming and going.
    @Test func withoutTailscaleNothingListensAndItLooksAgain() async {
        let s = Setup()
        defer { s.finish() }
        let lock = NSLock(), port = s.port
        nonisolated(unsafe) var isThere = false
        func set(_ there: Bool) { lock.withLock { isThere = there } }
        var limits = FeedReceiver.Limits()
        limits.address = 0.1
        let receiver = FeedReceiver(tailscale: s.answers.tailscale, allowed: s.allowed, limits: limits,
                                    has: { _ in lock.withLock { isThere } }) {
            lock.withLock { isThere } ? .success(("127.0.0.1", port)) : .failure(.tailscaleOff)
        }
        defer { receiver.stopAndWait() }
        let off = FeedReceiver.State.cannot("Tailscale is not running or not connected.")
        receiver.switchOn()
        #expect(await until { receiver.current.state == off })
        #expect(!RawSender(port: port).isConnected)
        set(true)
        #expect(await until { receiver.current.state == .waiting })
        let raw = RawSender(port: port)
        raw.send(.hello)
        #expect(await until { raw.heard.count == 2 })
        set(false)
        #expect(await until { receiver.current.state == off && raw.heard.last == "ended" })
        #expect(!RawSender(port: port).isConnected, "the address is gone, so the socket is closed")
        #expect(FeedReceiver.hasAddress("127.0.0.1") && !FeedReceiver.hasAddress("192.0.2.1"))
    }

    @Test func aPortInUseIsSaid() async {
        let s = Setup()
        defer { s.finish() }
        #expect(await s.on())
        let port = s.port
        let receiver = FeedReceiver(tailscale: s.answers.tailscale, allowed: s.allowed, place: { .success(("127.0.0.1", port)) })
        defer { receiver.stopAndWait() }
        receiver.switchOn()
        #expect(await until { receiver.current.state == .cannot("Another program uses port \(port).") }, "\(receiver.current)")
    }

    // MARK: - The picture

    @Test(.fewEncoders) func thePictureOfTheRealSenderArrivesInBothSizes() async {
        let s = Setup()
        defer { s.finish() }
        #expect(await s.on())
        let port = s.port
        let sender = FeedSender(tailscale: FeedSenderTests.Answers().tailscale) { _ in ("127.0.0.1", port) }
        defer { sender.stopAndWait() }
        func arrives(_ size: FrameSize, _ luma: UInt8) async -> Bool {
            let drawn = picture(size, luma: luma)
            return await FeedSenderTests.until(FeedSenderTests.busy) {
                sender.receive(VideoFrame(pixelBuffer: drawn, time: CMClockGetTime(CMClockGetHostTimeClock())))
                return s.screen.shows(Int(luma), size)
            }
        }
        sender.send(to: FeedSenderTests.machine)
        #expect(await arrives(.hd720, 100))
        s.receiver.want(.hd1080, inUse: true)
        #expect(await until { sender.current.wanted == .hd1080 })
        #expect(await arrives(.hd1080, 180))

        s.receiver.want(.hd1080, inUse: false)
        #expect(await until { sender.current.wanted == nil && s.screen.isBlack })
        #expect(s.receiver.current.lines == ["Connected to example-mac - direct", "The preview is not shown"])
        s.receiver.want(.hd1080, inUse: true)
        #expect(await arrives(.hd1080, 60))

        sender.stop()
        #expect(await until { s.screen.isBlack && s.why == "example-mac stopped sending." })
    }

    @Test(arguments: [("720p", 138), ("1080p", 118), ("second-key-frame", 118)])
    func theGoodSamplesDecodeToTheirGrey(_ sample: String, _ luma: Int) async throws {
        let s = Setup()
        defer { s.finish() }
        let frames = try Self.frames(sample), wanted = try #require(frames.last).size
        s.receiver.want(wanted, inUse: true)
        #expect(await s.on())
        let raw = await s.connect()
        frames.forEach { raw.send(.frame($0)) }
        #expect(await FeedSenderTests.until(FeedSenderTests.busy) { s.screen.shows(luma, wanted) }, "\(sample)")
        #expect(raw.heard.count == 2, "\(raw.heard)")
    }

    @Test func framesOfBeforeAChangeAreDropped() async throws {
        let s = Setup()
        defer { s.finish() }
        s.receiver.want(.hd1080, inUse: true)
        #expect(await s.on())
        let raw = await s.connect()
        for frame in try Self.frames("720p") { raw.send(.frame(frame)) }
        await Self.pause(200)
        #expect(s.screen.count == 0 && raw.heard.count == 2 && s.receiver.current.state == .connected, "\(raw.heard)")
    }

    @Test func aFrameBeforeOneWasAskedForBreaksTheRules() async throws {
        let s = Setup(inUse: false)
        defer { s.finish() }
        #expect(await s.on())
        let raw = await s.connect()
        #expect(raw.heard.last == "camera 720 0")
        raw.send(.frame(try #require(Self.frames("720p").first)))
        #expect(await until { raw.heard.contains("close 6") }, "\(raw.heard)")
    }

    /// Passes every check, but what should be the picture is noise.
    static func broken(_ time: UInt64, like key: EncodedFrame) throws -> EncodedFrame {
        var data = Data()
        for unit in try H264.split([UInt8](key.picture)[...]) where [7, 8].contains(H264.kind(unit)) {
            data.append(contentsOf: [0, 0, 0, 1])
            data.append(contentsOf: unit)
        }
        data.append(contentsOf: [0, 0, 0, 1, 0x65])
        data.append(contentsOf: [UInt8](repeating: 0xff, count: 40))
        return EncodedFrame(time: time, size: key.size, isKey: true, picture: data)
    }

    @Test func aPictureThatCannotBeDecodedAsksForAKeyFrameAndThenEnds() async throws {
        let s = Setup { $0.key = 0.05 }
        defer { s.finish() }
        #expect(await s.on())
        let raw = await s.connect()
        let good = try #require(Self.frames("720p").first)
        for n in 1...3 {
            raw.send(.frame(try Self.broken(UInt64(n), like: good)))
            if n < 3 { #expect(await until { raw.heard.filter { $0 == "key" }.count == n }, "\(raw.heard)") }
        }
        #expect(await until { raw.heard.suffix(2) == ["close 8", "ended"] }, "\(raw.heard)")
        #expect(s.why == "The picture of example-mac could not be decoded.")
    }

    // MARK: - Trouble on the way

    @Test func aLostConnectionIsBlackWithAReason() async throws {
        let s = Setup()
        defer { s.finish() }
        #expect(await s.on())
        let raw = await s.connect()
        for frame in try Self.frames("720p") { raw.send(.frame(frame)) }
        #expect(await FeedSenderTests.until(FeedSenderTests.busy) { s.screen.shows(138) })
        raw.hangUp()
        #expect(await until { s.screen.isBlack && s.receiver.current.state == .waiting })
        #expect(s.receiver.current.lines == ["Waiting for one of your machines", "The connection to example-mac was lost."])
    }

    @Test func silenceEndsItAndItPings() async {
        let s = Setup { $0.silence = 0.8; $0.ping = 0.2 }
        defer { s.finish() }
        #expect(await s.on())
        let raw = await s.connect()
        #expect(await until { raw.heard.contains("close 7") }, "\(raw.heard)")
        #expect(raw.pings >= 1 && s.why == "example-mac was silent for too long.")
    }

    @Test func noHelloInTimeIsClosedWithoutAByteAlsoWhenItDribbles() async {
        let s = Setup { $0.hello = 0.4; $0.ping = 0.1 }
        defer { s.finish() }
        #expect(await s.on())
        let raw = RawSender(port: s.port)
        for byte in FeedMessage.hello.bytes.prefix(7) {
            raw.send(raw: Data([byte]))
            await Self.pause(100)
        }
        #expect(raw.heard == ["ended"] && raw.bytes == 0, "\(raw.heard)")
    }

    @Test func sleepTellsTheSenderAndReceiveStaysOn() async {
        let s = Setup()
        defer { s.finish() }
        #expect(await s.on())
        let raw = await s.connect()
        s.receiver.sleep()
        #expect(await until { raw.heard.suffix(2) == ["close 9", "ended"] }, "\(raw.heard)")
        s.receiver.wake()
        _ = await s.connect()
    }

    /// Every bad sample against one receiver: each is closed as the protocol asks, and the receiver stays.
    @Test func everyBadSampleIsRefusedAndTheReceiverStays() async throws {
        let s = Setup()
        defer { s.finish() }
        #expect(await s.on())
        let files = Samples.files("to-receiver", ".bin").filter { $0.contains("/bad/") }
        #expect(files.count >= 30)
        for file in files {
            let answer = try Samples.answer(file), data = try Samples.data(file)
            #expect(await until { s.receiver.current.state == .waiting }, "before \(file)")
            let raw = RawSender(port: s.port)
            // HELLO, and the rest once CAMERA is there, as a real sender does.
            let greets = answer.hasPrefix("hello"), hello = FeedMessage.hello.bytes.count
            raw.send(raw: greets ? data.prefix(hello) : data)
            if greets {
                #expect(await until { raw.heard.count == 2 }, "\(file): \(raw.heard)")
                raw.send(raw: data.dropFirst(hello))
            }
            let isCut = answer.contains("cut-short")
            if isCut { raw.endSending() }
            #expect(await until { raw.heard.last == "ended" }, "\(file): \(raw.heard)")
            let said = raw.heard.filter { $0.hasPrefix("close") }
            #expect(said == (answer.contains("error version") ? ["close 2"] : isCut || !greets ? [] : ["close 6"]), "\(file): \(raw.heard)")
        }
        _ = await s.connect()
    }
}

private func until(_ done: () -> Bool) async -> Bool { await FeedSenderTests.until(5, done) }
