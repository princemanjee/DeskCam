import Foundation

/// The TCP connection between a sender and a receiver, for either side: bytes in and out without ever waiting, pings,
/// silence and a clean end.
/// Everything happens on `queue`, the calls too.
final class FeedLink: @unchecked Sendable {
    enum End {
        /// Nobody answered at the address.
        case noAnswer
        /// The other side ended it without a word, or the network did.
        case broken
        /// Nothing came for too long.
        case silent
        /// The other side sent something that breaks the rules.
        case refused(FeedReader.Refused)
    }

    /// Whom we are connected to, as `address:port`. Nothing has been written yet.
    var onConnected: ((String) -> Void)?
    var onMessage: ((FeedMessage) -> Void)?
    /// All that was written has gone to the network.
    var onIdle: (() -> Void)?
    /// It ended by itself. Not called after `close`.
    var onEnd: ((End) -> Void)?
    /// The socket is closed, however it ended.
    var onClosed: (() -> Void)?

    private let queue: DispatchQueue
    private let limits: FeedSender.Limits
    private let detour: (@Sendable () -> (bytes: Int, roundTrip: Double))?
    private let side: FeedReader.Side
    private let fd: Int32
    private let opened = DispatchTime.now()
    private var reading: DispatchSourceRead?
    private var writing: DispatchSourceWrite?
    private var isWaitingToWrite = true
    private var openSources = 0
    private var clock: DispatchSourceTimer?

    private var reader: FeedReader
    private var out: [Data] = []
    private var written = 0 // of out[0]
    private var handedOver = 0 // to the socket, in all
    private var roundTrip: Double?
    private var isConnected = false
    private var isClosing = false
    private var hasEnded = false
    private var hasGreeted = false
    private var hasAnswer = false // to our HELLO; for a receiver: it has HELLO
    private var lastRead = DispatchTime.now()
    private var lastWrite = DispatchTime.now()

    init(queue: DispatchQueue, limits: FeedSender.Limits, detour: (@Sendable () -> (bytes: Int, roundTrip: Double))?) {
        self.queue = queue
        self.limits = limits
        self.detour = detour
        side = .sender
        reader = FeedReader(side: .sender)
        fd = socket(AF_INET, SOCK_STREAM, 0)
    }

    /// The receiver's end: a connection that was accepted. Nothing is read or written until `greet`.
    init(queue: DispatchQueue, limits: FeedSender.Limits, accepted fd: Int32) {
        self.queue = queue
        self.limits = limits
        detour = nil
        side = .receiver
        reader = FeedReader(side: .receiver)
        reader.mayHaveFrames = false
        self.fd = fd
        isConnected = true
        isWaitingToWrite = false
        setOptions()
        makeSources()
    }

    private func setOptions() {
        // Small, or frames that wait in it are a delay nobody sees.
        for (level, option, value) in [(SOL_SOCKET, SO_SNDBUF, 256 * 1024), (SOL_SOCKET, SO_NOSIGPIPE, 1), (IPPROTO_TCP, TCP_NODELAY, 1)] as [(Int32, Int32, Int32)] {
            var value = value
            setsockopt(fd, level, option, &value, 4)
        }
        _ = fcntl(fd, F_SETFL, O_NONBLOCK)
    }

    private func makeSources() {
        let reading = DispatchSource.makeReadSource(fileDescriptor: fd, queue: queue)
        let writing = DispatchSource.makeWriteSource(fileDescriptor: fd, queue: queue)
        // The handlers keep this object until the socket is closed, so that a last CLOSE still goes out.
        reading.setEventHandler { self.read() }
        writing.setEventHandler { self.isConnected ? self.flush() : self.connected() }
        openSources = 2
        for source in [reading, writing] as [DispatchSourceProtocol] {
            source.setCancelHandler {
                self.openSources -= 1
                guard self.openSources == 0 else { return }
                Darwin.close(self.fd)
                self.onClosed?()
            }
        }
        self.reading = reading
        self.writing = writing
    }

    func connect(to address: String, port: UInt16) {
        var there = sockaddr_in()
        there.sin_family = sa_family_t(AF_INET)
        there.sin_port = port.bigEndian
        guard fd >= 0, inet_pton(AF_INET, address, &there.sin_addr) == 1 else { return end(.noAnswer) }
        setOptions()
        makeSources()

        let result = withUnsafePointer(to: there) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { Darwin.connect(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) }
        }
        let error = errno
        writing?.resume()
        guard result == 0 || error == EINPROGRESS else { return end(.noAnswer) }
        queue.asyncAfter(deadline: .now() + limits.connect) { [weak self] in
            if let self, !self.isConnected { self.end(.noAnswer) }
        }
    }

    struct Load {
        /// Bytes that were written and that the other side does not have yet, as far as it has said.
        var waiting: Int
        /// Bytes that it has.
        var delivered: Int
        /// Seconds there and back when nothing else is in the way.
        var roundTrip: Double
    }

    var load: Load {
        var inSocket: Int32 = 0
        var length = socklen_t(4)
        getsockopt(fd, SOL_SOCKET, SO_NWRITE, &inSocket, &length)
        var info = tcp_connection_info()
        length = socklen_t(MemoryLayout<tcp_connection_info>.size)
        if getsockopt(fd, IPPROTO_TCP, TCP_CONNECTION_INFO, &info, &length) == 0, info.tcpi_srtt > 0 {
            // The least so far, because it grows when our own bytes wait in the network.
            roundTrip = min(roundTrip ?? .infinity, Double(info.tcpi_srtt) / 1000)
        }
        let elsewhere = detour?() ?? (bytes: 0, roundTrip: 0)
        let onTheWay = Int(inSocket) + elsewhere.bytes
        return Load(waiting: out.reduce(-written) { $0 + $1.count } + onTheWay, delivered: handedOver - onTheWay,
                    roundTrip: (roundTrip ?? 0) + elsewhere.roundTrip)
    }

    /// The receiver has asked for frames.
    func allowFrames() { reader.mayHaveFrames = true }

    /// The sender's HELLO, and from now on what the other side says.
    func greet() {
        guard !hasEnded, !isClosing, !hasGreeted else { return }
        hasGreeted = true
        reading?.resume()
        if side == .sender { write(.hello) }
        lastRead = .now()
        let clock = DispatchSource.makeTimerSource(queue: queue)
        let step = min(limits.ping, limits.silence) / 4
        clock.schedule(deadline: .now() + step, repeating: step)
        clock.setEventHandler { [weak self] in self?.tick() }
        clock.resume()
        self.clock = clock
    }

    func write(_ message: FeedMessage) {
        guard !hasEnded, !isClosing else { return }
        out.append(message.bytes)
        flush()
    }

    /// Ends the connection, with a reason if the other side may know that we were there.
    func close(_ reason: CloseReason?) {
        guard !hasEnded, !isClosing else { return }
        guard let reason, hasGreeted else { return finish() }
        // A message that is partly gone must be whole, or CLOSE would be read as a part of it.
        out = out.prefix(written > 0 ? 1 : 0) + [FeedMessage.close(reason).bytes]
        isClosing = true
        clock?.cancel()
        queue.asyncAfter(deadline: .now() + limits.goodbye) { self.finish() }
        flush()
    }

    // MARK: -

    private func connected() {
        var error: Int32 = 0
        var length = socklen_t(4)
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length)
        var there = sockaddr_in()
        length = socklen_t(MemoryLayout<sockaddr_in>.size)
        let known = withUnsafeMutablePointer(to: &there) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { getpeername(fd, $0, &length) == 0 }
        }
        var text = [CChar](repeating: 0, count: Int(INET_ADDRSTRLEN))
        guard error == 0, known, inet_ntop(AF_INET, &there.sin_addr, &text, socklen_t(text.count)) != nil else { return end(.noAnswer) }
        isConnected = true
        waitToWrite(false)
        onConnected?("\(String(cString: text)):\(UInt16(bigEndian: there.sin_port))")
    }

    private func flush() {
        guard !hasEnded, isConnected else { return }
        while let first = out.first {
            let count = first.withUnsafeBytes { Darwin.send(fd, $0.baseAddress! + written, $0.count - written, 0) }
            if count < 0 {
                if errno == EINTR { continue }
                if errno == EAGAIN { return waitToWrite(true) }
                return end(.broken)
            }
            lastWrite = .now()
            written += count
            handedOver += count
            if written == first.count {
                out.removeFirst()
                written = 0
            }
        }
        waitToWrite(false)
        if isClosing {
            // Not closed yet: with unread data TCP would reset the connection, and CLOSE could be lost.
            shutdown(fd, SHUT_WR)
        } else {
            onIdle?()
        }
    }

    private func waitToWrite(_ wait: Bool) {
        guard wait != isWaitingToWrite else { return }
        isWaitingToWrite = wait
        wait ? writing?.resume() : writing?.suspend()
    }

    private func read() {
        var buffer = [UInt8](repeating: 0, count: side == .sender ? 16384 : 65536)
        // Not without end: other connections and the clocks need the queue too. The rest is read at once after them.
        for _ in 0..<64 where !hasEnded {
            let count = recv(fd, &buffer, buffer.count, 0)
            if count < 0 && errno == EINTR { continue }
            if count < 0 && errno == EAGAIN { return }
            guard count > 0 else { return end(.broken) }
            if isClosing { continue } // thrown away
            lastRead = .now()
            reader.add(buffer[..<count])
            do {
                while !hasEnded, !isClosing, let message = try reader.next() {
                    hasAnswer = true
                    onMessage?(message)
                }
            } catch {
                end(.refused(error as! FeedReader.Refused))
            }
        }
    }

    private func tick() {
        let now = DispatchTime.now()
        // Before HELLO every byte would do, and one a second would hold the place for ever.
        let heard = side == .receiver && !hasAnswer ? opened : lastRead
        if now > heard + (hasAnswer ? limits.silence : limits.answer) { return end(.silent) }
        // Nothing goes to somebody who has not said HELLO. A frame still on its way says that we are here.
        if side == .receiver && !hasAnswer { return }
        if out.isEmpty && now > lastWrite + limits.ping { write(.ping) }
    }

    private func end(_ why: End) {
        guard !hasEnded else { return }
        if isClosing { return finish() }
        switch why {
        case .refused(.version): close(.otherVersion)
        case .silent where side == .receiver && !hasAnswer, .refused where side == .receiver && !hasAnswer: finish()
        case .silent: close(.silent)
        case .refused: close(.brokeRules)
        case .noAnswer, .broken: finish()
        }
        onEnd?(why)
    }

    private func finish() {
        guard !hasEnded else { return }
        hasEnded = true
        clock?.cancel()
        guard let reading, let writing else {
            if fd >= 0 { Darwin.close(fd) }
            onClosed?()
            return
        }
        // A suspended source cannot be cancelled to its end.
        if !hasGreeted { reading.resume() }
        waitToWrite(true)
        reading.cancel()
        writing.cancel()
        reading.setEventHandler(handler: nil)
        writing.setEventHandler(handler: nil)
    }
}
