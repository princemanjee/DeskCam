/// How many bits a second the picture may have: all that is asked for, until the link falls behind. Then what it
/// carried meanwhile is its speed, and the picture gets well under that, because the encoder spends most of a second
/// on one frame when all of the picture changes. A link that keeps up again gets more, bit by bit.
struct BitRate {
    private static let least = 250_000.0
    private static let share = 0.6 // of the link
    private static let enough = 0.3 // seconds of falling behind before it counts
    private static let calm = 3.0 // seconds of keeping up before it gets more
    private static let standstill = 0.5 // seconds without a byte are a break and not a speed

    private var limit = Double.infinity
    private var last: (time: Double, delivered: Int)? // while the link is behind
    private var busy = (time: 0.0, bytes: 0)
    private var quiet = 0.0 // seconds since the last byte, not yet in `busy`
    private var calmSince: Double?

    /// - most: for this size of picture, on a good link.
    func bits(most: Int) -> Int { Int(min(Double(most), limit)) }

    /// Bytes that may be on their way when the next picture is encoded.
    /// - roundTrip: seconds. What is on the wire for so long is no delay of ours.
    func mayWait(roundTrip: Double) -> Int {
        let speed = (limit.isFinite ? limit / Self.share : 10_000_000) / 8
        return Int((limit.isFinite ? min(max(speed * 0.06, 8 * 1024), 64 * 1024) : 64 * 1024) + speed * roundTrip)
    }

    /// Call at every tick.
    /// - time: seconds, on any clock that never goes back.
    /// - delivered: bytes that have left since the start of the connection.
    /// - isBehind: a picture has to be skipped now.
    mutating func look(at time: Double, delivered: Int, isBehind: Bool) {
        guard isBehind else {
            last = nil
            quiet = 0
            guard limit.isFinite else { return }
            guard let since = calmSince else { return calmSince = time }
            guard time - since >= Self.calm else { return }
            busy = (0, 0)
            calmSince = time
            limit *= 1.25
            if limit >= 10_000_000 { limit = .infinity }
            return
        }
        calmSince = nil
        defer { last = (time, delivered) }
        guard let last else { return }
        quiet += time - last.time
        guard delivered > last.delivered else { return }
        if quiet < Self.standstill {
            busy.time += quiet
            busy.bytes += delivered - last.delivered
        }
        quiet = 0
        guard busy.time >= Self.enough else { return }
        limit = min(limit, max(Self.least, Double(busy.bytes) * 8 / busy.time * Self.share))
        busy = (0, 0)
    }

    /// A frame was larger than a message may be.
    mutating func halve(from bits: Int) { limit = max(Self.least, Double(bits) / 2) }

    /// The bytes are counted from 0 again. What is known of the link stays.
    mutating func connectAgain() {
        last = nil
        busy = (0, 0)
        quiet = 0
        calmSince = nil
    }
}
