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
    public var onChange: (() -> Void)?

    private let settings: UserDefaults
    private var filter: SCContentFilter?
    private var capture: ScreenCapture?
    private var watcher: WindowWatcher?
    private var measuredBar: CGFloat = 0

    public init(settings: UserDefaults = .standard) {
        self.settings = settings
        settings.register(defaults: ["hideTitleBar": true, "height": 720])
        feed = FrameFeed(size: settings.integer(forKey: "height") == 1080 ? .hd1080 : .hd720)
    }

    public var size: FrameSize {
        get { feed.size }
        set {
            feed.size = newValue
            settings.set(newValue.height, forKey: "height")
            onChange?()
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
        let old = endCapture()
        let new = ScreenCapture(filter: filter, feed: feed)
        capture = new
        measuredBar = 0
        new.onEnded = { [weak self, weak new] error in
            Task { @MainActor in
                guard let self, let new, self.capture === new else { return }
                self.captureFailed(error)
            }
        }
        feed.start()
        state = .running

        Task {
            await old?.stop()
            // The title bar is known before the first picture, so it is never seen.
            if filter.style == .window, let window = filter.includedWindows.first { await watch(window.windowID, for: new) }
            guard capture === new else { return }
            do {
                try await new.start()
            } catch {
                if capture === new { captureFailed(error) }
                return
            }
            if capture !== new { await new.stop() } // stopped or replaced while it was starting
        }
    }

    public func stop() {
        guard state != .nothingChosen, state != .stopped else { return }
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
        case .noCaptureSource, .noWindowList, .noDisplayList: lose(sourceIsWindow ? "The window was closed." : "The monitor is gone.")
        default: lose(error.localizedDescription)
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

    /// Returns after the first look at the window.
    private func watch(_ id: CGWindowID, for capture: ScreenCapture) async {
        guard self.capture === capture else { return }
        let watcher = WindowWatcher(id: id)
        self.watcher = watcher
        let (looks, first) = AsyncStream<Void>.makeStream()
        watcher.start { [weak self] news in
            Task { @MainActor in
                if let self, self.capture === capture {
                    switch news {
                    case .titleBar(let height):
                        self.measuredBar = height
                        self.applyTitleBar()
                    case .closed:
                        self.lose("The window was closed.")
                    }
                }
                first.finish()
            }
        }
        // A window in motion cannot be measured; do not wait for it.
        Task {
            try? await Task.sleep(for: .seconds(1))
            first.finish()
        }
        for await _ in looks {}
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
