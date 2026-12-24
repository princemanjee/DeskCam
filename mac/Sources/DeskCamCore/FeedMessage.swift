import Foundation

/// The numbers of docs/protocol.md, version 1.
public enum FeedProtocol {
    public static let version: UInt16 = 1
    public static let port: UInt16 = 47653
    static let headerBytes = 8
    static let frameHeadBytes = 16
    static let maxFrameBody = 2 * 1024 * 1024
    static let maxPicture = maxFrameBody - frameHeadBytes
}

/// Why a side closed the connection.
public enum CloseReason: UInt16, Sendable {
    case switchedOff = 1, otherVersion, notApproved, nobodyAnswered, busy, brokeRules, silent, codecFailed, sleeping
}

public struct EncodedFrame: Sendable {
    /// Microseconds, on any clock that never goes back.
    public let time: UInt64
    public let size: FrameSize
    public let isKey: Bool
    /// H.264, Annex B.
    public let picture: Data
}

public enum FeedMessage: Sendable {
    case hello
    case wait
    case welcome
    case camera(FrameSize, inUse: Bool)
    case frame(EncodedFrame)
    case key
    case ping
    /// The reason as a number: a later version may have others.
    case close(reason: UInt16, version: UInt16)

    public static func close(_ reason: CloseReason) -> FeedMessage {
        .close(reason: reason.rawValue, version: FeedProtocol.version)
    }

    /// Header and body, as they go over the network.
    public var bytes: Data {
        var body = Data()
        let type: UInt8
        switch self {
        case .hello:
            type = 1
            body.append(contentsOf: "DCAM".utf8)
            body.append(number: FeedProtocol.version)
            body.append(number: UInt16(0))
        case .wait:
            type = 2
        case .welcome:
            type = 3
            body.append(number: FeedProtocol.version)
            body.append(number: UInt16(0))
        case .camera(let size, let inUse):
            type = 4
            body.append(number: UInt16(size.width))
            body.append(number: UInt16(size.height))
            body.append(contentsOf: [inUse ? 1 : 0, 0, 0, 0])
        case .frame(let frame):
            type = 5
            body.reserveCapacity(FeedProtocol.frameHeadBytes + frame.picture.count)
            body.append(number: frame.time)
            body.append(number: UInt16(frame.size.width))
            body.append(number: UInt16(frame.size.height))
            body.append(contentsOf: [frame.isKey ? 1 : 0, 0, 0, 0])
            body.append(frame.picture)
        case .key:
            type = 6
        case .ping:
            type = 7
        case .close(let reason, let version):
            type = 8
            body.append(number: reason)
            body.append(number: version)
        }
        var all = Data([type, 0, 0, 0])
        all.append(number: UInt32(body.count))
        all.append(body)
        return all
    }
}

private extension Data {
    mutating func append<T: FixedWidthInteger>(number: T) {
        Swift.withUnsafeBytes(of: number.littleEndian) { append(contentsOf: $0) }
    }
}
