import CoreMedia
import Foundation

/// Turns captured surfaces into a steady 30 frames a second for every sink.
///
/// Capture only delivers a surface when the source changes. Here the newest one is drawn once per tick, and a
/// picture that did not change is sent again without drawing it again. All methods may be called from any
/// thread, except that a sink must not call back into the feed from `receive` or `feedDidStop`.
public final class FrameFeed {
    public static let framesPerSecond = 30

    private let queue = DispatchQueue(label: "deskcam.feed", qos: .userInteractive)
    private var sinks: [FrameSink] = []
    private var timer: DispatchSourceTimer?
    private var composer: Composer
    private var picture: SourcePicture?
    private var hiddenBar: CGFloat = 0
    private var drawn: CVPixelBuffer? // nil when it must be drawn again

    public init(size: FrameSize) {
        composer = Composer(size: size)
    }

    public var size: FrameSize {
        get { queue.sync { composer.size } }
        set {
            queue.sync {
                guard newValue != composer.size else { return }
                composer = Composer(size: newValue)
                drawn = nil
            }
        }
    }

    /// Height to leave out at the top of the source, in points of the window.
    public var titleBar: CGFloat {
        get { queue.sync { hiddenBar } }
        set {
            queue.sync {
                guard newValue != hiddenBar else { return }
                hiddenBar = newValue
                drawn = nil
            }
        }
    }

    public func add(_ sink: FrameSink) {
        queue.sync { sinks.append(sink) }
    }

    /// After this returns, the sink gets nothing more.
    public func remove(_ sink: FrameSink) {
        queue.sync { sinks.removeAll { $0 === sink } }
    }

    /// Starts black, until the first `show`.
    public func start() {
        queue.sync {
            guard timer == nil else { return }
            let t = DispatchSource.makeTimerSource(flags: .strict, queue: queue)
            t.schedule(deadline: .now(), repeating: 1.0 / Double(Self.framesPerSecond), leeway: .milliseconds(1))
            t.setEventHandler { [unowned self] in tick() }
            timer = t
            t.resume()
        }
    }

    /// After this returns, no sink gets a frame.
    public func stop() {
        queue.sync {
            guard let t = timer else { return }
            t.cancel()
            timer = nil
            picture = nil
            drawn = nil
            sinks.forEach { $0.feedDidStop() }
        }
    }

    public func show(_ picture: SourcePicture) {
        queue.async { [self] in
            guard timer != nil else { return }
            self.picture = picture
            drawn = nil
        }
    }

    public func showBlack() {
        queue.async { [self] in
            picture = nil
            drawn = nil
        }
    }

    private func tick() {
        if drawn == nil {
            let visible = picture.map {
                visiblePart(content: $0.content, pixelsPerPoint: $0.pixelsPerPoint, contentScale: $0.contentScale, titleBar: hiddenBar)
            }
            drawn = composer.compose(picture?.pixelBuffer, visible: visible ?? .zero)
        }
        guard let drawn else { return }
        let frame = VideoFrame(pixelBuffer: drawn, time: CMClockGetTime(CMClockGetHostTimeClock()))
        sinks.forEach { $0.receive(frame) }
    }
}
