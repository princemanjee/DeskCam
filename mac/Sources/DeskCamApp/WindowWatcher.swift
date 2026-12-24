import CoreGraphics
import DeskCamCore
import Foundation

/// Follows one captured window from the side: is it still there, and how high is its title bar.
/// Capture tells neither. This only asks the window server for rectangles, which needs no permission.
final class WindowWatcher {
    enum News: Equatable {
        case titleBar(CGFloat)
        case closed
    }

    private let id: CGWindowID
    private let queue = DispatchQueue(label: "deskcam.watcher", qos: .userInitiated)
    private var timer: DispatchSourceTimer?
    private var last: News?
    private var misses = 0

    init(id: CGWindowID) {
        self.id = id
    }

    /// `report` runs on the watcher's queue, only for changes.
    func start(_ report: @escaping (News) -> Void) {
        // The sharing button appears with the first frames, or never for a window without a title bar.
        let giveUp = DispatchTime.now() + .seconds(1)
        let t = DispatchSource.makeTimerSource(queue: queue)
        t.schedule(deadline: .now(), repeating: .milliseconds(20))
        t.setEventHandler { [weak self, weak t] in
            guard let self else { return }
            var news = look()
            if news == nil && last == nil && .now() > giveUp { news = .titleBar(0) }
            guard let news, news != last else { return }
            if last == nil { t?.schedule(deadline: .now() + .milliseconds(200), repeating: .milliseconds(200), leeway: .milliseconds(50)) }
            last = news
            report(news)
        }
        timer = t
        t.resume()
    }

    func stop() {
        timer?.cancel()
        timer = nil
    }

    static func exists(_ id: CGWindowID) -> Bool {
        let windows = CGWindowListCopyWindowInfo(.optionAll, kCGNullWindowID) as? [[CFString: Any]] ?? []
        return windows.contains { $0[kCGWindowNumber] as? CGWindowID == id }
    }

    /// Nil when there is nothing to say right now, as while the window minimises: what was measured still holds.
    private func look() -> News? {
        // One list, so that the window and its button are from the same moment.
        let windows = CGWindowListCopyWindowInfo(.optionAll, kCGNullWindowID) as? [[CFString: Any]] ?? []
        guard let window = windows.first(where: { $0[kCGWindowNumber] as? CGWindowID == id }), let frame = Self.frame(window) else {
            misses += 1
            return misses > 1 ? .closed : nil
        }
        misses = 0
        let owner = window[kCGWindowOwnerPID] as? pid_t
        let others = windows.filter {
            $0[kCGWindowOwnerPID] as? pid_t == owner && $0[kCGWindowIsOnscreen] as? Bool == true && $0[kCGWindowAlpha] as? Double == 1
        }
        return titleBarHeight(window: frame, others: others.compactMap(Self.frame)).map { .titleBar($0) }
    }

    private static func frame(_ window: [CFString: Any]) -> CGRect? {
        window[kCGWindowBounds].flatMap { CGRect(dictionaryRepresentation: $0 as! CFDictionary) }
    }
}
