import AppKit
import ApplicationServices
import DeskCamCore
import ScreenCaptureKit

/// The menu bar icon and its menu.
@MainActor
public final class AppDelegate: NSObject, NSApplicationDelegate, NSMenuDelegate {
    private let engine = Engine()
    private lazy var preview = PreviewWindow(engine: engine)
    private var item: NSStatusItem!
    private var problem: String?

    public func applicationDidFinishLaunching(_ notification: Notification) {
        item = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
        let menu = NSMenu()
        menu.autoenablesItems = false
        menu.delegate = self
        item.menu = menu

        let picker = SCContentSharingPicker.shared
        var configuration = SCContentSharingPickerConfiguration()
        configuration.allowedPickerModes = [.singleWindow, .singleDisplay]
        configuration.excludedBundleIDs = [Bundle.main.bundleIdentifier].compactMap { $0 }
        configuration.allowsChangingSelectedContent = false // changing goes through our menu
        picker.defaultConfiguration = configuration
        picker.add(self)

        engine.onChange = { [weak self] in self?.show() }
        show()
    }

    /// DeskCam was opened again while it runs.
    public func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows: Bool) -> Bool {
        choose()
        return false
    }

    public func applicationWillTerminate(_ notification: Notification) {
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
        add(menu, "Hide title bar", #selector(toggleTitleBar)).state = engine.hideTitleBar ? .on : .off
        if engine.hideTitleBar && !AXIsProcessTrusted() {
            add(menu, "Measure tall title bars (needs Accessibility)...", #selector(askForAccessibility))
        }
        for size in [FrameSize.hd720, .hd1080] {
            let entry = add(menu, "\(size.width) x \(size.height)", #selector(setSize))
            entry.tag = size.height
            entry.state = engine.size == size ? .on : .off
        }
        menu.addItem(.separator())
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
        SCContentSharingPicker.shared.isActive = true
        SCContentSharingPicker.shared.present()
    }

    @objc private func showPreview() { preview.show() }
    @objc private func start() { engine.start() }
    @objc private func stop() { engine.stop() }
    @objc private func toggleTitleBar() { engine.hideTitleBar.toggle() }
    @objc private func setSize(_ sender: NSMenuItem) { engine.size = sender.tag == 1080 ? .hd1080 : .hd720 }
    @objc private func quit() { NSApp.terminate(nil) }

    @objc private func askForAccessibility() {
        _ = AXIsProcessTrustedWithOptions([kAXTrustedCheckOptionPrompt.takeUnretainedValue(): true] as CFDictionary)
    }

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
        let image = NSImage(systemSymbolName: running ? "video.fill" : "video", accessibilityDescription: "DeskCam")
        image?.isTemplate = true
        item.button?.image = image
        item.button?.toolTip = "DeskCam: \(status)"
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

    nonisolated public func contentSharingPicker(_ picker: SCContentSharingPicker, didCancelFor stream: SCStream?) {}

    nonisolated public func contentSharingPickerStartDidFailWithError(_ error: Error) {
        Task { @MainActor in
            problem = "The picker did not open: \(error.localizedDescription)"
            show()
            preview.show()
        }
    }
}
