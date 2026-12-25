import CoreMedia
import Foundation

/// Receives the picture of another machine of the owner: docs/protocol.md, the receiver's side. Off until `switchOn`,
/// and nothing about that is stored, so it is off again after a restart. Calls may come from any thread.
///
/// The pictures go to `sink` and nowhere else. They never enter a `FrameFeed`, so they are never sent on.
public final class FeedReceiver: @unchecked Sendable {
    public enum State: Equatable, Sendable {
        case off
        case starting
        /// Receive is on, but nothing listens; it looks again by itself.
        case cannot(String)
        /// It listens, and nobody is let in.
        case waiting
        /// The owner is asked about a machine. Another number for every question.
        case asking(Int)
        case connected
    }

    public struct Status: Equatable, Sendable {
        public var state = State.off
        /// Of the machine that asks or is connected; fit for one line.
        public var name = ""
        public var isRelayed: Bool?
        /// The preview is shown, so pictures are asked for.
        public var inUse = false
        /// Why the last picture ended or somebody was refused.
        public var why: String?

        public var isOn: Bool { state != .off }
        public var question: Int? { if case .asking(let number) = state { number } else { nil } }

        /// For the menu.
        public var lines: [String] {
            switch state {
            case .off: return []
            case .starting: return ["Starting to receive"]
            case .cannot(let reason): return ["Cannot receive now", reason]
            case .waiting: return ["Waiting for one of your machines"] + (why.map { [$0] } ?? [])
            case .asking: return ["\(name) asks to send its picture"]
            case .connected:
                let way = isRelayed.map { $0 ? " - relayed, slower" : " - direct" } ?? ""
                return inUse ? ["Receiving from \(name)\(way)"] : ["Connected to \(name)\(way)", "The preview is not shown"]
            }
        }
    }

    /// Seconds; those of the protocol, shorter in tests.
    public struct Limits: Sendable {
        public var hello = 10.0
        public var approval = 120.0
        public var silence = 6.0
        public var ping = 2.0
        public var goodbye = 1.0
        public var identity = 60.0
        /// A new link often starts relayed and turns direct in seconds, so the first look is early.
        public var firstIdentity = 5.0
        /// Between two requests for a key frame.
        public var key = 1.0
        /// How often to look for the address of this Mac, or whether it is still there.
        public var address = 3.0
        public init() {}

        var link: FeedSender.Limits {
            var all = FeedSender.Limits()
            (all.answer, all.silence, all.ping, all.goodbye) = (hello, silence, ping, goodbye)
            return all
        }
    }

    /// One connection.
    private final class Visit: @unchecked Sendable { // used on the queue only
        enum Stage { case checking, hello, asking(Int), live }
        let link: FeedLink
        let remote: String
        var stage = Stage.checking
        var id = "", user: Int64 = 0, name = ""
        var isRelayed: Bool?
        var looks = 0 // changes when a look that was planned no longer counts
        var asked: (size: FrameSize, inUse: Bool)? // the last CAMERA
        var decoder: H264Decoder?
        var waitsForKey = true
        var keyAskedAt: DispatchTime?
        var keyIsPlanned = false
        var failures = 0

        init(link: FeedLink, remote: String) {
            self.link = link
            self.remote = remote
        }

        var isLive: Bool { if case .live = stage { true } else { false } }
        var isKnown: Bool { if case .checking = stage { false } else { true } }
    }

    /// Called on any thread.
    public var onChange: ((Status) -> Void)?
    /// Where the pictures go, on the receiver's queue; `feedDidStop` means black. Set it before `switchOn`.
    public var sink: FrameSink?
    public let allowed: AllowedMachines

    private let queue = DispatchQueue(label: "deskcam.receive", qos: .userInteractive)
    private let tailscale: Tailscale
    private let limits: Limits
    private let place: @Sendable () async -> Result<(String, UInt16), Stranger>
    private let has: @Sendable (String) -> Bool

    private var isOn = false
    private var problem: String? // why nothing listens
    private var why: (text: String, isOfStranger: Bool)?
    private var listener: DispatchSourceRead?
    private var ownAddress = ""
    /// Changes whenever a look for the address that was planned or is under way no longer counts.
    private var plan = 0
    private var visits: [Visit] = []
    private var openLinks = 0
    private let closing = DispatchGroup()
    private var refused: Set<String> = []
    private var questions = 0
    private var wanted = (size: FrameSize.hd720, inUse: false)
    private var receivedSoFar = (frames: 0, bytes: 0)
    private var status = Status() {
        didSet { if status != oldValue { onChange?(status) } }
    }

    /// - place: where to listen; only tests have another place than Tailscale's address.
    /// - has: whether this Mac still has the address; only tests have another answer.
    public init(tailscale: Tailscale, allowed: AllowedMachines, limits: Limits = Limits(),
                has: @escaping @Sendable (String) -> Bool = FeedReceiver.hasAddress,
                place: (@Sendable () async -> Result<(String, UInt16), Stranger>)? = nil) {
        self.tailscale = tailscale
        self.allowed = allowed
        self.limits = limits
        self.has = has
        self.place = place ?? { await tailscale.ownAddress().map { ($0, FeedProtocol.port) } }
    }

    public var current: Status { queue.sync { status } }

    /// All pictures that were shown since the start, for measuring.
    public var received: (frames: Int, bytes: Int) { queue.sync { receivedSoFar } }

    public func switchOn() {
        queue.async { [self] in
            guard !isOn else { return }
            isOn = true
            refused = []
            why = nil
            problem = nil
            sink?.feedDidStop()
            look()
            tell()
        }
    }

    public func switchOff() { queue.async { [self] in end() } }

    /// Switches off, and returns when the other machine has been told; after a second at the latest.
    public func stopAndWait() {
        queue.sync { end() }
        _ = closing.wait(timeout: .now() + limits.goodbye + 0.2)
    }

    /// The picture that is wanted, and whether anybody looks at it.
    public func want(_ size: FrameSize, inUse: Bool) {
        queue.async { [self] in
            wanted = (size, inUse)
            visits.forEach(ask)
            tell()
        }
    }

    /// The owner's answer. Nothing happens when that question is over.
    public func answer(_ question: Int, allow: Bool) {
        queue.async { [self] in
            guard let visit = visits.first(where: { if case .asking(question) = $0.stage { true } else { false } }) else { return }
            if allow {
                allowed.add(.init(id: visit.id, user: visit.user, name: visit.name))
                admit(visit)
            } else {
                refused.insert(visit.id)
                leave(visit, .notApproved, "You refused \(visit.name).")
            }
            tell()
        }
    }

    /// Takes a machine off the list; if it is connected, it is closed.
    public func forget(_ id: String) {
        queue.async { [self] in
            allowed.remove(id)
            for visit in visits where visit.isLive && visit.id == id { leave(visit, .notApproved, "You removed \(visit.name).") }
            tell()
        }
    }

    /// The Mac is going to sleep. Receive stays on.
    public func sleep() {
        queue.sync {
            leaveAll(.sleeping, "This Mac was asleep.")
            tell()
        }
        _ = closing.wait(timeout: .now() + limits.goodbye + 0.2)
    }

    public func wake() {
        queue.async { [self] in
            guard isOn else { return }
            look()
            for visit in visits where visit.isKnown { identify(visit) }
        }
    }

    // MARK: - Listening

    /// Whether this Mac has the address now.
    @Sendable public static func hasAddress(_ address: String) -> Bool {
        var wanted = in_addr(), first: UnsafeMutablePointer<ifaddrs>?
        guard inet_pton(AF_INET, address, &wanted) == 1, getifaddrs(&first) == 0 else { return false }
        defer { freeifaddrs(first) }
        return sequence(first: first, next: { $0?.pointee.ifa_next }).contains { entry in
            guard let here = entry?.pointee.ifa_addr, here.pointee.sa_family == sa_family_t(AF_INET) else { return false }
            return here.withMemoryRebound(to: sockaddr_in.self, capacity: 1) { $0.pointee.sin_addr.s_addr == wanted.s_addr }
        }
    }

    /// Listens if it does not, stops if the address is gone, and looks again later.
    private func look() {
        plan += 1
        let plan = plan
        if listener != nil {
            if has(ownAddress) { return lookLater() }
            stopListening("Tailscale is not running or not connected.")
        }
        Task { [weak self, place] in
            let found = await place()
            self?.queue.async { [weak self] in
                guard let self, self.isOn, self.plan == plan else { return }
                switch found {
                case .success(let (address, port)): self.listen(address, port)
                case .failure(.selfTagged): self.problem = "This Mac belongs to no user in Tailscale."
                case .failure: self.problem = "Tailscale is not running or not connected."
                }
                self.lookLater()
                self.tell()
            }
        }
    }

    private func lookLater() {
        let plan = plan
        queue.asyncAfter(deadline: .now() + limits.address) { [weak self] in
            guard let self, self.isOn, self.plan == plan else { return }
            self.look()
            self.tell()
        }
    }

    private func listen(_ address: String, _ port: UInt16) {
        var here = sockaddr_in()
        here.sin_family = sa_family_t(AF_INET)
        here.sin_port = port.bigEndian
        guard inet_pton(AF_INET, address, &here.sin_addr) == 1, here.sin_addr.s_addr != INADDR_ANY else { return problem = "There is no address to listen on." }
        let fd = socket(AF_INET, SOCK_STREAM, 0)
        var yes: Int32 = 1
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, 4) // or connections that just ended keep the port for a minute
        _ = fcntl(fd, F_SETFL, O_NONBLOCK)
        _ = fcntl(fd, F_SETFD, FD_CLOEXEC)
        let isBound = withUnsafePointer(to: here) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { bind(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) == 0 }
        }
        guard isBound, Darwin.listen(fd, 4) == 0 else {
            let error = errno
            close(fd)
            problem = error == EADDRINUSE ? "Another program uses port \(port)." : "macOS did not let DeskCam listen (\(String(cString: strerror(error))))."
            return
        }
        problem = nil
        ownAddress = address
        let source = DispatchSource.makeReadSource(fileDescriptor: fd, queue: queue)
        source.setEventHandler { [weak self] in self?.accept(fd) }
        source.setCancelHandler { close(fd) }
        listener = source
        source.resume()
    }

    private func stopListening(_ why: String?) {
        // Here and not only in the cancel handler, because from now on nobody may get in.
        listener?.cancel()
        listener = nil
        problem = why
        visits.forEach { leave($0, nil, nil) }
    }

    private func accept(_ listener: Int32) {
        while self.listener != nil {
            var from = sockaddr_in()
            var length = socklen_t(MemoryLayout<sockaddr_in>.size)
            let fd = withUnsafeMutablePointer(to: &from) {
                $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { Darwin.accept(listener, $0, &length) }
            }
            guard fd >= 0 else { return }
            _ = fcntl(fd, F_SETFD, FD_CLOEXEC)
            var text = [CChar](repeating: 0, count: Int(INET_ADDRSTRLEN))
            // All but one are strangers or late.
            guard openLinks < 8, inet_ntop(AF_INET, &from.sin_addr, &text, socklen_t(text.count)) != nil else {
                close(fd)
                continue
            }
            let link = FeedLink(queue: queue, limits: limits.link, accepted: fd)
            let visit = Visit(link: link, remote: "\(String(cString: text)):\(UInt16(bigEndian: from.sin_port))")
            visits.append(visit)
            openLinks += 1
            closing.enter()
            link.onClosed = { [weak self, closing] in
                self?.openLinks -= 1
                closing.leave()
            }
            link.onMessage = { [weak self, weak visit] message in
                guard let self, let visit, self.isHere(visit) else { return }
                self.take(message, from: visit)
                self.tell()
            }
            link.onEnd = { [weak self, weak visit] why in
                guard let self, let visit, self.isHere(visit) else { return }
                self.ended(visit, why)
                self.tell()
            }
            identify(visit)
        }
    }

    private func isHere(_ visit: Visit) -> Bool { visits.contains { $0 === visit } }

    // MARK: - Who is it

    /// Before the first byte, and again every minute.
    private func identify(_ visit: Visit) {
        Task { [weak self, weak visit, tailscale, remote = visit.remote] in
            let who = await tailscale.visitor(remote)
            self?.queue.async { [weak self, weak visit] in
                guard let self, let visit, self.isHere(visit) else { return }
                visit.isKnown ? self.identified(visit, again: who) : self.identified(visit, who)
                self.tell()
            }
        }
    }

    private func identified(_ visit: Visit, _ who: Visitor) {
        guard case .allow(let id, let name) = who.identity else {
            if case .refuse(let stranger) = who.identity { leave(visit, nil, Self.words(stranger)) }
            return
        }
        let old = visits.first(where: \.isKnown)
        (visit.id, visit.user, visit.name, visit.isRelayed) = (id, who.user, shownName(name), who.isRelayed)
        if let old {
            guard old.id == id else {
                visit.link.greet()
                return leave(visit, .busy, nil)
            }
            // After a break in the network it is back before we noticed that its old connection is dead.
            leave(old, .busy, "\(visit.name) connected again.")
        }
        visit.stage = .hello
        visit.link.greet()
        identifyLater(visit, limits.firstIdentity)
    }

    private func identified(_ visit: Visit, again who: Visitor) {
        guard case .allow(visit.id, _) = who.identity, who.user == visit.user else {
            return leave(visit, nil, "Tailscale no longer says that \(visit.name) is yours.")
        }
        visit.isRelayed = who.isRelayed
        identifyLater(visit, limits.identity)
    }

    private func identifyLater(_ visit: Visit, _ seconds: Double) {
        visit.looks += 1
        let looks = visit.looks
        queue.asyncAfter(deadline: .now() + seconds) { [weak self, weak visit] in
            if let self, let visit, self.isHere(visit), visit.looks == looks { self.identify(visit) }
        }
    }

    private static func words(_ stranger: Stranger) -> String {
        switch stranger {
        case .tailscaleOff: "Tailscale did not answer, so a connection was refused."
        case .selfTagged: "This Mac has a Tailscale tag, so it belongs to no user and refuses every connection."
        case .unknown: "A connection was refused: Tailscale does not know who it is."
        case .thisMachine: "A connection from this Mac itself was refused."
        case .tagged: "A connection was refused: that machine has a Tailscale tag."
        case .shared: "A connection was refused: that machine is shared by somebody else."
        case .otherUser: "A connection was refused: that machine is of another Tailscale user."
        }
    }

    // MARK: - One connection

    private func take(_ message: FeedMessage, from visit: Visit) {
        switch message {
        case .hello:
            if refused.contains(visit.id) {
                leave(visit, .notApproved, "\(visit.name) asked again after you refused it.")
            } else if allowed.has(id: visit.id, user: visit.user) {
                admit(visit)
            } else {
                questions += 1
                let question = questions
                visit.stage = .asking(question)
                visit.link.write(.wait)
                queue.asyncAfter(deadline: .now() + limits.approval) { [weak self, weak visit] in
                    guard let self, let visit, self.isHere(visit), case .asking = visit.stage else { return }
                    self.leave(visit, .nobodyAnswered, "Nobody answered whether \(visit.name) may send its picture.")
                    self.tell()
                }
            }
        case .frame(let frame):
            take(frame, from: visit)
        case .close(let reason, _):
            leave(visit, nil, Self.words(reason, visit.name)) // it reads no more, so there is nobody to answer
        case .ping, .wait, .welcome, .camera, .key:
            break
        }
    }

    private static func words(_ reason: UInt16, _ name: String) -> String {
        switch CloseReason(rawValue: reason) {
        case .switchedOff: "\(name) stopped sending."
        case .otherVersion: "\(name) has another version of DeskCam."
        case .brokeRules: "\(name) did not understand this Mac."
        case .silent: "\(name) heard nothing from this Mac for too long."
        case .codecFailed: "\(name) could not encode its picture."
        case .sleeping: "\(name) went to sleep."
        default: "\(name) ended the connection (reason \(reason))."
        }
    }

    private func ended(_ visit: Visit, _ end: FeedLink.End) {
        let isGreeted = visit.isLive || { if case .asking = visit.stage { true } else { false } }()
        let text: String? = switch end {
        case .refused(.version): "\(visit.name) has another version of DeskCam."
        case .refused(let error): "\(visit.name) sent something that breaks the rules (\(error.rawValue))."
        case .silent: isGreeted ? "\(visit.name) was silent for too long." : "\(visit.name) connected but said nothing."
        case .broken, .noAnswer: isGreeted ? "The connection to \(visit.name) was lost." : nil
        }
        leave(visit, nil, text) // the link has said what there is to say
    }

    private func admit(_ visit: Visit) {
        visit.stage = .live
        why = nil
        visit.link.write(.welcome)
        ask(visit)
    }

    /// CAMERA, when something about it is new.
    private func ask(_ visit: Visit) {
        guard visit.isLive, visit.asked == nil || visit.asked! != wanted else { return }
        visit.asked = wanted
        visit.decoder = nil
        visit.waitsForKey = true
        sink?.feedDidStop() // whoever looks next must not see the picture of before
        if wanted.inUse { visit.link.allowFrames() }
        visit.link.write(.camera(wanted.size, inUse: wanted.inUse))
    }

    private func take(_ frame: EncodedFrame, from visit: Visit) {
        // After a CAMERA some frames of before may still arrive.
        guard let asked = visit.asked, asked.inUse, frame.size == asked.size else { return visit.waitsForKey = true }
        guard frame.isKey || !visit.waitsForKey else { return }
        visit.waitsForKey = false
        let decoder = visit.decoder ?? H264Decoder()
        visit.decoder = decoder
        guard let picture = try? decoder.decode(frame),
              CVPixelBufferGetWidth(picture) == asked.size.width, CVPixelBufferGetHeight(picture) == asked.size.height
        else { return failed(visit) }
        visit.failures = 0
        receivedSoFar.frames += 1
        receivedSoFar.bytes += frame.picture.count
        sink?.receive(VideoFrame(pixelBuffer: picture, time: CMClockGetTime(CMClockGetHostTimeClock())))
    }

    private func failed(_ visit: Visit) {
        visit.failures += 1
        visit.decoder = nil
        visit.waitsForKey = true
        if visit.failures >= 3 { return leave(visit, .codecFailed, "The picture of \(visit.name) could not be decoded.") }
        guard !visit.keyIsPlanned else { return }
        visit.keyIsPlanned = true
        let next = visit.keyAskedAt.map { $0 + limits.key } ?? .now()
        queue.asyncAfter(deadline: next) { [weak self, weak visit] in
            guard let self, let visit, self.isHere(visit) else { return }
            visit.keyIsPlanned = false
            guard visit.waitsForKey, visit.asked?.inUse == true else { return }
            visit.keyAskedAt = .now()
            visit.link.write(.key)
        }
    }

    // MARK: - The end

    /// From here on this connection has no say. Without a reason the other side is not told.
    private func leave(_ visit: Visit, _ reason: CloseReason?, _ text: String?) {
        guard isHere(visit) else { return }
        visits.removeAll { $0 === visit }
        visit.decoder = nil
        visit.link.close(reason)
        if visit.isLive { sink?.feedDidStop() }
        // A stranger must not hide why the picture of a known machine ended.
        guard let text, visit.isKnown || why?.isOfStranger ?? true else { return }
        why = (text, !visit.isKnown)
    }

    /// Who has not said HELLO gets not a byte.
    private func leaveAll(_ reason: CloseReason, _ text: String?) {
        for visit in visits {
            switch visit.stage {
            case .checking, .hello: leave(visit, nil, nil)
            case .asking, .live: leave(visit, reason, text)
            }
        }
    }

    private func end() {
        guard isOn else { return }
        isOn = false
        plan += 1
        leaveAll(.switchedOff, nil)
        stopListening(nil)
        sink?.feedDidStop()
        tell()
    }

    private func tell() {
        var new = Status()
        new.inUse = wanted.inUse
        if isOn {
            new.why = why?.text
            new.state = problem.map { .cannot($0) } ?? (listener == nil ? .starting : .waiting)
            for visit in visits {
                switch visit.stage {
                case .checking, .hello: continue
                case .asking(let question): new.state = .asking(question)
                case .live: new.state = .connected
                }
                new.name = visit.name
                new.isRelayed = visit.isRelayed
            }
        }
        status = new
    }
}
