import AppKit
import ApplicationServices
import DeskCamCore

/// Follows one window from the side: is it still there, and how high is its title bar.
/// Capture tells neither: a closed window looks the same as a minimised one.
final class WindowWatcher {
    enum News: Equatable {
        case titleBar(CGFloat)
        case closed
    }

    /// What macOS gives an ordinary window; used when the window cannot be asked.
    static let standardTitleBar: CGFloat = NSWindow.frameRect(forContentRect: .zero, styleMask: .titled).height

    private let id: CGWindowID
    private let queue = DispatchQueue(label: "deskcam.watcher", qos: .userInitiated)
    private var timer: DispatchSourceTimer?
    private var element: AXUIElement?
    private var last: News?
    private var measured = false
    private var misses = 0

    init(id: CGWindowID) {
        self.id = id
    }

    /// Looks once, then four times a second. `report` runs on the watcher's queue, only for changes.
    func start(_ report: @escaping (News) -> Void) {
        let t = DispatchSource.makeTimerSource(queue: queue)
        t.schedule(deadline: .now(), repeating: .milliseconds(250), leeway: .milliseconds(50))
        t.setEventHandler { [weak self] in
            guard let self, let news = look(), news != last else { return }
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

    /// Nil when nothing could be measured right now.
    private func look() -> News? {
        guard let info = Self.describe(id),
              let bounds = info[kCGWindowBounds], let frame = CGRect(dictionaryRepresentation: bounds as! CFDictionary),
              let pid = info[kCGWindowOwnerPID] as? pid_t
        else {
            misses += 1
            return misses > 1 ? .closed : nil
        }
        if AXIsProcessTrusted() {
            if element == nil { element = Self.find(frame, pid) }
            if let element {
                if element.value("AXFullScreen") as? Bool == true {
                    misses = 0
                    return .titleBar(0)
                }
                if let before = element.frame {
                    misses = 0
                    let button = element.value(kAXCloseButtonAttribute).flatMap { ($0 as! AXUIElement).frame }
                    guard element.frame == before else { return nil }
                    measured = true
                    return .titleBar(titleBarHeight(window: before, closeButton: button))
                }
                self.element = nil
            }
            if measured {
                // While a window comes back from the Dock it does not answer; what was measured still holds.
                // A window that stays silent and off screen was closed by an app that keeps it for later.
                misses = info[kCGWindowIsOnscreen] as? Bool == true ? 0 : misses + 1
                return misses > 4 ? .closed : nil
            }
        }
        misses = 0
        return .titleBar(Self.fillsAMonitor(frame) ? 0 : Self.standardTitleBar)
    }

    /// What the window server knows about a window, on screen or not. Needs no permission.
    private static func describe(_ id: CGWindowID) -> [CFString: Any]? {
        var number = UnsafeRawPointer(bitPattern: UInt(id))
        let ids = CFArrayCreate(nil, &number, 1, nil)
        return (CGWindowListCreateDescriptionFromArray(ids) as? [[CFString: Any]])?.first
    }

    private static func find(_ frame: CGRect, _ pid: pid_t) -> AXUIElement? {
        let app = AXUIElementCreateApplication(pid)
        AXUIElementSetMessagingTimeout(app, 0.5) // an app that hangs must not hold us up
        let windows = app.value(kAXWindowsAttribute) as? [AXUIElement] ?? []
        let found = windows.filter { $0.frame == frame }
        if let window = found.first { AXUIElementSetMessagingTimeout(window, 0.5) }
        return found.first
    }

    private static func fillsAMonitor(_ frame: CGRect) -> Bool {
        var ids = [CGDirectDisplayID](repeating: 0, count: 16)
        var count: UInt32 = 0
        CGGetActiveDisplayList(16, &ids, &count)
        return ids.prefix(Int(count)).contains { CGDisplayBounds($0) == frame }
    }
}

private extension AXUIElement {
    func value(_ name: String) -> AnyObject? {
        var value: AnyObject?
        return AXUIElementCopyAttributeValue(self, name as CFString, &value) == .success ? value : nil
    }

    /// Screen points, y down.
    var frame: CGRect? {
        guard let position = value(kAXPositionAttribute), let size = value(kAXSizeAttribute) else { return nil }
        var frame = CGRect.zero
        AXValueGetValue(position as! AXValue, .cgPoint, &frame.origin)
        AXValueGetValue(size as! AXValue, .cgSize, &frame.size)
        return frame
    }
}
