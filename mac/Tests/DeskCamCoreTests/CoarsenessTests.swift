import Foundation
import Testing
@testable import DeskCamCore

@Suite struct CoarsenessTests {
    /// An encoder that is made up, with the numbers of the real ones at 1920x1080: a picture in which everything is
    /// new costs 1 MB at step 13 and a tenth less with each step, and a picture that is finer than the one before
    /// costs a tenth of a whole one for each step, beside what moves.
    struct Sender {
        static let tick: UInt64 = 33_333
        var how: Coarseness
        var time: UInt64 = 1000
        private var before: Int?
        private let finer: Double // of a whole picture, for each step that a picture is finer than the one before
        private(set) var madeAgain = 0

        init(bitRate: Int, finer: Double = 0.1) {
            how = Coarseness(bitRate: bitRate)
            self.finer = finer
        }

        static func whole(_ step: Int) -> Int { Int(1_000_000 * pow(0.9, Double(step - 13))) }

        /// Frames of a picture of which this share moves. Returns the sizes.
        @discardableResult
        mutating func send(_ frames: Int, moving share: Double = 0.02, most: Int = 100_000) -> [Int] {
            (0..<frames).map { _ in
                time += Self.tick
                how.next(at: time, most: most)
                var size = Int(Double(Self.whole(how.step)) * min(1, share + finer * Double(max(0, (before ?? how.step) - how.step))))
                var isKey = false
                var tries = 0
                while how.again(after: size, isKey: isKey, most: most, tries: tries) {
                    (size, isKey, tries) = (Self.whole(how.step), true, tries + 1)
                    madeAgain += 1
                }
                before = how.step
                how.made(size: size, isKey: isKey)
                return size
            }
        }
    }

    @Test(arguments: [1_500_000, 6_000_000])
    func aPictureThatMovesKeepsToTheBitRate(_ bits: Int) {
        var s = Sender(bitRate: bits)
        s.send(150)
        let rate = Double(s.send(150).reduce(0, +)) * 8 / 5
        #expect((Double(bits) * 0.5...Double(bits) * 1.15).contains(rate), "\(Int(rate)) of \(bits) bits a second")
    }

    /// Each step to a finer picture is a frame too, and none of them is so large that it has to be made again, coarse.
    @Test func aPictureThatStandsStillGetsFineStepByStep() {
        var s = Sender(bitRate: 6_000_000)
        let sizes = s.send(90, moving: 0.0001)
        #expect(s.how.step <= 20, "step \(s.how.step) after 3 seconds")
        #expect(s.madeAgain == 0 && sizes.max()! <= 150_000, "\(s.madeAgain) made again, the largest \(sizes.max()!) bytes")
        // And as fine as it gets where that costs little, as on a page of text.
        var page = Sender(bitRate: 6_000_000, finer: 0.02)
        page.send(90, moving: 0.0001)
        #expect(page.how.isAsFineAsItGets)
    }

    /// On a slow link a frame may be small, and each step to a finer picture is a frame. The picture gets as fine as
    /// such frames allow and stays so: it is not coarse again later, and it says when sending it again gains nothing.
    @Test func onASlowLinkAPictureThatStandsStillGetsAsFineAsTheLinkAllowsAndStaysSo() {
        var s = Sender(bitRate: 1_300_000)
        s.send(1, moving: 1, most: 50_000)
        let first = s.madeAgain
        var steps: [Int] = [], fine: [Bool] = []
        for _ in 0..<600 {
            s.send(1, moving: 0.00001, most: 50_000)
            steps.append(s.how.step)
            fine.append(s.how.isAsFineAsItGets)
        }
        #expect(s.madeAgain == first, "\(s.madeAgain - first) frames were made again, coarse")
        #expect(zip(steps, steps.dropFirst()).allSatisfy { $1 <= $0 }, "it got coarser again: \(steps)")
        // A step finer than 16 would be a frame of more than 75 KB, which is half as much again as a frame may be.
        #expect(steps.last! <= 17, "step \(steps.last!) in the end")
        #expect(fine.firstIndex(of: true).map { $0 < 300 && !fine[$0...].contains(false) } ?? false, "it never says that it is as fine as it gets")
    }

    @Test func oneLargeFrameChangesNothing() {
        var s = Sender(bitRate: 6_000_000)
        s.send(150)
        let before = s.how.step
        s.send(1, moving: 0.2, most: .max)
        #expect(s.how.step <= before + 2)
        s.send(15)
        #expect(abs(s.how.step - before) <= 2)
    }

    /// The frame is made again as a key frame, coarser by as much as it was too large, and a little more.
    @Test func aFrameThatIsTooLargeIsMadeAgainSoThatItIsNot() {
        var s = Sender(bitRate: 10_000_000)
        s.send(150)
        #expect(Sender.whole(s.how.step) > 200_000, "the test needs a picture that is too large at first")
        let size = s.send(1, moving: 1)[0]
        #expect((50_000...100_000).contains(size), "\(size) bytes")
    }

    /// When the link has just fallen behind, little may go. As a key frame the picture would be larger, not smaller.
    @Test func aFrameOfTheUsualSizeIsNotMadeAgain() {
        var s = Sender(bitRate: 6_000_000)
        s.send(1, moving: 1) // a key frame would be about this large
        s.send(150)
        let usual = s.send(1)[0]
        let size = s.send(1, most: usual / 2)[0]
        #expect(s.madeAgain == 1, "only the first of all was made again")
        #expect(size > usual / 2 && size < usual * 2, "\(size) bytes, usually \(usual)")
    }

    @Test func itIsNotMadeAgainForEver() {
        var how = Coarseness(bitRate: 10_000_000)
        how.next(at: 1000, most: 16_000)
        var tries = 0
        while how.again(after: 400_000, isKey: tries > 0, most: 16_000, tries: tries) { tries += 1 }
        #expect(tries <= 3 && how.step <= Coarseness.coarsest)
    }

    /// So much has moved by then that the frame costs nearly what a whole new picture does. What one costs is known
    /// from the last time when everything was new.
    @Test func afterPicturesThatWereSkippedTheNextOneIsCoarseEnoughForItsFrame() {
        var s = Sender(bitRate: 6_000_000)
        s.send(150)
        s.send(1, moving: 1)
        s.send(30)
        #expect(Sender.whole(s.how.step) > 100_000, "the test needs a picture that would be too large")
        s.how.next(at: s.time + 11 * Sender.tick, most: 100_000)
        #expect(Sender.whole(s.how.step) <= 100_000, "\(Sender.whole(s.how.step)) bytes at step \(s.how.step)")
    }

    @Test func withFewerBitsItGetsCoarserAndWithMoreFinerAgain() {
        var s = Sender(bitRate: 6_000_000)
        s.send(150)
        let fine = s.how.step
        s.how.bitRate = 1_500_000
        s.send(60)
        #expect(s.how.step >= fine + 8, "\(s.how.step) after \(fine)")
        s.how.bitRate = 6_000_000
        s.send(90)
        #expect(s.how.step <= fine + 2, "\(s.how.step) after \(fine)")
    }
}
