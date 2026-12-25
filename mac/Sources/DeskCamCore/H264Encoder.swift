import CoreMedia
import VideoToolbox

/// H.264 for a live picture: one frame in, one frame out, no B pictures, in the form of docs/protocol.md, section 7.
final class H264Encoder {
    struct Failed: Error { let status: OSStatus }

    let size: FrameSize
    /// Bits a second. May change at any time, without a new key frame.
    var bitRate: Int {
        didSet {
            guard bitRate != oldValue else { return }
            lock.withLock { how.bitRate = bitRate }
            if !saysHowCoarse { VTSessionSetProperty(session, key: kVTCompressionPropertyKey_AverageBitRate, value: bitRate as CFNumber) }
        }
    }
    /// A picture that stands still gains nothing from being sent again.
    var isAsFineAsItGets: Bool { !saysHowCoarse || lock.withLock { how.isAsFineAsItGets } }

    private let session: VTCompressionSession
    /// This class says how coarse each picture is, and the encoder's own way of keeping to a bit rate is off: that
    /// makes a frame as large as most of a second of the bit rate when all of the picture changes. An encoder that
    /// cannot be told keeps to the bit rate itself as before, and its frames have no largest size.
    private let saysHowCoarse: Bool
    private let lock = NSLock()
    private var how: Coarseness // under `lock`
    private var lastStamp: Int64 = 0 // under `lock`
    private let again = DispatchQueue(label: "DeskCam.H264Encoder.again", qos: .userInteractive)

    init(size: FrameSize, bitRate: Int) throws {
        self.size = size
        self.bitRate = bitRate
        how = Coarseness(bitRate: bitRate)
        let kind = [kVTVideoEncoderSpecification_EnableLowLatencyRateControl: true] as CFDictionary
        var made: VTCompressionSession?
        let status = VTCompressionSessionCreate(allocator: nil, width: Int32(size.width), height: Int32(size.height),
                                                codecType: kCMVideoCodecType_H264, encoderSpecification: kind,
                                                imageBufferAttributes: nil, compressedDataAllocator: nil,
                                                outputCallback: nil, refcon: nil, compressionSessionOut: &made)
        guard status == noErr, let made else { throw Failed(status: status) }
        session = made
        var answer: CFTypeRef?
        let asked = withUnsafeMutablePointer(to: &answer) {
            VTSessionCopyProperty(made, key: kVTCompressionPropertyKey_SupportsBaseFrameQP, allocator: nil, valueOut: $0)
        }
        saysHowCoarse = asked == noErr && (answer as? Bool) == true
        for (key, value) in [
            (kVTCompressionPropertyKey_RealTime, kCFBooleanTrue!),
            (kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse!),
            (kVTCompressionPropertyKey_ProfileLevel, kVTProfileLevel_H264_High_AutoLevel),
            (kVTCompressionPropertyKey_ExpectedFrameRate, FrameFeed.framesPerSecond as CFNumber),
            (kVTCompressionPropertyKey_AverageBitRate, bitRate as CFNumber),
            // Key frames only when they are asked for: TCP loses nothing.
            (kVTCompressionPropertyKey_MaxKeyFrameInterval, Int32.max as CFNumber),
            (kVTCompressionPropertyKey_ColorPrimaries, kCVImageBufferColorPrimaries_ITU_R_709_2),
            (kVTCompressionPropertyKey_TransferFunction, kCVImageBufferTransferFunction_ITU_R_709_2),
            (kVTCompressionPropertyKey_YCbCrMatrix, kCVImageBufferYCbCrMatrix_ITU_R_709_2),
        ] as [(CFString, CFTypeRef)] {
            let status = VTSessionSetProperty(session, key: key, value: value)
            guard status == noErr else { throw Failed(status: status) }
        }
        // Each picture builds on the one before and on no other. On its own this encoder keeps long-term reference
        // pictures, which the decoder on Linux follows wrongly without a word (docs/protocol.md, section 7). An encoder
        // that does not know this wish still sends to the others.
        VTSessionSetProperty(session, key: kVTCompressionPropertyKey_ReferenceBufferCount, value: 1 as CFNumber)
    }

    deinit { VTCompressionSessionInvalidate(session) }

    /// The first encoder of a program takes a fifth of a second to make its first picture, later ones a tenth of that.
    /// Starts that in the background, once, so that it is over when the first picture is wanted.
    static func warmUp() { _ = warm }
    private static let warm: Void = DispatchQueue.global(qos: .userInitiated).async {
        let size = FrameSize.hd720
        guard let encoder = try? H264Encoder(size: size, bitRate: 6_000_000), let black = Composer(size: size).compose(nil, visible: .zero) else { return }
        encoder.encode(black, time: 1, asKey: true) { _ in withExtendedLifetime(encoder) {} }
    }

    /// Calls `done` once, on another thread; with nil when the encoder left this picture out. One picture at a time:
    /// the next one after `done`.
    /// - most: bytes that the frame may have. A larger one is not given: the picture is encoded again, coarser and as
    ///   a key frame, up to three times. So the frame may be a key frame that was not asked for.
    func encode(_ picture: CVPixelBuffer, time: UInt64, asKey: Bool, most: Int = .max, done: @escaping (Result<EncodedFrame?, Error>) -> Void) {
        if saysHowCoarse { lock.withLock { how.next(at: time, most: most) } }
        encode(picture, time: time, asKey: asKey, most: most, tries: 0, done: done)
    }

    private func encode(_ picture: CVPixelBuffer, time: UInt64, asKey: Bool, most: Int, tries: Int, done: @escaping (Result<EncodedFrame?, Error>) -> Void) {
        // The encoder wants a later time for every picture, also for the same one again. The frame keeps its own.
        let (step, stamp) = lock.withLock {
            lastStamp = max(lastStamp + 1, Int64(time))
            return (how.step, lastStamp)
        }
        var options: [CFString: Any] = [:]
        if asKey { options[kVTEncodeFrameOptionKey_ForceKeyFrame] = true }
        if saysHowCoarse { options[kVTEncodeFrameOptionKey_BaseFrameQP] = step }
        let size = size
        let status = VTCompressionSessionEncodeFrame(
            session, imageBuffer: picture, presentationTimeStamp: CMTime(value: stamp, timescale: 1_000_000),
            duration: .invalid, frameProperties: options.isEmpty ? nil : options as CFDictionary, infoFlagsOut: nil
        ) { [weak self] status, _, sample in
            guard status == noErr else { return done(.failure(Failed(status: status))) }
            guard let sample, CMSampleBufferDataIsReady(sample) else { return done(.success(nil)) }
            let made = Result { try Self.frame(sample, time: time, size: size) }
            guard let self, saysHowCoarse, case .success(let frame) = made else { return done(made.map(Optional.some)) }
            let isTooLarge = lock.withLock {
                if self.how.again(after: frame.picture.count, isKey: frame.isKey, most: most, tries: tries) { return true }
                self.how.made(size: frame.picture.count, isKey: frame.isKey)
                return false
            }
            guard isTooLarge else { return done(.success(frame)) }
            // Not from inside the encoder's own call.
            again.async { self.encode(picture, time: time, asKey: true, most: most, tries: tries + 1, done: done) }
        }
        if status != noErr { done(.failure(Failed(status: status))) }
    }

    /// VideoToolbox puts a 4 byte length before each unit, and keeps SPS and PPS apart.
    private static func frame(_ sample: CMSampleBuffer, time: UInt64, size: FrameSize) throws -> EncodedFrame {
        let details = (CMSampleBufferGetSampleAttachmentsArray(sample, createIfNecessary: false) as? [[CFString: Any]])?.first
        let isKey = !(details?[kCMSampleAttachmentKey_NotSync] as? Bool ?? false)
        guard let block = sample.dataBuffer else { throw Failed(status: kCMBlockBufferNoErr) }
        let units = try block.dataBytes()
        var picture = Data(capacity: units.count + 100)
        if isKey, let format = sample.formatDescription {
            for index in 0..<2 {
                var unit: UnsafePointer<UInt8>?
                var length = 0
                let status = CMVideoFormatDescriptionGetH264ParameterSetAtIndex(format, parameterSetIndex: index, parameterSetPointerOut: &unit,
                                                                                parameterSetSizeOut: &length, parameterSetCountOut: nil, nalUnitHeaderLengthOut: nil)
                guard status == noErr, let unit else { throw Failed(status: status) }
                picture.append(contentsOf: [0, 0, 0, 1])
                picture.append(unit, count: length)
            }
        }
        var at = units.startIndex
        while at + 4 <= units.endIndex {
            let length = units[at..<at + 4].reduce(0) { $0 << 8 | Int($1) }
            at += 4
            guard length <= units.endIndex - at else { throw Failed(status: kVTVideoEncoderMalfunctionErr) }
            picture.append(contentsOf: [0, 0, 0, 1])
            picture.append(units[at..<at + length])
            at += length
        }
        return EncodedFrame(time: time, size: size, isKey: isKey, picture: picture)
    }
}
