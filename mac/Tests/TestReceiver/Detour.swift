import Foundation

/// A bad network between the app and the PC, made on this Mac: it takes connections on 127.0.0.1 and passes them on,
/// late, slowly, or not at all.
///
/// On a real network TCP itself knows how much is on the way. Here the sender's TCP only knows its way to this Mac,
/// where macOS lets half a megabyte wait. So the detour says what it holds (`load`), and the sender adds that.
public final class Detour: @unchecked Sendable {
    public let port: UInt16
    private let listener: Int32
    private let address: String, there: UInt16
    private var bytesPerSecond: Double // under `lock`
    private let wait: Double
    private let lock = NSLock()
    private var broken = false
    private var near: Int32 = -1 // the newest connection of the app
    private var underWay: [(until: Double, bytes: Int)] = [] // from the app; until the PC's word that it came is back

    /// Nothing gets through in either direction, and nobody is told.
    public var isBroken: Bool {
        get { lock.withLock { broken } }
        set { lock.withLock { broken = newValue } }
    }

    /// A second, from the app to the PC, from now on; 0 for as fast as it goes.
    public var kbits: Int {
        get { lock.withLock { Int(bytesPerSecond / 125) } }
        set { lock.withLock { bytesPerSecond = Double(newValue) * 125 } }
    }

    /// Bytes that the app has sent and the PC has not confirmed, and the seconds for the way there and back.
    public var load: (bytes: Int, roundTrip: Double) {
        lock.withLock {
            var unread: Int32 = 0
            var length = socklen_t(4)
            if near >= 0 { getsockopt(near, SOL_SOCKET, SO_NREAD, &unread, &length) }
            if !broken { underWay.removeAll { $0.until < now() } }
            return (Int(unread) + underWay.reduce(0) { $0 + $1.bytes }, 2 * wait)
        }
    }

    /// - kbits: a second, from the app to the PC; 0 for as fast as it goes.
    /// - wait: seconds on the way, in each direction.
    public init(to address: String, port there: UInt16, kbits: Int, wait: Double) throws {
        self.address = address
        self.there = there
        bytesPerSecond = Double(kbits) * 125
        self.wait = wait
        let listener = socket(AF_INET, SOCK_STREAM, 0)
        self.listener = listener
        var here = Self.place("127.0.0.1", 0)
        var length = socklen_t(MemoryLayout<sockaddr_in>.size)
        let bound = withUnsafeMutablePointer(to: &here) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                bind(listener, $0, length) == 0 && listen(listener, 8) == 0 && getsockname(listener, $0, &length) == 0
            }
        }
        guard bound else { throw POSIXError(.EADDRINUSE) }
        port = UInt16(bigEndian: here.sin_port)
        Thread.detachNewThread { [self] in
            while case let near = accept(listener, nil, nil), near >= 0 { Thread.detachNewThread { [self] in join(near) } }
        }
    }

    private static func place(_ address: String, _ port: UInt16) -> sockaddr_in {
        var place = sockaddr_in()
        place.sin_family = sa_family_t(AF_INET)
        place.sin_addr.s_addr = inet_addr(address)
        place.sin_port = port.bigEndian
        return place
    }

    private func join(_ near: Int32) {
        lock.withLock {
            self.near = near
            underWay = []
        }
        whenWhole()
        let far = socket(AF_INET, SOCK_STREAM, 0)
        var place = Self.place(address, there), yes: Int32 = 1
        for fd in [near, far] {
            setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, 4)
            setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, 4)
        }
        let joined = withUnsafePointer(to: &place) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { connect(far, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) == 0 }
        }
        let ends = DispatchGroup()
        if joined {
            for isForward in [true, false] {
                ends.enter()
                Thread.detachNewThread { [self] in
                    isForward ? pass(near, far, isForward: true) : pass(far, near, isForward: false)
                    ends.leave()
                }
            }
        }
        ends.wait()
        lock.withLock { if self.near == near { self.near = -1 } }
        close(near)
        close(far)
    }

    private func pass(_ from: Int32, _ to: Int32, isForward: Bool) {
        // What has been read waits here for its time; another thread hands it on.
        let line = NSCondition()
        nonisolated(unsafe) var waiting: [(due: Double, bytes: [UInt8])] = []
        nonisolated(unsafe) var isOver = false
        let done = DispatchSemaphore(value: 0)
        Thread.detachNewThread { [self] in
            while true {
                line.lock()
                while waiting.isEmpty && !isOver { line.wait() }
                let next = waiting.isEmpty ? nil : waiting.removeFirst()
                line.unlock()
                guard let next else { break }
                rest(until: next.due)
                whenWhole()
                var at = 0
                while at < next.bytes.count {
                    let count = next.bytes.withUnsafeBytes { send(to, $0.baseAddress! + at, $0.count - at, 0) }
                    guard count > 0 else { break }
                    at += count
                }
            }
            shutdown(to, SHUT_WR)
            done.signal()
        }
        var buffer = [UInt8](repeating: 0, count: 4096)
        var free = now() // when the line has carried what was put on it
        while true {
            whenWhole()
            let count = recv(from, &buffer, buffer.count, 0)
            guard count > 0 else { break }
            free = max(free, now())
            if isForward {
                let bytesPerSecond = lock.withLock { self.bytesPerSecond }
                if bytesPerSecond > 0 {
                    free += Double(count) / bytesPerSecond
                    rest(until: free)
                }
                lock.withLock { if near == from { underWay.append((free + 2 * wait, count)) } }
            }
            line.lock()
            waiting.append((free + wait, Array(buffer[..<count])))
            line.signal()
            line.unlock()
        }
        line.lock()
        isOver = true
        line.signal()
        line.unlock()
        done.wait()
    }

    private func whenWhole() { while isBroken { usleep(20_000) } }
    private func rest(until time: Double) {
        let early = time - now()
        if early > 0 { usleep(UInt32(early * 1e6)) }
    }
    private func now() -> Double { Double(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)) / 1e9 }
}
