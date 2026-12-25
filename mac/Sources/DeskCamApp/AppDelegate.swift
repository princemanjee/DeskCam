import AppKit
import DeskCamCore
import ScreenCaptureKit

/// The menu bar icon and its menu.
@MainActor
public final class AppDelegate: NSObject, NSApplicationDelegate, NSMenuDelegate {
    public let engine: Engine
    public let sender: FeedSender
    private let sendMenu: SendMenu
    private lazy var preview = PreviewWindow(engine: engine)
    private var item: NSStatusItem!
    private var problem: String?
    private var activity: NSObjectProtocol?

    public override convenience init() {
        let tailscale = Tailscale(find: { SendMenu.findTailscale() })
        self.init(engine: Engine(), tailscale: tailscale, sender: FeedSender(tailscale: tailscale))
    }

    /// For tests, with their own settings, machines and way to them.
    public init(engine: Engine, tailscale: Tailscale, sender: FeedSender) {
        self.engine = engine
        self.sender = sender
        sendMenu = SendMenu(tailscale: tailscale, sender: sender)
    }

    /// The menu of the icon in the menu bar.
    public var menu: NSMenu { item.menu! }
    public var iconDescription: String { item.button?.image?.accessibilityDescription ?? "" }

    public func applicationDidFinishLaunching(_ notification: Notification) {
        item = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
        let menu = NSMenu()
        menu.autoenablesItems = false
        menu.delegate = self
        item.menu = menu

        let picker = SCContentSharingPicker.shared
        var configuration = SCContentSharingPickerConfiguration()
        configuration.allowedPickerModes = [.singleWindow, .singleDisplay]
        // Also keeps the preview out of the picture of a monitor.
        configuration.excludedBundleIDs = [Bundle.main.bundleIdentifier].compactMap { $0 }
        configuration.allowsChangingSelectedContent = false // changing goes through our menu
        picker.defaultConfiguration = configuration
        picker.add(self)

        engine.onChange = { [weak self] in self?.show() }
        preview.onChange = { [weak self] in self?.follow() }
        engine.feed.add(sender)
        sender.onChange = { [weak self] _ in
            DispatchQueue.main.async { self?.follow() }
        }
        let events = NSWorkspace.shared.notificationCenter
        events.addObserver(self, selector: #selector(willSleep), name: NSWorkspace.willSleepNotification, object: nil)
        events.addObserver(self, selector: #selector(didWake), name: NSWorkspace.didWakeNotification, object: nil)
        show()
    }

    /// Does what sending needs: the size the other machine asked for, and a capture only while someone looks.
    private func follow() {
        let status = sender.current
        engine.sentSize = status.wanted
        engine.isWanted = !status.isOn || status.wanted != nil || preview.isShown
        if status.isOn, activity == nil {
            // Or macOS slows down an app without a window in front.
            activity = ProcessInfo.processInfo.beginActivity(options: [.userInitiatedAllowingIdleSystemSleep, .latencyCritical], reason: "Sending the picture")
        } else if !status.isOn, let old = activity {
            ProcessInfo.processInfo.endActivity(old)
            activity = nil
        }
        show()
    }

    @objc private func willSleep() { sender.sleep() }
    @objc private func didWake() { sender.wake() }

    /// DeskCam was opened again while it runs.
    public func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows: Bool) -> Bool {
        choose()
        return false
    }

    public func applicationWillTerminate(_ notification: Notification) {
        sender.stopAndWait()
        engine.stop()
        SCContentSharingPicker.shared.isActive = false
    }

    // MARK: - Menu

    public func menuNeedsUpdate(_ menu: NSMenu) {
        menu.removeAllItems()
        menu.addItem(withTitle: status, action: nil, keyEquivalent: "").isEnabled = false
        menu.addItem(.separator())
        add(menu, "Choose window or monitor...", #selector(choose))
        add(menu, "Show preview", #selector(showPreview))
        if isOn {
            add(menu, "Stop", #selector(stop))
        } else {
            add(menu, "Start", #selector(start)).isEnabled = engine.state == .stopped
        }
        menu.addItem(.separator())
        sendMenu.add(to: menu)
        menu.addItem(.separator())
        add(menu, "Hide title bar", #selector(toggleTitleBar)).state = engine.hideTitleBar ? .on : .off
        for size in [FrameSize.hd720, .hd1080] {
            let entry = add(menu, "\(size.width) x \(size.height)", #selector(setSize))
            entry.tag = size.height
            entry.state = (engine.sentSize ?? engine.size) == size ? .on : .off
            entry.isEnabled = engine.sentSize == nil // the other machine decides
        }
        menu.addItem(.separator())
        add(menu, "About DeskCam", #selector(about))
        add(menu, "Quit DeskCam", #selector(quit))
    }

    @discardableResult
    private func add(_ menu: NSMenu, _ title: String, _ action: Selector) -> NSMenuItem {
        let entry = menu.addItem(withTitle: title, action: action, keyEquivalent: "")
        entry.target = self
        return entry
    }

    @objc private func choose() {
        problem = nil
        Task {
            // While something is captured, macOS shows a "currently sharing" panel instead of the picker.
            await engine.pause()
            SCContentSharingPicker.shared.isActive = true
            SCContentSharingPicker.shared.present()
        }
    }

    @objc private func showPreview() { preview.show() }
    @objc private func start() { engine.start() }
    @objc private func stop() { engine.stop() }
    @objc private func toggleTitleBar() { engine.hideTitleBar.toggle() }
    @objc private func setSize(_ sender: NSMenuItem) { engine.size = sender.tag == 1080 ? .hd1080 : .hd720 }
    @objc private func about() { AboutPanel.show() }
    @objc private func quit() { NSApp.terminate(nil) }

    // MARK: - What it says

    private var isOn: Bool {
        if case .lost = engine.state { return true }
        return engine.state == .running
    }

    private var status: String {
        if let problem { return problem }
        switch engine.state {
        case .nothingChosen: return "Nothing chosen"
        case .running: return "Showing \(short(engine.sourceName))"
        case .stopped: return "Stopped"
        case .lost(let why): return "\(why) Choose another source."
        }
    }

    private func short(_ name: String) -> String {
        name.count > 60 ? name.prefix(59) + "…" : name
    }

    private func show() {
        let running = engine.state == .running
        let sending = sender.current
        // The arrow stays for as long as sending is switched on, also while nobody looks.
        let image = NSImage(systemSymbolName: sending.isOn ? "arrow.up.right.video.fill" : running ? "video.fill" : "video",
                            accessibilityDescription: sending.isOn ? "DeskCam, sending" : "DeskCam")
        image?.isTemplate = true
        item.button?.image = image
        item.button?.toolTip = "DeskCam: " + (sending.isOn ? SendMenu.words(sending) : SendMenu.whyItEnded(sending) ?? status)
        preview.say(running && problem == nil ? "" : status)
    }
}

extension AppDelegate: SCContentSharingPickerObserver {
    nonisolated public func contentSharingPicker(_ picker: SCContentSharingPicker, didUpdateWith filter: SCContentFilter, for stream: SCStream?) {
        Task { @MainActor in
            engine.choose(filter)
            preview.show()
        }
    }

    nonisolated public func contentSharingPicker(_ picker: SCContentSharingPicker, didCancelFor stream: SCStream?) {
        Task { @MainActor in engine.resume() }
    }

    nonisolated public func contentSharingPickerStartDidFailWithError(_ error: Error) {
        Task { @MainActor in
            engine.resume()
            problem = "The picker did not open: \(error.localizedDescription)"
            show()
            preview.show()
        }
    }
}
