import Foundation
@testable import DeskCamCore

/// The sending side as bare bytes, so that a test can break every rule. It connects to this Mac only.
final class RawSender: @unchecked Sendable {
    let isConnected: Bool
    private let fd: Int32
    private let lock = NSLock()
    private var log: [String] = []
    private var count = 0

    init(port: UInt16) {
        let fd = socket(AF_INET, SOCK_STREAM, 0)
        self.fd = fd
        var there = sockaddr_in()
        there.sin_family = sa_family_t(AF_INET)
        there.sin_addr.s_addr = inet_addr("127.0.0.1")
        there.sin_port = port.bigEndian
        var yes: Int32 = 1
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, 4)
        isConnected = withUnsafePointer(to: &there) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { connect(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) == 0 }
        }
        guard isConnected else { return }
        // It holds this object until the other side ends the connection, so the socket stays open that long.
        Thread.detachNewThread { [self] in
            var reader = FeedReader(side: .sender)
            var buffer = [UInt8](repeating: 0, count: 4096)
            while true {
                let got = recv(fd, &buffer, buffer.count, 0)
                guard got > 0 else { return note("ended") }
                lock.withLock { count += got }
                reader.add(buffer[..<got])
                while let message = try? reader.next() {
                    switch message {
                    case .wait: note("wait")
                    case .welcome: note("welcome")
                    case .camera(let size, let inUse): note("camera \(size.height) \(inUse ? 1 : 0)")
                    case .key: note("key")
                    case .ping: note("ping")
                    case .close(let reason, _): note("close \(reason)")
                    case .hello, .frame: break
                    }
                }
            }
        }
    }

    deinit { close(fd) }

    private func note(_ line: String) { lock.withLock { log.append(line) } }

    /// All but the pings.
    var heard: [String] { lock.withLock { log.filter { $0 != "ping" } } }
    var pings: Int { lock.withLock { log.filter { $0 == "ping" }.count } }
    var bytes: Int { lock.withLock { count } }

    func send(_ message: FeedMessage) { send(raw: message.bytes) }

    func send(raw: Data) {
        raw.withUnsafeBytes {
            var at = 0
            while at < $0.count {
                let sent = Darwin.send(fd, $0.baseAddress! + at, $0.count - at, 0)
                guard sent > 0 else { return }
                at += sent
            }
        }
    }

    /// Nothing more comes, but it still listens.
    func endSending() { shutdown(fd, SHUT_WR) }
    /// Without a word.
    func hangUp() { shutdown(fd, SHUT_RDWR) }
}
