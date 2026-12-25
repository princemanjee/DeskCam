import AppKit
import DeskCamCore
import ScreenCaptureKit

/// The menu bar icon and its menu.
@MainActor
public final class AppDelegate: NSObject, NSApplicationDelegate, NSMenuDelegate {
    public let engine: Engine
    public let sender: FeedSender
    public let receiver: FeedReceiver
    private let sendMenu: SendMenu
    private let receiveMenu: ReceiveMenu
    private let cameraMenu: CameraMenu
    private var question: QuestionPanel?
    private lazy var preview = PreviewWindow(engine: engine)
    private var item: NSStatusItem!
    private var problem: String?
    private var activity: NSObjectProtocol?

    public override convenience init() {
        let tailscale = Tailscale(find: Self.findTailscale)
        let cameras = SystemCameras()
        self.init(engine: Engine(cameras: cameras), tailscale: tailscale, sender: FeedSender(tailscale: tailscale),
                  receiver: FeedReceiver(tailscale: tailscale, allowed: AllowedMachines()), cameras: cameras)
    }

    /// For tests, with their own settings, cameras, machines and way to them.
    public init(engine: Engine, tailscale: Tailscale, sender: FeedSender, receiver: FeedReceiver, cameras: Cameras) {
        self.engine = engine
        self.sender = sender
        self.receiver = receiver
        sendMenu = SendMenu(tailscale: tailscale, sender: sender)
        receiveMenu = ReceiveMenu(receiver: receiver)
        cameraMenu = CameraMenu(cameras: cameras)
    }

    /// Tailscale's command on this Mac.
    @Sendable nonisolated public static func findTailscale() -> String? { SendMenu.findTailscale() }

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

        engine.onChange = { [weak self] in
            self?.askForPicture()
            self?.show()
        }
        preview.onChange = { [weak self] in self?.follow() }
        engine.feed.add(sender)
        sender.onChange = { [weak self] _ in
            DispatchQueue.main.async { self?.follow() }
        }
        receiver.sink = preview.received
        receiver.onChange = { [weak self] _ in
            DispatchQueue.main.async { self?.follow() }
        }
        receiveMenu.onToggle = { [weak self] isOn in
            self?.follow()
            if isOn { self?.preview.show() }
        }
        cameraMenu.onChoose = { [weak self] in self?.use($0) }
        cameraMenu.onRefused = { [weak self] in
            self?.problem = CameraMenu.refusal
            self?.show()
            self?.preview.show()
        }
        let events = NSWorkspace.shared.notificationCenter
        events.addObserver(self, selector: #selector(willSleep), name: NSWorkspace.willSleepNotification, object: nil)
        events.addObserver(self, selector: #selector(didWake), name: NSWorkspace.didWakeNotification, object: nil)
        show()
    }

    /// Does what sending and receiving need: the size the other machine asked for, a capture only while someone looks,
    /// and the picture of the other machine in the preview.
    private func follow() {
        let sending = sender.current, receiving = receiver.current
        preview.isReceiving = receiving.isOn
        engine.sentSize = sending.wanted
        engine.isWanted = isWanted(isCamera: engine.camera != nil, isShown: preview.isShown)
        askForPicture()
        ask(receiving)
        let isBusy = sending.isOn || receiving.isOn
        if isBusy, activity == nil {
            // Or macOS slows down an app without a window in front.
            activity = ProcessInfo.processInfo.beginActivity(options: [.userInitiatedAllowingIdleSystemSleep, .latencyCritical], reason: "Sending or receiving the picture")
        } else if !isBusy, let old = activity {
            ProcessInfo.processInfo.endActivity(old)
            activity = nil
        }
        show()
    }

    /// Whether the source has to be captured. While DeskCam does not send, a window is captured also with the preview
    /// closed. A camera is not: its light would be on for nobody.
    private func isWanted(isCamera: Bool, isShown: Bool) -> Bool {
        let sending = sender.current
        // While Receive is on, nobody sees the own source here.
        let isSeenHere = !receiver.current.isOn && (isShown || (!isCamera && !sending.isOn))
        return sending.wanted != nil || isSeenHere
    }

    /// Shows the camera, and opens the preview.
    private func use(_ camera: Camera) {
        problem = nil
        // The preview comes after it, or the camera of before could go on again for a moment.
        engine.choose(camera, isWanted: isWanted(isCamera: true, isShown: !NSApp.isHidden))
        preview.show()
        follow()
    }

    /// The picture of another machine is wanted in the size chosen here, while the preview is shown.
    private func askForPicture() { receiver.want(engine.size, inUse: preview.isShown) }

    /// Asks about a new machine, or takes the question back when it is over.
    private func ask(_ status: FeedReceiver.Status) {
        guard status.question != question?.number else { return }
        question?.takeBack()
        question = status.question.map { number in
            QuestionPanel(number: number, machine: status.name) { [weak self] allow in self?.receiver.answer(number, allow: allow) }
        }
    }

    @objc private func willSleep() {
        sender.sleep()
        receiver.sleep()
    }

    @objc private func didWake() {
        sender.wake()
        receiver.wake()
    }

    /// DeskCam was opened again while it runs.
    public func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows: Bool) -> Bool {
        choose()
        return false
    }

    public func applicationWillTerminate(_ notification: Notification) {
        sender.stopAndWait()
        receiver.stopAndWait()
        engine.stop()
        SCContentSharingPicker.shared.isActive = false
    }

    // MARK: - Menu

    public func menuNeedsUpdate(_ menu: NSMenu) {
        menu.removeAllItems()
        menu.addItem(withTitle: status, action: nil, keyEquivalent: "").isEnabled = false
        menu.addItem(.separator())
        add(menu, "Choose window or monitor...", #selector(choose))
        cameraMenu.add(to: menu, current: engine.camera)
        add(menu, "Show preview", #selector(showPreview))
        if isOn {
            add(menu, "Stop", #selector(stop))
        } else {
            add(menu, "Start", #selector(start)).isEnabled = engine.state == .stopped
        }
        menu.addItem(.separator())
        sendMenu.add(to: menu)
        menu.addItem(.separator())
        receiveMenu.add(to: menu)
        menu.addItem(.separator())
        add(menu, "Hide title bar", #selector(toggleTitleBar)).state = engine.hideTitleBar ? .on : .off
        for size in [FrameSize.hd720, .hd1080] {
            let entry = add(menu, "\(size.width) x \(size.height)", #selector(setSize))
            entry.tag = size.height
            // The machine that gets the picture decides. While Receive is on, that is this one.
            let isDecidedThere = engine.sentSize != nil && !receiver.current.isOn
            entry.state = (isDecidedThere ? engine.sentSize : engine.size) == size ? .on : .off
            entry.isEnabled = !isDecidedThere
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

    /// What was picked in Apple's picker. Public for tests, which cannot press its buttons.
    public func use(_ filter: SCContentFilter) {
        problem = nil
        cameraMenu.forget()
        engine.choose(filter)
        preview.show()
        follow()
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
        case .running: return "\(receiver.current.isOn ? "Chosen:" : "Showing") \(short(engine.sourceName))"
        case .stopped: return "Stopped"
        case .lost(let why): return "\(why) Choose another source."
        }
    }

    private func short(_ name: String) -> String {
        name.count > 60 ? name.prefix(59) + "…" : name
    }

    private func show() {
        let running = engine.state == .running
        let sending = sender.current, receiving = receiver.current
        // The arrow stays for as long as one of the two is switched on, also while nobody looks. Sending goes first.
        let symbol = sending.isOn ? "arrow.up.right.video.fill" : receiving.isOn ? "arrow.down.left.video.fill" : running ? "video.fill" : "video"
        let words = [sending.isOn ? "sending" : nil, receiving.isOn ? "receiving" : nil].compactMap { $0 }.joined(separator: " and ")
        let image = NSImage(systemSymbolName: symbol, accessibilityDescription: words.isEmpty ? "DeskCam" : "DeskCam, \(words)")
        image?.isTemplate = true
        item.button?.image = image
        let lines = [sending.isOn ? SendMenu.words(sending) : SendMenu.whyItEnded(sending), receiving.lines.first].compactMap { $0 }
        item.button?.toolTip = "DeskCam: " + (lines.isEmpty ? status : lines.joined(separator: "\n"))
        if receiving.isOn {
            preview.say(receiving.state == .connected ? "" : receiving.lines.joined(separator: "\n"))
        } else {
            preview.say(running && problem == nil ? "" : status)
        }
    }
}

extension AppDelegate: SCContentSharingPickerObserver {
    nonisolated public func contentSharingPicker(_ picker: SCContentSharingPicker, didUpdateWith filter: SCContentFilter, for stream: SCStream?) {
        Task { @MainActor in
            use(filter)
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
