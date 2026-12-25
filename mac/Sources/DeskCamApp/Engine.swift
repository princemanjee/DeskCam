import DeskCamCore
import Foundation
import ScreenCaptureKit

/// What DeskCam is doing: the chosen source, running or not, and the settings.
/// The picture comes out of `feed`; add a `FrameSink` there to use it.
@MainActor
public final class Engine {
    public enum State: Equatable {
        case nothingChosen
        case running
        case stopped
        /// The source is gone. The picture is black and frames go on, so a call keeps its camera.
        case lost(String)
    }

    public let feed: FrameFeed
    public private(set) var state = State.nothingChosen { didSet { onChange?() } }
    public private(set) var sourceName = ""
    public private(set) var sourceIsWindow = false
    /// The camera that is the source, whether it is on or not.
    public private(set) var camera: Camera?
    /// macOS is recording the source right now, or its camera is on.
    public var isCapturing: Bool { capture != nil || cameraCapture != nil }
    public var onChange: (() -> Void)?

    private let settings: UserDefaults
    private var filter: SCContentFilter?
    private var capture: ScreenCapture?
    private var watcher: WindowWatcher?
    private var isPaused = false
    private var ending: Task<Void, Never>?
    private var measuredBar: CGFloat?
    private let cameras: Cameras
    private let patience: Double
    private var cameraCapture: CameraCapture?
    private var cameraEnding: Task<Void, Never>?

    /// - patience: seconds without a picture after which a camera has failed
    public init(settings: UserDefaults = .standard, cameras: Cameras, patience: Double = 5) {
        self.settings = settings
        self.cameras = cameras
        self.patience = patience
        settings.register(defaults: ["hideTitleBar": true, "height": 720])
        feed = FrameFeed(size: settings.integer(forKey: "height") == 1080 ? .hd1080 : .hd720)
    }

    /// The size the owner chose. It is remembered.
    public var size: FrameSize {
        get { settings.integer(forKey: "height") == 1080 ? .hd1080 : .hd720 }
        set {
            settings.set(newValue.height, forKey: "height")
            resize()
            onChange?()
        }
    }

    /// The size another machine asked for. It goes before the owner's until it is nil again.
    public var sentSize: FrameSize? {
        didSet { resize() }
    }

    private func resize() {
        let new = sentSize ?? size
        guard new != feed.size else { return }
        feed.size = new
        cameraCapture?.resize(new)
    }

    /// Whether anybody looks at the picture. If not, nothing is captured, but the source stays chosen and the
    /// frames go on, black: whoever looks next must not see a picture of long ago.
    public var isWanted: Bool {
        get { wanted }
        set {
            guard newValue != wanted else { return }
            wanted = newValue
            guard state == .running, !isPaused else { return }
            if wanted {
                start()
            } else {
                endCapture()
                feed.showBlack()
            }
        }
    }
    private var wanted = true

    public var hideTitleBar: Bool {
        get { settings.bool(forKey: "hideTitleBar") }
        set {
            settings.set(newValue, forKey: "hideTitleBar")
            applyTitleBar()
            onChange?()
        }
    }

    /// Shows this source. Another source that is running is replaced without a gap in the frames.
    public func choose(_ filter: SCContentFilter) {
        self.filter = filter
        camera = nil
        sourceIsWindow = filter.style == .window
        sourceName = Self.name(of: filter)
        start()
    }

    /// Shows this camera, which DeskCam must be allowed to use. The source of before stays until its first picture.
    /// - isWanted: from now on. It comes with the choice, so that a camera nobody looks at is not on even for a moment.
    public func choose(_ camera: Camera, isWanted: Bool) {
        filter = nil
        self.camera = camera
        sourceIsWindow = false
        sourceName = camera.name
        wanted = isWanted
        start()
    }

    /// Starts again with the last source.
    public func start() {
        guard filter != nil || camera != nil else { return }
        isPaused = false
        endCapture()
        feed.start()
        if !wanted {
            feed.showBlack()
        } else if let camera {
            open(camera)
        } else if let filter {
            record(filter)
        }
        state = .running
    }

    private func open(_ camera: Camera) {
        let new = CameraCapture(device: cameras.device(camera), feed: feed, patience: patience)
        cameraCapture = new
        new.onEnded = { [weak self, weak new] problem in
            Task { @MainActor in
                guard let self, let new, self.cameraCapture === new else { return }
                self.lose(problem == .unplugged ? "The camera was unplugged." : "The camera gives no picture.")
            }
        }
        let before = cameraEnding
        Task {
            await before?.value // it may be the same camera
            if cameraCapture === new { new.start(feed.size) }
        }
    }

    private func record(_ filter: SCContentFilter) {
        let new = ScreenCapture(filter: filter, feed: feed)
        capture = new
        measuredBar = sourceIsWindow ? nil : 0
        applyTitleBar()
        new.onEnded = { [weak self, weak new] error in
            Task { @MainActor in
                guard let self, let new, self.capture === new else { return }
                self.captureFailed(error)
            }
        }
        let before = ending
        Task {
            await before?.value
            guard capture === new else { return }
            do {
                try await new.start()
            } catch {
                if capture === new { captureFailed(error) }
                return
            }
            if capture !== new {
                await new.stop() // stopped or replaced while it was starting
            } else if sourceIsWindow, let window = filter.includedWindows.first {
                watch(window.windowID, for: new)
            }
        }
    }

    /// Ends the capture but not the frames: they go on with the last picture, until `resume` or `choose`.
    /// A camera goes on: only a capture is in the way of the picker.
    public func pause() async {
        if state == .running, camera == nil {
            isPaused = true
            endCapture()
        }
        await ending?.value
    }

    public func resume() {
        if isPaused { start() }
    }

    public func stop() {
        guard state != .nothingChosen, state != .stopped else { return }
        isPaused = false
        endCapture()
        feed.stop()
        state = .stopped
    }

    // MARK: -

    private func captureFailed(_ error: Error) {
        switch SCStreamError.Code(rawValue: (error as NSError).code) {
        case .userStopped: stop() // with the system's own "stop sharing"
        case .userDeclined: lose("macOS did not allow DeskCam to record the screen.")
        case .noCaptureSource where !sourceIsWindow, .noDisplayList where !sourceIsWindow: lose("The monitor is gone.")
        default:
            // When an app quits, macOS gives one of several errors; what matters is that the window is gone.
            let window = filter?.includedWindows.first
            let isGone = sourceIsWindow && window.map { !WindowWatcher.exists($0.windowID) } ?? true
            lose(isGone ? "The window was closed." : error.localizedDescription)
        }
    }

    private func lose(_ why: String) {
        endCapture()
        feed.showBlack()
        state = .lost(why)
    }

    /// The feed gets nothing more at once. When the system has ended it too, `ending` or `cameraEnding` is done:
    /// two, so that a camera that is slow to close holds up no window.
    private func endCapture() {
        watcher?.stop()
        watcher = nil
        if let old = capture {
            old.cancel()
            capture = nil
            let before = ending
            ending = Task {
                await before?.value
                await old.stop()
            }
        }
        if let old = cameraCapture {
            old.cancel()
            cameraCapture = nil
            let before = cameraEnding
            cameraEnding = Task {
                await before?.value
                await old.stop()
            }
        }
    }

    private func watch(_ id: CGWindowID, for capture: ScreenCapture) {
        let watcher = WindowWatcher(id: id)
        self.watcher = watcher
        watcher.start { [weak self] news in
            Task { @MainActor in
                guard let self, self.capture === capture else { return }
                switch news {
                case .titleBar(let height):
                    self.measuredBar = height
                    self.applyTitleBar()
                case .titleBarUnknown: // the last picture stays until it is known
                    self.measuredBar = nil
                    self.applyTitleBar()
                case .closed:
                    self.lose("The window was closed.")
                }
            }
        }
    }

    private func applyTitleBar() {
        capture?.titleBar = hideTitleBar ? measuredBar : 0
    }

    private static func name(of filter: SCContentFilter) -> String {
        if filter.style == .display { return "Monitor" }
        guard let window = filter.includedWindows.first else { return "Window" }
        let names = [window.owningApplication?.applicationName, window.title].compactMap { $0 }.filter { !$0.isEmpty }
        return names.isEmpty ? "Window" : names.joined(separator: " - ")
    }
}
