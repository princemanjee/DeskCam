/// How many bits a second the picture may have: all that is asked for, until the link falls behind. Then what it
/// carried meanwhile is its speed, and the picture gets well under that, because the encoder spends most of a second
/// on one frame when all of the picture changes. A link that keeps up again gets more, step by step: a slow time of
/// ten seconds must not leave the picture coarse for a minute.
/// The same rules as src/core/bit_rate.cpp on Windows and Linux.
struct BitRate {
    private static let full = 10_000_000.0
    private static let least = 250_000.0
    private static let share = 0.6 // of the link
    private static let enough = 0.3 // seconds of a full link before it counts
    private static let forget = 1.0 // seconds of an empty link after which the full ones before say nothing
    private static let calm = 1.0 // seconds of keeping up before it gets more,
    private static let step = 0.5 // and from one step to the next
    private static let more = 1.5 // times as much with each step
    private static let standstill = 0.5 // seconds without a byte are a break and not a speed
    private static let frame = 0.2 // seconds that one frame may take on the link
    private static let glance = 0.06 // seconds of a full link that say enough for that
    private static let taken = 500_000.0 // bytes a second that a link is taken to carry for one frame, at most
    private static let leastFrame = 16.0 * 1024
    private static let mostWaiting = 64.0 * 1024, leastWaiting = 8.0 * 1024

    private var limit = Double.infinity
    private var last: (time: Double, delivered: Int)? // while the link is full
    private var busy = (time: 0.0, bytes: 0.0)
    private var skipped = false // in that time a picture was skipped
    private var quiet = 0.0 // seconds since the last byte, not yet in `busy`
    private var calmSince: Double?, emptySince: Double?
    private var rising = false // it got more, and has kept up since

    /// - most: for this size of picture, on a good link.
    func bits(most: Int) -> Int { Int(min(Double(most), limit)) }

    /// Bytes a second that the link is taken to carry.
    private var speed: Double { (limit.isFinite ? limit / Self.share : Self.full) / 8 }

    /// Bytes that may wait beside those that are on the wire.
    private var room: Double { limit.isFinite ? min(max(speed * 0.06, Self.leastWaiting), Self.mostWaiting) : Self.mostWaiting }

    /// Bytes that may be on their way when the next picture is encoded.
    /// - roundTrip: seconds. What is on the wire for so long is no delay of ours.
    func mayWait(roundTrip: Double) -> Int { Int(room + speed * roundTrip) }

    /// With so many bytes on their way the link has had something to carry all the time, though no picture is
    /// skipped yet. Less than `mayWait`.
    func muchWaits(roundTrip: Double) -> Int { Int(room / 2 + speed * roundTrip) }

    /// Bytes that one frame may have: what the link carries in a fifth of a second, and a link of which nothing is
    /// known is taken for one of 4 Mbit/s, so 100 KB at most. A larger one makes the picture
    /// late by itself, however empty the link is.
    var largestFrame: Int {
        // A link of which nothing is known may have got slow since it last had much to carry, so a frame is never more
        // than a link of 4 Mbit/s carries in that time.
        var speed = min(speed, Self.taken)
        // A link that has just fallen behind is slower than was thought. How slow is not settled yet, but a frame is
        // sent now.
        if skipped, busy.time >= Self.glance { speed = min(speed, busy.bytes / busy.time) }
        return Int(max(speed * Self.frame, Self.leastFrame))
    }

    /// Call at every tick.
    /// - time: seconds, on any clock that never goes back.
    /// - delivered: bytes that arrived since the start of the connection.
    /// - isBehind: `mayWait` or more are on their way, so a picture has to be skipped now.
    /// - muchWaits: `muchWaits` or more are.
    mutating func look(at time: Double, delivered: Int, isBehind: Bool, muchWaits: Bool = false) {
        if isBehind {
            calmSince = nil
            rising = false
        } else if limit.isFinite {
            // It keeps up, also while much waits: with few bits a second, one frame of the usual size is much.
            if calmSince == nil { calmSince = time }
            if time - calmSince! >= (rising ? Self.step : Self.calm) {
                forgetBusy()
                calmSince = time
                rising = true
                limit *= Self.more
                if limit >= Self.full { limit = .infinity }
            }
        }
        guard isBehind || muchWaits else {
            last = nil
            quiet = 0
            if emptySince == nil { emptySince = time }
            if time - emptySince! >= Self.forget { forgetBusy() }
            return
        }
        emptySince = nil
        skipped = skipped || isBehind
        let before = last
        last = (time, delivered)
        guard let before else { return }
        quiet += time - before.time
        guard delivered > before.delivered else { return }
        if quiet < Self.standstill {
            busy.time += quiet
            busy.bytes += Double(delivered - before.delivered)
        }
        quiet = 0
        guard busy.time >= Self.enough else { return }
        guard skipped else {
            // Full, but it keeps up. Only the newest second is kept, for when it does not.
            if busy.time > 1 { busy = (busy.time / 2, busy.bytes / 2) }
            return
        }
        limit = min(limit, max(Self.least, busy.bytes * 8 / busy.time * Self.share))
        forgetBusy()
    }

    private mutating func forgetBusy() {
        busy = (0, 0)
        skipped = false
    }

    /// A frame was larger than a message may be.
    mutating func halve(from bits: Int) { limit = max(Self.least, Double(bits) / 2) }

    /// The bytes are counted from 0 again. What is known of the link stays.
    mutating func connectAgain() {
        last = nil
        forgetBusy()
        quiet = 0
        calmSince = nil
        emptySince = nil
        rising = false
    }
}
