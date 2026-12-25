import Foundation

/// How coarse each picture is, which is the quantiser of H.264: from 0 to 51. The encoder would keep to a bit rate by
/// itself, but then a picture in which everything is new is as large as most of a second of the bit rate, and nothing
/// can be done about it. So the sender says it for each picture, and no frame is larger than the link carries in a
/// fifth of a second.
/// The same rules as the encoder on Linux has (linux/src/h264.cpp).
struct Coarseness {
    /// A whole new picture of small text at 1920x1080 is about 1 MB at the finest of these and 40 KB at the
    /// coarsest, and each step is a tenth less. Above the coarsest, moving text can hardly be read.
    static let finest = 13, coarsest = 46, first = 34
    private static let smallerByStep = 0.9
    private static let ahead = 0.25 // seconds of the bit rate that frames may be ahead of it
    private static let afterSkipped = 0.6 // of the largest frame there may be
    private static let forgetting = 0.98 // of what is known, with every frame
    private static let worthIt = 0.8 // of a frame: what it may cost at most when it is made again
    private static let still = 1.5 // of the largest frame: what one may be that makes a still picture finer

    /// Bits a second. May change at any time.
    var bitRate: Int
    /// For the next picture.
    private(set) var step = Coarseness.first
    private var owed = 0.0 // bytes that the frames are ahead of the bit rate
    private var last: UInt64 = 0 // the time of the frame before
    private var passed = 0.0 // seconds from the frame before to this one
    private var most = Int.max // bytes that a frame may have, as last said
    private var finer = 0 // by so many steps this picture is finer than the one before
    private var whole = 0.0 // bytes of a picture in which everything is new,
    private var wholeAt = 0 // at this step
    private var keyFrame = 0.0 // bytes of the last key frame,
    private var keyFrameAt = 0 // at this step. Not forgotten.

    init(bitRate: Int) { self.bitRate = bitRate }

    /// Nothing is gained by sending a picture that stands still once more: it is at the finest step, or the next
    /// step would be a frame larger than one may be on this link.
    var isAsFineAsItGets: Bool { step <= Self.finest || (whole > 0 && whole(at: step - 1) / 10 > room(still: true)) }

    /// Bytes that a frame may have which makes the picture finer. Nobody waits for the next picture of one that stands
    /// still, so there it may be half as large again as other frames, which is what the link carries in 0.3 seconds:
    /// a page of small text would never get fine otherwise. A change that comes right behind it is still not half a
    /// second late.
    private func room(still: Bool) -> Double {
        still ? Double(most) * Self.still : min(Double(bitRate) / 8 * Self.ahead / 4, Double(most) * Self.afterSkipped)
    }

    /// What a picture in which everything is new would cost at a step. 0: not known.
    private func whole(at step: Int) -> Double { whole * pow(Self.smallerByStep, Double(step - wholeAt)) }

    /// Call before a picture is encoded; `step` is then for it.
    /// - time: of the picture, in microseconds.
    /// - most: bytes that its frame may have.
    mutating func next(at time: UInt64, most: Int) {
        self.most = most
        passed = last != 0 && time > last ? min(Double(time - last) / 1e6, 1) : 0
        last = time
        // After pictures that were skipped so much has moved that the encoder finds little of it again, and the frame
        // costs nearly what a new picture does. One like that would be the next to make pictures wait.
        let skipped = Int(passed * 30 + 0.5) - 1
        guard skipped > 0 else { return }
        finer = 0
        if skipped == 1 || whole == 0 {
            step += 2 * min(skipped, 4)
        } else {
            while step < Self.coarsest, whole(at: step) > Double(most) * Self.afterSkipped { step += 1 }
        }
        step = min(step, Self.coarsest)
    }

    /// The frame is larger than it may be. True: the same picture is to be encoded again, as a key frame, at what
    /// `step` is now. The first try is never sent, but the encoder builds on it, so only a key frame is right then.
    /// That costs what a whole new picture does. Most frames that are too large are one, but not all: when the link
    /// has just fallen behind, a frame of the usual size is too large. As a key frame it would be larger still, so
    /// it goes as it is.
    /// - tries: how often this picture was encoded again already.
    mutating func again(after size: Int, isKey: Bool, most: Int, tries: Int) -> Bool {
        guard size > most, step < Self.coarsest, tries < 3 else { return false }
        // A frame that is finer than the one before costs more than was thought now and then. Made again it would be
        // a key frame and coarse, and the same would come again. It goes as it is, unless it is far too large.
        if finer > 0, size / 2 <= most { return false }
        // So many steps make a frame smaller by so many times.
        func steps(_ times: Double) -> Int { Int((log(times) / -log(Self.smallerByStep)).rounded(.up)) }
        var coarser = step + steps(Double(size) / Double(max(1, most))) + 2
        if !isKey, keyFrame > 0 {
            // What a key frame costs is known from the last one, and so is the step at which one is small enough.
            coarser = min(max(keyFrameAt + steps(keyFrame / (Double(max(1, most)) * Self.worthIt)), step + 1), Self.coarsest)
            if keyFrame * pow(Self.smallerByStep, Double(coarser - keyFrameAt)) > Double(size) * Self.worthIt { return false }
        }
        step = min(Self.coarsest, coarser)
        finer = 0
        return true
    }

    /// Call with the frame that goes out. It was made at `step`, which is for the next picture after this.
    mutating func made(size bytes: Int, isKey: Bool) {
        let size = Double(bytes), used = step
        // What is known of a whole new picture: a key frame is one, a frame after a finer step is the tenth of one for
        // each step, and no frame is more than one. It is forgotten bit by bit, because the picture may be another by
        // now, but not while nothing moves: it is the same picture then, and forgetting what it costs would make a step
        // finer look cheap, its frame too large, and the picture coarse again as a key frame, for ever.
        if size >= Double(bitRate) / 8 / 30 / 4 { whole *= Self.forgetting }
        if isKey {
            (whole, wholeAt) = (size, used)
            (keyFrame, keyFrameAt) = (size, used)
        } else if finer > 0 {
            (whole, wholeAt) = (size * 10 / Double(finer), used)
        } else if size > whole(at: used) {
            (whole, wholeAt) = (size, used)
        }

        // How coarse the next one is. Frames may be ahead of the bit rate for a while, so one large frame changes
        // nothing; frames that are too large one after the other make it coarser, unless one is large because it is
        // finer than the one before, or a picture that stands still would get finer and coarser for ever; and it gets
        // finer when all is paid and the frame that this takes is not a large one itself.
        let second = Double(bitRate) / 8, ahead = second * Self.ahead, each = second / 30
        owed = max(0, owed - second * passed) + size
        let wasFiner = finer > 0
        finer = 0
        if owed > ahead, size > each, !wasFiner {
            step += owed > 2 * ahead ? 2 : 1
        } else if owed < ahead / 4 {
            // Nearly nothing moves: nobody waits for the next picture, so the frame may be larger and it goes faster.
            let still = size < each / 4
            for steps in [still ? 3 : 1, 1] where step - steps >= Self.finest && whole(at: step - steps) * Double(steps) / 10 <= room(still: still) {
                finer = steps
                break
            }
            step -= finer
        }
        step = min(max(step, Self.finest), Self.coarsest)
    }
}
