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
        var full = 0.0
        for i in 0..<1800 {
            rate.look(at: start + Double(i) * Self.tick, delivered: 1_000_000 + i * 1000, isBehind: false)
            if i == 25 { #expect(rate.bits(most: 6_000_000) == slow, "not at once") }
            if rate.bits(most: 6_000_000) != seen.last! {
                seen.append(rate.bits(most: 6_000_000))
                if seen.last == 6_000_000 { full = Double(i) * Self.tick }
            }
        }
        #expect(seen.last == 6_000_000)
        #expect(seen.count > 3 && zip(seen, seen.dropFirst()).allSatisfy { $1 > $0 && Double($1) <= Double($0) * 1.6 }, "\(seen)")
        #expect(full < 4, "soon enough that a picture is sharp again within 5 seconds")
    }

    /// Each time it got more than the link carries, it falls behind again and starts from what the link carried.
    @Test func aLinkThatStaysSlowKeepsItsPictureUnderWhatItCarries() {
        var rate = BitRate()
        var time = Self.busy(&rate, 0.5, capacity: 3_000_000)
        var bytes = 1_000_000
        for _ in 0..<5 {
            while rate.bits(most: 6_000_000) < 3_000_000 {
                rate.look(at: time, delivered: bytes, isBehind: false)
                time += Self.tick
            }
            time = Self.busy(&rate, 0.5, capacity: 3_000_000, from: time)
            bytes += 1_000_000
            #expect(rate.bits(most: 6_000_000) <= 2_400_000)
        }
    }

    /// Between the pictures that are skipped there are some that are not, while much still waits. The link is as full then.
    @Test func aLinkThatIsFullButSkipsOnlyNowAndThenIsFoundSlow() {
        var rate = BitRate()
        for i in 0..<30 {
            rate.look(at: Double(i) * Self.tick, delivered: Int(Double(i) * 3e6 / 8 * Self.tick), isBehind: i % 4 == 0, muchWaits: true)
        }
        #expect((1_200_000...2_400_000).contains(rate.bits(most: 6_000_000)), "\(rate.bits(most: 6_000_000))")
    }

    @Test func aLinkThatIsFullAndSkipsNothingIsLeftAlone() {
        var rate = BitRate()
        for i in 0..<300 {
            rate.look(at: Double(i) * Self.tick, delivered: Int(Double(i) * 3e6 / 8 * Self.tick), isBehind: false, muchWaits: true)
        }
        #expect(rate.bits(most: 6_000_000) == 6_000_000)
    }

    /// The link was full at 2 Mbit/s, kept up, and was empty for two seconds. Then it falls behind while it carries 8.
    /// Only that counts: what it carried before the empty time is from another moment, and would make it look slow.
    @Test func aFullLinkOfBeforeAnEmptyTimeSaysNothing() {
        var rate = BitRate()
        var time = 0.0, bytes = 0.0
        while time < 0.9 {
            rate.look(at: time, delivered: Int(bytes), isBehind: false, muchWaits: true)
            (time, bytes) = (time + Self.tick, bytes + 2e6 / 8 * Self.tick)
        }
        while time < 2.9 {
            rate.look(at: time, delivered: Int(bytes), isBehind: false, muchWaits: false)
            time += Self.tick
        }
        while time < 3.3 {
            rate.look(at: time, delivered: Int(bytes), isBehind: true, muchWaits: true)
            (time, bytes) = (time + Self.tick, bytes + 8e6 / 8 * Self.tick)
        }
        #expect((4_000_000...5_200_000).contains(rate.bits(most: 10_000_000)), "\(rate.bits(most: 10_000_000)) bits a second")
    }

    /// One large frame every 5 seconds says nothing about the link, however often it comes.
    @Test func aLargeFrameNowAndThenIsForgotten() {
        var rate = BitRate()
        var bytes = 0.0
        for second in stride(from: 0, to: 60, by: 5) {
            var time = Double(second)
            for _ in 0..<4 {
                rate.look(at: time, delivered: Int(bytes), isBehind: true)
                time += Self.tick
                bytes += 3e6 / 8 * Self.tick
            }
            while time < Double(second + 5) {
                rate.look(at: time, delivered: Int(bytes), isBehind: false)
                time += Self.tick
            }
        }
        #expect(rate.bits(most: 6_000_000) == 6_000_000)
    }

    @Test func oneFrameMayBeWhatTheLinkCarriesInAFifthOfASecond() {
        var rate = BitRate()
        // Of 4 Mbit/s, as long as nothing is known: the link may have got slow since it last had much to carry.
        #expect(rate.largestFrame == 100_000)
        // It has just fallen behind, at 2 Mbit/s: that counts at once, before the bit rate follows.
        for i in 0..<4 { rate.look(at: Double(i) * Self.tick, delivered: Int(Double(i) * 2e6 / 8 * Self.tick), isBehind: true) }
        #expect(rate.bits(most: 10_000_000) == 10_000_000)
        #expect((45_000...55_000).contains(rate.largestFrame), "\(rate.largestFrame)")
        _ = Self.busy(&rate, 0.5, capacity: 2_000_000, from: 1)
        #expect(rate.bits(most: 10_000_000) <= 1_200_000)
        #expect((45_000...55_000).contains(rate.largestFrame), "\(rate.largestFrame)")
    }

    /// With few bits a second, one frame of the usual size is much already. That is no reason to stay coarse.
    @Test func aLinkThatKeepsUpGetsMoreAlsoWhileMuchWaitsNowAndThen() {
        var rate = BitRate()
        let start = Self.busy(&rate, 0.5, capacity: 3_000_000)
        var full: Double?
        for i in 0..<300 where full == nil {
            rate.look(at: start + Double(i) * Self.tick, delivered: 1_000_000 + i * 5000, isBehind: false, muchWaits: i % 10 < 2)
            if rate.bits(most: 6_000_000) == 6_000_000 { full = Double(i) * Self.tick }
        }
        #expect(full != nil && full! < 4, "\(String(describing: full))")
    }

    @Test func muchWaitsBeforeAPictureIsSkipped() {
        let rate = BitRate()
        for roundTrip in [0.0, 0.032, 0.2] {
            #expect(rate.muchWaits(roundTrip: roundTrip) < rate.mayWait(roundTrip: roundTrip))
            #expect(rate.muchWaits(roundTrip: roundTrip) >= Int(10e6 / 8 * roundTrip), "more than is on the wire anyway")
        }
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
