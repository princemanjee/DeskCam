import CoreMedia
import Foundation

/// Sends the picture to one of the owner's machines, by docs/protocol.md. Off until `send(to:)`, and nothing
/// about it is stored, so it is off again after a restart. Calls may come from any thread.
public final class FeedSender: FrameSink, @unchecked Sendable {
    public enum State: Equatable, Sendable {
        /// With the reason when it was not the owner who ended it.
        case off(String?)
        case connecting
        /// The owner is being asked on the other machine.
        case waiting
        case connected
        /// It tries again by itself.
        case retrying(String)
    }

    public struct Status: Equatable, Sendable {
        public var state = State.off(nil)
        public var machine: Machine?
        /// What the other machine wants while an app uses its camera; nil when it wants no picture.
        public var wanted: FrameSize?

        public var isOn: Bool {
            if case .off = state { false } else { true }
        }
    }

    /// Seconds; those of the protocol, shorter in tests.
    public struct Limits: Sendable {
        public var connect = 10.0
        public var answer = 15.0
        public var silence = 6.0
        public var ping = 2.0
        public var goodbye = 1.0
        public var identity = 60.0
        public var retry = [1.0, 2, 4, 8, 16, 30]
        public init() {}
    }

    /// Called on any thread.
    public var onChange: ((Status) -> Void)?

    private let queue = DispatchQueue(label: "deskcam.send", qos: .userInteractive)
    private let tailscale: Tailscale
    private let limits: Limits
    private let detour: (@Sendable () -> (bytes: Int, roundTrip: Double))?
    private let route: @Sendable (Machine) -> (address: String, port: UInt16)

    private var status = Status() {
        didSet { if status != oldValue { onChange?(status) } }
    }
    private var link: FeedLink?
    private let closing = DispatchGroup()
    private var wasWelcome = false
    private var isAsleep = false
    private var failures = 0
    /// Changes whenever something planned for later no longer counts.
    private var plan = 0

    private var newest: VideoFrame? // nil while the feed is stopped
    private var black: CVPixelBuffer?
    private var encoder: H264Encoder?
    private var isEncoding = false
    private var needsKey = true
    private var lastPicture: CVPixelBuffer?
    private var lastTime: UInt64 = 0
    private var repeats = 0
    private var encoderFailures = 0
    private var rate = BitRate()
    private var sentSoFar = (frames: 0, bytes: 0)

    /// - detour: only tests have one: a pretended network, what it holds and the seconds there and back.
    /// - route: where a machine is reached; only tests have another one.
    public init(tailscale: Tailscale, limits: Limits = Limits(), detour: (@Sendable () -> (bytes: Int, roundTrip: Double))? = nil,
                route: @escaping @Sendable (Machine) -> (address: String, port: UInt16) = { ($0.address, FeedProtocol.port) }) {
        self.tailscale = tailscale
        self.limits = limits
        self.detour = detour
        self.route = route
    }

    public var current: Status { queue.sync { status } }

    /// All that went out since the start, for measuring.
    public var sent: (frames: Int, bytes: Int) { queue.sync { sentSoFar } }

    /// Switches sending on. Another machine that was being sent to is left.
    public func send(to machine: Machine) {
        H264Encoder.warmUp()
        queue.async { [self] in
            leave(.switchedOff)
            wasWelcome = false
            failures = 0
            isAsleep = false
            status = Status(state: .connecting, machine: machine)
            connect()
        }
    }

    public func stop() {
        queue.async { [self] in switchOff(nil, .switchedOff) }
    }

    /// Stops, and returns when the other machine has been told; after a second at the latest.
    public func stopAndWait() {
        queue.sync { switchOff(nil, .switchedOff) }
        _ = closing.wait(timeout: .now() + limits.goodbye + 0.2)
    }

    /// The Mac is going to sleep.
    public func sleep() {
        queue.sync {
            guard status.isOn, !isAsleep else { return }
            isAsleep = true
            leave(.sleeping)
            status.state = .retrying("This Mac was asleep.")
        }
        _ = closing.wait(timeout: .now() + limits.goodbye + 0.2)
    }

    public func wake() {
        queue.async { [self] in
            defer { isAsleep = false }
            guard isAsleep, status.isOn else { return } // it may have been stopped meanwhile
            failures = 0
            // From here it was the sleep that ended it, so an answer that takes a while is no reason to stop.
            wasWelcome = true
            retry("This Mac was asleep.")
        }
    }

    // MARK: - FrameSink

    public func receive(_ frame: VideoFrame) {
        queue.async { [self] in
            newest = frame
            pump(isTick: true)
        }
    }

    public func feedDidStop() {
        queue.async { [self] in
            newest = nil // so black goes out, not a picture that is no longer shown here
            pump(isTick: false)
        }
    }

    // MARK: - The connection

    private func connect() {
        guard let machine = status.machine else { return }
        let link = FeedLink(queue: queue, limits: limits, detour: detour)
        self.link = link
        rate.connectAgain()
        closing.enter()
        link.onClosed = { [closing] in closing.leave() }
        link.onConnected = { [weak self, weak link] remote in
            guard let self, let link else { return }
            self.identify(remote, link) { link.greet() }
        }
        link.onMessage = { [weak self, weak link] message in
            guard let self, link === self.link else { return }
            self.take(message)
        }
        link.onIdle = { [weak self, weak link] in
            guard let self, link === self.link else { return }
            self.pump(isTick: false)
        }
        link.onEnd = { [weak self, weak link] why in
            guard let self, link === self.link else { return }
            self.ended(why)
        }
        let (address, port) = route(machine)
        link.connect(to: address, port: port)
    }

    /// Goes on only if the owner's chosen machine is at the other end; asks again every minute.
    private func identify(_ remote: String, _ link: FeedLink, then next: @escaping () -> Void) {
        Task { [weak self, weak link, tailscale] in
            let who = await tailscale.identify(remote)
            self?.queue.async { [weak self, weak link] in
                guard let self, let link, link === self.link, let machine = self.status.machine else { return }
                switch who {
                case .allow(machine.id, _): break
                case .allow: return self.leave(for: .unknown)
                case .refuse(let why): return self.leave(for: why)
                }
                next()
                self.queue.asyncAfter(deadline: .now() + self.limits.identity) { [weak self, weak link] in
                    guard let self, let link, link === self.link else { return }
                    self.identify(remote, link) {}
                }
            }
        }
    }

    private func leave(for why: Stranger) {
        let name = status.machine?.name ?? ""
        let text = switch why {
        case .tailscaleOff: "Tailscale is not running."
        case .selfTagged: "This Mac belongs to no user in Tailscale."
        case .unknown: "Tailscale does not know who answered as \(name)."
        case .thisMachine: "That is this Mac itself."
        case .tagged, .shared, .otherUser: "\(name) is not one of your own machines."
        }
        // Not a word to a stranger.
        if wasWelcome && (why == .tailscaleOff || why == .unknown) {
            leave(nil)
            retry(text)
        } else {
            switchOff(text, nil)
        }
    }

    private func take(_ message: FeedMessage) {
        switch message {
        case .wait:
            status.state = .waiting
        case .welcome:
            wasWelcome = true
            failures = 0
            status.state = .connected
        case .camera(let size, let inUse):
            status.wanted = inUse ? size : nil
            needsKey = true
            lastPicture = nil
            pump(isTick: false)
        case .key:
            needsKey = true
            pump(isTick: false)
        case .close(let reason, _):
            closed(reason)
        case .ping, .hello, .frame:
            break
        }
    }

    private func closed(_ number: UInt16) {
        let name = status.machine?.name ?? ""
        let reason = CloseReason(rawValue: number)
        let text = switch reason {
        case .switchedOff: "\(name) switched Receive off."
        case .otherVersion: "\(name) has another version of DeskCam."
        case .notApproved: "\(name) does not allow this Mac to send."
        case .nobodyAnswered: "Nobody answered the question on \(name)."
        case .busy: "\(name) already gets a picture from another machine."
        case .brokeRules: "\(name) did not understand this Mac."
        case .silent: "The connection to \(name) was lost."
        case .codecFailed: "\(name) could not show the picture."
        case .sleeping: "\(name) went to sleep."
        case nil: "\(name) closed the connection (reason \(number))."
        }
        leave(nil)
        if reason == .silent || reason == .sleeping { retry(text) } else { switchOff(text, nil) }
    }

    private func ended(_ why: FeedLink.End) {
        let name = status.machine?.name ?? ""
        leave(nil)
        switch why {
        case .refused(.version): switchOff("\(name) has another version of DeskCam.", nil)
        case .refused(let error): switchOff("\(name) sent something this Mac does not understand (\(error.rawValue)).", nil)
        case .noAnswer, .broken, .silent:
            if wasWelcome {
                retry("The connection to \(name) was lost.")
            } else {
                switchOff("\(name) refused, is off or does not have Receive on.", nil)
            }
        }
    }

    private func retry(_ why: String) {
        status.wanted = nil
        status.state = .retrying(why)
        let wait = limits.retry[min(failures, limits.retry.count - 1)]
        failures += 1
        let plan = plan
        queue.asyncAfter(deadline: .now() + wait) { [weak self] in
            guard let self, self.plan == plan else { return }
            self.connect()
        }
    }

    private func switchOff(_ why: String?, _ reason: CloseReason?) {
        leave(reason)
        guard status.isOn else { return }
        status = Status(state: .off(why), machine: status.machine)
        forgetEncoder()
    }

    /// Ends the connection and whatever was planned.
    private func leave(_ reason: CloseReason?) {
        plan += 1
        link?.close(reason)
        link = nil
        status.wanted = nil
        needsKey = true
        lastPicture = nil
    }

    private func forgetEncoder() {
        encoder = nil
        isEncoding = false
        black = nil
        encoderFailures = 0
        rate = BitRate()
    }

    // MARK: - The picture

    /// Encodes the newest picture, unless too much is still on its way: then it is skipped, and never encoded.
    private func pump(isTick: Bool) {
        guard let link, let size = status.wanted else { return }
        let load = link.load
        let isBehind = load.waiting >= rate.mayWait(roundTrip: load.roundTrip)
        if isTick {
            rate.look(at: Double(DispatchTime.now().uptimeNanoseconds) / 1e9, delivered: load.delivered, isBehind: isBehind,
                      muchWaits: load.waiting >= rate.muchWaits(roundTrip: load.roundTrip))
        }
        guard !isEncoding else { return }
        guard !isBehind else {
            if newest == nil { pumpSoon() }
            return
        }
        guard let picture = newest?.pixelBuffer ?? blackPicture(size),
              CVPixelBufferGetWidth(picture) == size.width, CVPixelBufferGetHeight(picture) == size.height
        else { return } // the feed is about to change its size
        if picture === lastPicture && !needsKey {
            // Again for a second, because the first one after a change is coarse, and for two more on a link so slow
            // that it is not fine by then. After that a still picture costs nothing.
            let second = FrameFeed.framesPerSecond
            guard isTick, repeats < second || (repeats < 3 * second && encoder?.isAsFineAsItGets == false) else { return }
            repeats += 1
        } else {
            repeats = 0
        }

        let bitRate = rate.bits(most: size == .hd1080 ? 10_000_000 : 6_000_000)
        if encoder?.size != size {
            guard let made = try? H264Encoder(size: size, bitRate: bitRate) else { return encoderFailed() }
            encoder = made
            needsKey = true
        }
        guard let encoder else { return }
        encoder.bitRate = bitRate
        lastPicture = picture // also keeps its memory from being drawn into again
        let taken = newest.map { UInt64(max(0, $0.time.seconds * 1_000_000)) } ?? DispatchTime.now().uptimeNanoseconds / 1000
        lastTime = max(lastTime + 1, taken)
        isEncoding = true
        encoder.encode(picture, time: lastTime, asKey: needsKey, most: rate.largestFrame) { [weak self, weak encoder] result in
            self?.queue.async { [weak self] in
                guard let self, encoder === self.encoder else { return }
                self.isEncoding = false
                switch result {
                case .failure: self.encoderFailed()
                case .success(let frame): self.encoded(frame)
                }
            }
        }
    }

    private func encoded(_ frame: EncodedFrame?) {
        encoderFailures = 0
        // CAMERA or KEY may have come meanwhile: then only a key frame of that size may go out.
        guard let frame, let link, frame.size == status.wanted, frame.isKey || !needsKey else {
            lastPicture = nil
            return pumpSoon()
        }
        guard frame.picture.count <= FeedProtocol.maxPicture else {
            rate.halve(from: encoder?.bitRate ?? 0)
            encoder = nil
            needsKey = true
            return pumpSoon()
        }
        needsKey = false
        sentSoFar.frames += 1
        sentSoFar.bytes += frame.picture.count
        link.write(.frame(frame))
    }

    private func encoderFailed() {
        encoder = nil
        needsKey = true
        lastPicture = nil
        encoderFailures += 1
        if encoderFailures >= 3 { switchOff("This Mac could not encode the picture.", .codecFailed) } else { pumpSoon() }
    }

    /// While the feed is stopped there are no ticks to try again with.
    private func pumpSoon() {
        queue.asyncAfter(deadline: .now() + 1.0 / Double(FrameFeed.framesPerSecond)) { [weak self] in self?.pump(isTick: false) }
    }

    private func blackPicture(_ size: FrameSize) -> CVPixelBuffer? {
        if let black, CVPixelBufferGetWidth(black) == size.width { return black }
        black = Composer(size: size).compose(nil, visible: .zero)
        return black
    }
}
