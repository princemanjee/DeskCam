import CoreVideo
import DeskCamCore
import Foundation

/// The receiving side of docs/protocol.md, for tests: it listens, answers, checks every byte and decodes every frame.
/// It is not a camera, and it does not check who sends, so it only ever listens on this Mac itself (127.0.0.1).
public final class TestReceiver: @unchecked Sendable {
    /// What it says to HELLO.
    public enum Answer: Sendable {
        case welcome
        /// The owner is asked, and `allow()` lets the sender in.
        case ask
        case close(CloseReason)
        case hangUp
        case nothing
    }

    public struct Seen: Sendable {
        /// Host clock of this Mac, in microseconds, as in the frame's own time.
        public let arrived: UInt64
        public let time: UInt64
        public let size: FrameSize
        public let isKey: Bool
        public let bytes: Int
        /// Brightness in the middle.
        public let luma: UInt8
    }

    public let port: UInt16

    private let listener: Int32
    private let receiveBuffer: Int32
    private let lock = NSLock()
    private var connection: Int32 = -1
    private var answer: Answer
    private var size: FrameSize
    private var inUse: Bool
    private var reads = true
    private var pings = true
    private var isDone = false
    private var log: [String] = []
    private var seen: [Seen] = []
    private var picture: CVPixelBuffer?
    private var onPicture: ((CVPixelBuffer) -> Void)?

    public init(answer: Answer = .welcome, size: FrameSize = .hd720, inUse: Bool = true, port: UInt16 = 0, receiveBuffer: Int32 = 0) throws {
        self.answer = answer
        self.size = size
        self.inUse = inUse
        self.receiveBuffer = receiveBuffer
        let listener = socket(AF_INET, SOCK_STREAM, 0)
        self.listener = listener
        var yes: Int32 = 1
        setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, 4)
        var here = sockaddr_in()
        here.sin_family = sa_family_t(AF_INET)
        here.sin_addr.s_addr = inet_addr("127.0.0.1")
        here.sin_port = port.bigEndian
        var length = socklen_t(MemoryLayout<sockaddr_in>.size)
        let bound = withUnsafeMutablePointer(to: &here) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                bind(listener, $0, length) == 0 && listen(listener, 4) == 0 && getsockname(listener, $0, &length) == 0
            }
        }
        guard bound else {
            let error = POSIXError(POSIXErrorCode(rawValue: errno) ?? .EIO)
            close(listener)
            throw error
        }
        self.port = UInt16(bigEndian: here.sin_port)
        Thread.detachNewThread { [weak self] in
            while true {
                let fd = accept(listener, nil, nil)
                if fd < 0 { return }
                guard let self else {
                    close(fd)
                    return
                }
                self.serve(fd)
            }
        }
    }

    // MARK: - What the test does

    public func allow() { welcome() }

    public func camera(_ size: FrameSize, inUse: Bool) {
        lock.withLock {
            self.size = size
            self.inUse = inUse
        }
        send(.camera(size, inUse: inUse))
    }

    public func send(_ message: FeedMessage) { send(raw: message.bytes) }

    public func send(raw: Data) {
        lock.withLock {
            guard connection >= 0 else { return }
            _ = raw.withUnsafeBytes { Darwin.send(connection, $0.baseAddress, $0.count, 0) }
        }
    }

    public func answer(_ answer: Answer) { lock.withLock { self.answer = answer } }
    /// Off: like a network that has stopped moving.
    public func setReads(_ on: Bool) { lock.withLock { reads = on } }
    public func setPings(_ on: Bool) { lock.withLock { pings = on } }
    public func hangUp() { lock.withLock { if connection >= 0 { shutdown(connection, SHUT_RDWR) } } }
    public func onPicture(_ call: @escaping (CVPixelBuffer) -> Void) { lock.withLock { onPicture = call } }

    /// Stops listening and closes the connection.
    public func finish() {
        lock.withLock {
            guard !isDone else { return }
            isDone = true
            shutdown(listener, SHUT_RDWR)
            close(listener)
            if connection >= 0 { shutdown(connection, SHUT_RDWR) }
        }
    }

    // MARK: - What it saw

    /// Bytes that have arrived and wait to be read.
    public var unread: Int {
        lock.withLock {
            var bytes: Int32 = 0
            var length = socklen_t(4)
            return getsockopt(connection, SOL_SOCKET, SO_NREAD, &bytes, &length) == 0 ? Int(bytes) : 0
        }
    }

    /// "connected", "hello", "close 1", "ended", "error key"... Not the frames and pings.
    public var events: [String] { lock.withLock { log } }
    public var frames: [Seen] { lock.withLock { seen } }
    public var lastPicture: CVPixelBuffer? { lock.withLock { picture } }

    // MARK: -

    private func note(_ line: String) { lock.withLock { log.append(line) } }

    private func welcome() {
        send(.welcome)
        let (size, inUse) = lock.withLock { (self.size, self.inUse) }
        send(.camera(size, inUse: inUse))
    }

    private func serve(_ fd: Int32) {
        var yes: Int32 = 1
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, 4)
        if receiveBuffer > 0 { // here, because one that is only inherited grows by itself
            var bytes = receiveBuffer
            setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &bytes, 4)
        }
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, 4)
        var wait = timeval(tv_sec: 0, tv_usec: 100_000)
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, socklen_t(MemoryLayout<timeval>.size))
        lock.withLock {
            connection = fd
            log.append("connected")
        }
        defer {
            lock.withLock {
                connection = -1
                log.append("ended")
            }
            close(fd)
        }

        var reader = FeedReader(side: .receiver)
        let decoder = H264Decoder()
        var greeted = false
        var lastPing = ContinuousClock.now
        var buffer = [UInt8](repeating: 0, count: 65536)
        while true {
            let (mayRead, mayPing) = lock.withLock { (reads, pings) }
            if greeted, mayPing, ContinuousClock.now - lastPing > .milliseconds(500) {
                lastPing = .now
                send(.ping)
            }
            guard mayRead else {
                usleep(20_000)
                continue
            }
            let count = recv(fd, &buffer, buffer.count, 0)
            if count < 0 && (errno == EAGAIN || errno == EINTR) { continue }
            guard count > 0 else { return }
            reader.add(buffer[..<count])
            do {
                while let message = try reader.next() {
                    switch message {
                    case .hello:
                        greeted = true
                        note("hello")
                        switch lock.withLock({ answer }) {
                        case .welcome: welcome()
                        case .ask: send(.wait)
                        case .close(let reason):
                            send(.close(reason))
                            return
                        case .hangUp: return
                        case .nothing: break
                        }
                    case .frame(let frame): try show(frame, decoder)
                    case .close(let reason, _):
                        note("close \(reason)")
                        return
                    default: break
                    }
                }
            } catch {
                note("error \((error as? FeedReader.Refused)?.rawValue ?? "\(error)")")
                send(.close(.brokeRules))
                return
            }
        }
    }

    private func show(_ frame: EncodedFrame, _ decoder: H264Decoder) throws {
        let picture = try decoder.decode(frame)
        let arrived = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000
        CVPixelBufferLockBaseAddress(picture, .readOnly)
        let row = CVPixelBufferGetBytesPerRowOfPlane(picture, 0)
        let luma = CVPixelBufferGetBaseAddressOfPlane(picture, 0)!.assumingMemoryBound(to: UInt8.self)[frame.size.height / 2 * row + frame.size.width / 2]
        CVPixelBufferUnlockBaseAddress(picture, .readOnly)
        let call = lock.withLock {
            seen.append(Seen(arrived: arrived, time: frame.time, size: frame.size, isKey: frame.isKey, bytes: frame.picture.count, luma: luma))
            self.picture = picture
            return onPicture
        }
        call?(picture)
    }
}
