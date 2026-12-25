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
    /// macOS is recording the source right now.
    public var isCapturing: Bool { capture != nil }
    public var onChange: (() -> Void)?

    private let settings: UserDefaults
    private var filter: SCContentFilter?
    private var capture: ScreenCapture?
    private var watcher: WindowWatcher?
    private var isPaused = false
    private var ending: Task<Void, Never>?
    private var measuredBar: CGFloat?

    public init(settings: UserDefaults = .standard) {
        self.settings = settings
        settings.register(defaults: ["hideTitleBar": true, "height": 720])
        feed = FrameFeed(size: settings.integer(forKey: "height") == 1080 ? .hd1080 : .hd720)
    }

    /// The size the owner chose. It is remembered.
    public var size: FrameSize {
        get { settings.integer(forKey: "height") == 1080 ? .hd1080 : .hd720 }
        set {
            settings.set(newValue.height, forKey: "height")
            feed.size = sentSize ?? newValue
            onChange?()
        }
    }

    /// The size another machine asked for. It goes before the owner's until it is nil again.
    public var sentSize: FrameSize? {
        didSet { feed.size = sentSize ?? size }
    }

    /// Whether anybody looks at the picture. If not, nothing is captured, but the source stays chosen and the
    /// frames go on, black: whoever looks next must not see a picture of long ago.
    public var isWanted = true {
        didSet {
            guard isWanted != oldValue, state == .running, !isPaused else { return }
            if isWanted {
                start()
            } else {
                let old = endCapture()
                feed.showBlack()
                ending = Task { await old?.stop() }
            }
        }
    }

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
        sourceIsWindow = filter.style == .window
        sourceName = Self.name(of: filter)
        start()
    }

    /// Starts again with the last source.
    public func start() {
        guard let filter else { return }
        isPaused = false
        let old = endCapture()
        feed.start()
        guard isWanted else {
            state = .running
            ending = Task { await old?.stop() }
            return
        }
        let ending = ending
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
        state = .running

        Task {
            await ending?.value
            await old?.stop()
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
    public func pause() async {
        guard state == .running else { return }
        isPaused = true
        await endCapture()?.stop()
        await ending?.value
    }

    public func resume() {
        if isPaused { start() }
    }

    public func stop() {
        guard state != .nothingChosen, state != .stopped else { return }
        isPaused = false
        let old = endCapture()
        feed.stop()
        state = .stopped
        Task { await old?.stop() }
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
        let old = endCapture()
        feed.showBlack()
        state = .lost(why)
        Task { await old?.stop() }
    }

    private func endCapture() -> ScreenCapture? {
        watcher?.stop()
        watcher = nil
        defer { capture = nil }
        capture?.cancel()
        return capture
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
