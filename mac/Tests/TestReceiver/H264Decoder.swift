import CoreMedia
import DeskCamCore
import Foundation
import VideoToolbox

/// Turns the frames of docs/protocol.md back into pictures (NV12, video range). Give it only checked frames.
public final class H264Decoder {
    public struct Failed: Error { public let status: OSStatus }

    private var format: CMVideoFormatDescription?
    private var session: VTDecompressionSession?

    public init() {}
    deinit { if let session { VTDecompressionSessionInvalidate(session) } }

    public func decode(_ frame: EncodedFrame) throws -> CVPixelBuffer {
        let units = try H264.split([UInt8](frame.picture)[...])
        if frame.isKey { try open(units.filter { [7, 8].contains(H264.kind($0)) }.map(Array.init)) }
        guard let session, let format else { throw Failed(status: kVTInvalidSessionErr) }

        // Lengths in place of start codes.
        var data = Data()
        for unit in units where [1, 5].contains(H264.kind(unit)) {
            withUnsafeBytes(of: UInt32(unit.count).bigEndian) { data.append(contentsOf: $0) }
            data.append(contentsOf: unit)
        }
        let block = try CMBlockBuffer(length: data.count)
        try data.withUnsafeBytes { try block.replaceDataBytes(with: $0) }
        let sample = try CMSampleBuffer(dataBuffer: block, formatDescription: format, numSamples: 1, sampleTimings: [], sampleSizes: [data.count])

        var result: Result<CVPixelBuffer, Failed> = .failure(Failed(status: kVTVideoDecoderMalfunctionErr))
        // Without flags it returns after the picture is there.
        let status = VTDecompressionSessionDecodeFrame(session, sampleBuffer: sample, flags: [], infoFlagsOut: nil) { status, _, picture, _, _ in
            result = picture.map { .success($0) } ?? .failure(Failed(status: status))
        }
        guard status == noErr else { throw Failed(status: status) }
        return try result.get()
    }

    private func open(_ sets: [[UInt8]]) throws {
        let new = try CMVideoFormatDescription(h264ParameterSets: sets.map { Data($0) }, nalUnitHeaderLength: 4)
        if let session, VTDecompressionSessionCanAcceptFormatDescription(session, formatDescription: new) {
            format = new
            return
        }
        if let session { VTDecompressionSessionInvalidate(session) }
        session = nil
        format = new
        let pixels = [kCVPixelBufferPixelFormatTypeKey: kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
                      kCVPixelBufferIOSurfacePropertiesKey: [:] as CFDictionary] as [CFString: Any]
        let status = VTDecompressionSessionCreate(allocator: nil, formatDescription: new, decoderSpecification: nil,
                                                  imageBufferAttributes: pixels as CFDictionary, outputCallback: nil, decompressionSessionOut: &session)
        guard status == noErr else { throw Failed(status: status) }
    }
}
