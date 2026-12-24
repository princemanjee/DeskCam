import Testing
@testable import DeskCamCore

/// The sender looks at the link 30 times a second; so do these.
@Suite struct BitRateTests {
    static let tick = 1.0 / 30

    /// `seconds` in which the link always has something to carry, and carries `capacity` bits a second.
    static func busy(_ rate: inout BitRate, _ seconds: Double, capacity: Double, from start: Double = 0) -> Double {
        var time = start, bytes = 0.0
        while time < start + seconds {
            rate.look(at: time, delivered: Int(bytes), isBehind: true)
            time += tick
            bytes += capacity / 8 * tick
        }
        return time
    }

    @Test func aFastLinkIsLeftAlone() {
        var rate = BitRate()
        #expect(rate.bits(most: 6_000_000) == 6_000_000)
        // One large frame that takes 100 ms, once a second.
        for second in 0..<20 { _ = Self.busy(&rate, 0.1, capacity: 40_000_000, from: Double(second)) }
        #expect(rate.bits(most: 6_000_000) == 6_000_000 && rate.bits(most: 10_000_000) == 10_000_000)
    }

    @Test func aSlowLinkGetsWellUnderWhatItCarries() {
        var rate = BitRate()
        _ = Self.busy(&rate, 0.5, capacity: 3_000_000)
        #expect((1_200_000...2_400_000).contains(rate.bits(most: 6_000_000)), "\(rate.bits(most: 6_000_000))")
    }

    @Test func aStandstillSaysNothingAboutTheSpeed() {
        var rate = BitRate()
        for i in 0..<300 { rate.look(at: Double(i) * Self.tick, delivered: 5000, isBehind: true) }
        #expect(rate.bits(most: 6_000_000) == 6_000_000)
    }

    @Test func itNeverGoesBelowWhatStillGivesAPicture() {
        var rate = BitRate()
        _ = Self.busy(&rate, 5, capacity: 20_000)
        #expect(rate.bits(most: 6_000_000) >= 200_000)
    }

    @Test func aLinkThatKeepsUpGetsMoreBitByBit() {
        var rate = BitRate()
        let start = Self.busy(&rate, 0.5, capacity: 3_000_000)
        let slow = rate.bits(most: 6_000_000)
        var seen = [slow]
        for i in 0..<1800 {
            rate.look(at: start + Double(i) * Self.tick, delivered: 1_000_000 + i * 1000, isBehind: false)
            if i == 60 { #expect(rate.bits(most: 6_000_000) == slow, "not at once") }
            if rate.bits(most: 6_000_000) != seen.last! { seen.append(rate.bits(most: 6_000_000)) }
        }
        #expect(seen.last == 6_000_000)
        #expect(seen.count > 4 && zip(seen, seen.dropFirst()).allSatisfy { $1 > $0 && Double($1) <= Double($0) * 1.3 }, "\(seen)")
    }

    @Test func aFrameThatIsTooLargeHalvesIt() {
        var rate = BitRate()
        rate.halve(from: 10_000_000)
        #expect(rate.bits(most: 10_000_000) == 5_000_000 && rate.bits(most: 6_000_000) == 5_000_000)
    }

    /// Bytes on the wire are no delay: a relay far away has many of them, and still keeps up.
    @Test func whatMayWaitGrowsWithTheDistanceAndShrinksWithTheSpeed() {
        var rate = BitRate()
        #expect(rate.mayWait(roundTrip: 0) == 64 * 1024)
        #expect(rate.mayWait(roundTrip: 0.1) >= 64 * 1024 + 100_000)
        _ = Self.busy(&rate, 0.5, capacity: 2_000_000)
        #expect((8 * 1024...32 * 1024).contains(rate.mayWait(roundTrip: 0)))
    }
}
