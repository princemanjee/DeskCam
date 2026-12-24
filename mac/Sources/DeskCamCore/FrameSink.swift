import CoreMedia
import CoreVideo

/// One finished picture: 1280x720 or 1920x1080, NV12 (420v, BT.709), in shareable (IOSurface) memory.
/// Treat the pixels as read only: a still picture is sent again as the same buffer.
public struct VideoFrame {
    public let pixelBuffer: CVPixelBuffer
    /// Host clock.
    public let time: CMTime
}

/// Anything that uses DeskCam's picture: the preview now; a camera extension or a network sender later.
public protocol FrameSink: AnyObject {
    /// Called 30 times a second on the feed's queue. Must return quickly.
    func receive(_ frame: VideoFrame)
    /// No more frames until the feed starts again.
    func feedDidStop()
}

/// A captured surface and where the window or monitor is in it, as ScreenCaptureKit reports it.
public struct SourcePicture {
    public let pixelBuffer: CVPixelBuffer
    public let content: CGRect
    public let pixelsPerPoint: CGFloat
    public let contentScale: CGFloat

    public init(pixelBuffer: CVPixelBuffer, content: CGRect, pixelsPerPoint: CGFloat, contentScale: CGFloat) {
        self.pixelBuffer = pixelBuffer
        self.content = content
        self.pixelsPerPoint = pixelsPerPoint
        self.contentScale = contentScale
    }
}

