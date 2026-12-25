import CoreVideo
import DeskCamCore
import Foundation

/// A camera of this Mac. It is known by its id; two can have the same name.
public struct Camera: Equatable, Sendable {
    public let id: String
    public let name: String

    public init(id: String, name: String) {
        self.id = id
        self.name = name
    }
}

public enum CameraPermission: Sendable { case notAsked, allowed, refused }

/// Why a camera ended.
public enum CameraProblem: Error { case unplugged, noPicture }

/// The cameras of this Mac: `SystemCameras`, or made-up ones in tests.
public protocol Cameras: Sendable {
    /// Asks for no permission and switches no camera on.
    func list() async -> [Camera]
    var permission: CameraPermission { get }
    /// Lets macOS ask the person, if it has not yet.
    func ask() async -> Bool
    /// The camera is off until `start`.
    func device(_ camera: Camera) -> CameraDevice
}

/// One camera, from `start` to `stop`. None of this waits for the camera.
public protocol CameraDevice: AnyObject {
    /// Switches the camera on, in the best format for this size. Both are called on any thread; pictures are BGRA.
    func start(_ size: FrameSize, onPicture: @escaping (CVPixelBuffer) -> Void, onEnded: @escaping (CameraProblem) -> Void)
    /// Changes the format if another one is better for this size.
    func resize(_ size: FrameSize)
    /// Returns when the camera is off.
    func stop() async
}

/// One running camera, feeding a `FrameFeed`.
final class CameraCapture {
    /// Called once, on any thread, when the camera is gone or gives no picture. Not called after `cancel`.
    var onEnded: ((CameraProblem) -> Void)?

    private let device: CameraDevice
    private let feed: FrameFeed
    private let patience: Double
    private let lock = NSLock()
    private var isOver = false
    private var last = DispatchTime.now() // of the newest picture; this clock stands still while the Mac sleeps
    private var timer: DispatchSourceTimer?

    /// - patience: seconds without a picture that count as a failure
    init(device: CameraDevice, feed: FrameFeed, patience: Double) {
        self.device = device
        self.feed = feed
        self.patience = patience
    }

    func start(_ size: FrameSize) {
        lock.withLock {
            guard !isOver else { return }
            last = .now()
            let t = DispatchSource.makeTimerSource(queue: .global(qos: .userInitiated))
            t.schedule(deadline: .now() + patience / 10, repeating: patience / 10)
            t.setEventHandler { [weak self] in self?.look() }
            timer = t
            t.resume()
        }
        device.start(size, onPicture: { [weak self] in self?.show($0) }, onEnded: { [weak self] in self?.end($0) })
    }

    func resize(_ size: FrameSize) { device.resize(size) }

    /// After this returns, the feed gets nothing more from this camera.
    func cancel() { _ = finish() }

    func stop() async {
        cancel()
        await device.stop()
    }

    // MARK: -

    private func show(_ picture: CVPixelBuffer) {
        let whole = CGRect(x: 0, y: 0, width: CVPixelBufferGetWidth(picture), height: CVPixelBufferGetHeight(picture))
        lock.withLock {
            guard !isOver else { return }
            last = .now()
            // Only now: until the first picture, the source of before is still on show.
            feed.titleBar = 0
            feed.show(SourcePicture(pixelBuffer: picture, content: whole, pixelsPerPoint: 1, contentScale: 1))
        }
    }

    private func look() {
        if lock.withLock({ .now() > last + patience }) { end(.noPicture) }
    }

    private func end(_ why: CameraProblem) {
        if finish() { onEnded?(why) }
    }

    /// False if it was over already.
    private func finish() -> Bool {
        lock.withLock {
            defer { isOver = true }
            timer?.cancel()
            timer = nil
            return !isOver
        }
    }
}
