import DeskCamCore
import ScreenCaptureKit

/// One running capture of one window or monitor, feeding a `FrameFeed`.
final class ScreenCapture: NSObject, SCStreamOutput, SCStreamDelegate {
    /// Called on any thread when macOS ends the capture. Not called after `cancel`.
    var onEnded: ((Error) -> Void)?

    private let filter: SCContentFilter
    private let feed: FrameFeed
    private let queue = DispatchQueue(label: "deskcam.capture", qos: .userInteractive)
    private var stream: SCStream?

    private let lock = NSLock()
    private var cancelled = false
    private var bar: CGFloat?
    private var picture: SourcePicture? // the newest; a still window sends only one

    // Only used on `queue`.
    private var surface: FrameSize
    private var resizing = false

    init(filter: SCContentFilter, feed: FrameFeed) {
        self.filter = filter
        self.feed = feed
        surface = Self.pixels(filter.contentRect.size, CGFloat(filter.pointPixelScale))
    }

    /// Height to leave out, or nil while it is not known. Until then nothing is shown of this capture, so that
    /// its title bar is never seen, and a source still on show is not cut to the measure of this one.
    var titleBar: CGFloat? {
        get { lock.withLock { bar } }
        set {
            lock.withLock {
                bar = newValue
                deliver()
            }
        }
    }

    func start() async throws {
        let stream = SCStream(filter: filter, configuration: configuration(surface), delegate: self)
        try stream.addStreamOutput(self, type: .screen, sampleHandlerQueue: queue)
        self.stream = stream
        try await stream.startCapture()
    }

    /// After this returns, the feed gets nothing more from this capture.
    func cancel() {
        lock.withLock {
            cancelled = true
            picture = nil
        }
    }

    func stop() async {
        cancel()
        try? await stream?.stopCapture() // fails when macOS already stopped it
    }

    // MARK: - ScreenCaptureKit

    func stream(_ stream: SCStream, didOutputSampleBuffer sample: CMSampleBuffer, of type: SCStreamOutputType) {
        guard type == .screen, let buffer = sample.imageBuffer,
              let details = (CMSampleBufferGetSampleAttachmentsArray(sample, createIfNecessary: false) as? [[SCStreamFrameInfo: Any]])?.first,
              details[.status] as? Int == SCFrameStatus.complete.rawValue || details[.status] as? Int == SCFrameStatus.started.rawValue,
              let content = Self.rect(details[.contentRect]), content.width > 0
        else { return }
        let pixelsPerPoint = details[.scaleFactor] as? CGFloat ?? 1
        let contentScale = details[.contentScale] as? CGFloat ?? 1

        lock.withLock {
            picture = SourcePicture(pixelBuffer: buffer, content: content, pixelsPerPoint: pixelsPerPoint, contentScale: contentScale)
            deliver()
        }

        // The picture is right at any surface size; matching the source keeps it sharp.
        let wanted = Self.pixels(CGSize(width: content.width / contentScale, height: content.height / contentScale), pixelsPerPoint)
        if wanted != surface && !resizing {
            resizing = true
            stream.updateConfiguration(configuration(wanted)) { [self] error in
                queue.async { [self] in
                    resizing = false
                    if error == nil { surface = wanted }
                }
            }
        }
    }

    func stream(_ stream: SCStream, didStopWithError error: Error) {
        if !lock.withLock({ cancelled }) { onEnded?(error) }
    }

    // MARK: -

    /// Call with the lock held.
    private func deliver() {
        guard !cancelled, let bar, let picture else { return }
        feed.titleBar = bar
        feed.show(picture)
    }

    private func configuration(_ size: FrameSize) -> SCStreamConfiguration {
        let c = SCStreamConfiguration()
        c.width = size.width
        c.height = size.height
        c.pixelFormat = kCVPixelFormatType_32BGRA
        c.colorSpaceName = CGColorSpace.sRGB
        // Faster than the feed, so that each of its ticks finds a fresh picture.
        c.minimumFrameInterval = CMTime(value: 1, timescale: 60)
        c.queueDepth = 5
        c.scalesToFit = false
        c.ignoreShadowsSingleWindow = true
        c.ignoreGlobalClipSingleWindow = true
        // Sheets and pop-ups would grow the picture and hide where the window's own top edge is.
        c.includeChildWindows = false
        return c
    }

    private static func pixels(_ points: CGSize, _ scale: CGFloat) -> FrameSize {
        func side(_ v: CGFloat) -> Int { min(max(Int((v * scale).rounded()), 2), 16384) }
        return FrameSize(width: side(points.width), height: side(points.height))
    }

    private static func rect(_ value: Any?) -> CGRect? {
        guard let value, CFGetTypeID(value as CFTypeRef) == CFDictionaryGetTypeID() else { return nil }
        return CGRect(dictionaryRepresentation: value as! CFDictionary)
    }
}
