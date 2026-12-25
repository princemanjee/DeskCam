import Foundation

/// Takes the bytes of one connection and gives checked messages. Everything from the network is untrusted:
/// the checks are those of docs/protocol.md, section 8, in its order. After an error, close the connection.
public struct FeedReader {
    /// The side that reads.
    public enum Side: Sendable { case sender, receiver }

    /// The names of docs/protocol.md. "cut-short" is not here: ask `isInsideMessage` when the connection ends.
    public enum Refused: String, Error {
        case wrongMessage = "wrong-message"
        case reserved, length, magic, version, value, size, time, key
        case startCode = "start-code"
        case nal, sps
        case spsSize = "sps-size"
    }

    /// A receiver that has not asked for frames yet sets this to false.
    public var mayHaveFrames = true

    private var bytes: [UInt8] = []
    private var at = 0
    private var allowed: Set<UInt8>
    private var last: (time: UInt64, size: FrameSize)?

    public init(side: Side) {
        allowed = side == .receiver ? [1] : [2, 3, 7, 8]
    }

    public mutating func add(_ data: some Collection<UInt8>) {
        if at > 0 {
            bytes.removeFirst(at)
            at = 0
        }
        bytes.append(contentsOf: data)
    }

    /// Some bytes are left that are not a whole message.
    public var isInsideMessage: Bool { at < bytes.count }

    /// The next whole message, or nil when more bytes are needed.
    public mutating func next() throws -> FeedMessage? {
        guard bytes.count - at >= FeedProtocol.headerBytes else { return nil }
        let type = bytes[at]
        try need(allowed.contains(type) && (type != 5 || mayHaveFrames), .wrongMessage)
        try need(bytes[at + 1] == 0 && bytes[at + 2] == 0 && bytes[at + 3] == 0, .reserved)
        let length = Int(number(at + 4, UInt32.self))
        let limits = switch type {
        case 1, 4: 8...8
        case 3, 8: 4...4
        case 5: (FeedProtocol.frameHeadBytes + 5)...FeedProtocol.maxFrameBody
        default: 0...0
        }
        try need(limits.contains(length), .length)
        let body = at + FeedProtocol.headerBytes
        guard bytes.count - body >= length else { return nil }
        at = body + length

        switch type {
        case 1:
            try need(bytes[body..<body + 4].elementsEqual("DCAM".utf8), .magic)
            try checkVersion(body + 4)
            allowed = [5, 7, 8]
            return .hello
        case 2:
            allowed = [3, 7, 8]
            return .wait
        case 3:
            try checkVersion(body)
            allowed = [4, 7, 8]
            return .welcome
        case 4:
            try need(bytes[(body + 5)..<(body + 8)].allSatisfy { $0 == 0 }, .reserved)
            try need(bytes[body + 4] <= 1, .value)
            allowed = [4, 6, 7, 8]
            return .camera(try size(body), inUse: bytes[body + 4] == 1)
        case 5: return .frame(try frame(body, at))
        case 6: return .key
        case 7: return .ping
        default: return .close(reason: number(body, UInt16.self), version: number(body + 2, UInt16.self))
        }
    }

    private mutating func frame(_ body: Int, _ end: Int) throws -> EncodedFrame {
        let time = number(body, UInt64.self)
        try need(bytes[(body + 13)..<(body + 16)].allSatisfy { $0 == 0 }, .reserved)
        try need(bytes[body + 12] <= 1, .value)
        let isKey = bytes[body + 12] == 1
        let size = try size(body + 8)
        try need(time < 1 << 63 && last.map { time > $0.time } ?? true, .time)
        try need(isKey || last?.size == size, .key)
        let picture = bytes[(body + FeedProtocol.frameHeadBytes)..<end]
        try H264.check(picture, isKey: isKey, size: size)
        last = (time, size)
        return EncodedFrame(time: time, size: size, isKey: isKey, picture: Data(picture))
    }

    private func checkVersion(_ at: Int) throws {
        try need(number(at, UInt16.self) == FeedProtocol.version, .version)
        try need(number(at + 2, UInt16.self) == 0, .reserved)
    }

    private func size(_ at: Int) throws -> FrameSize {
        let size = FrameSize(width: Int(number(at, UInt16.self)), height: Int(number(at + 2, UInt16.self)))
        try need(size == .hd720 || size == .hd1080, .size)
        return size
    }

    private func number<T: FixedWidthInteger>(_ at: Int, _: T.Type) -> T {
        (0..<MemoryLayout<T>.size).reduce(0) { $0 | T(bytes[at + $1]) << ($1 * 8) }
    }
}

func need(_ ok: Bool, _ error: FeedReader.Refused) throws {
    if !ok { throw error }
}
