// "Send to" in the real app, with its real menu, capture, encoder and connection. Two things are stand-ins:
// Tailscale's answers, and the other machine, which is a test receiver on this Mac (127.0.0.1).
import AppKit
import DeskCamApp
import DeskCamCore
import TestCameras
import ScreenCaptureKit
import TestReceiver

/// Black with a green bar that runs from the top to the bottom twice in three seconds.
final class Moving: NSView {
    private var timer: Timer?
    override func viewDidMoveToWindow() {
        timer?.invalidate()
        timer = window == nil ? nil : Timer.scheduledTimer(withTimeInterval: 1.0 / 60, repeats: true) { [weak self] _ in self?.needsDisplay = true }
    }
    override func draw(_ r: NSRect) {
        NSColor.black.setFill()
        bounds.fill()
        NSColor(srgbRed: 0, green: 1, blue: 0, alpha: 1).setFill()
        let part = CACurrentMediaTime().truncatingRemainder(dividingBy: 1.5) / 1.5
        NSRect(x: 0, y: bounds.maxY * (1 - part) - 20, width: bounds.width, height: 20).fill()
    }
}

/// The middle of the green bar, from 0 at the top to 1, or nil without one.
func bar(_ picture: CVPixelBuffer?) -> Double? {
    guard let picture else { return nil }
    let c = column(picture)
    let green = c.indices.filter { c[$0].isGreen && c[$0].y > 60 }
    return green.isEmpty ? nil : Double(green.reduce(0, +)) / Double(green.count) / Double(c.count)
}

/// Looks for a title bar in every picture that the other machine decodes, and at the first of them.
final class ReceivedBars: @unchecked Sendable {
    private let lock = NSLock()
    private var counts = (pictures: 0, withBar: 0)
    private var firstIsBlack: Bool?
    func look(_ picture: CVPixelBuffer) {
        // More than a few rows: a bar is 70 of them, a compressed edge one or two.
        let c = column(picture), hasBar = c.filter(\.isTitleBar).count > 8
        lock.withLock {
            if counts.pictures == 0 { firstIsBlack = c.allSatisfy(\.isBlack) }
            counts.pictures += 1
            counts.withBar += hasBar ? 1 : 0
        }
    }
    /// Since the last call.
    func take() -> (pictures: Int, withBar: Int) {
        lock.withLock { defer { counts = (0, 0) }; return counts }
    }
    var startsBlack: Bool { lock.withLock { firstIsBlack ?? false } }
}

@MainActor func makeMovingWindow() -> NSWindow {
    let w = makeWindow(title: "DeskCam test, moving")
    w.contentView = Moving()
    w.setFrameOrigin(NSPoint(x: NSScreen.main!.frame.maxX - 420, y: 460))
    return w
}

/// What `tailscale` would say on a network with the receiver, a Linux computer of the owner, another computer that is
/// off, and five machines that must not be offered.
func pretendTailscale() -> Tailscale {
    let status = """
    { "BackendState": "Running", "Self": { "ID": "nSELF", "UserID": 7 }, "Peer": {
      "a": { "ID": "nTEST", "UserID": 7, "OS": "windows", "DNSName": "test-receiver.example.ts.net.", "TailscaleIPs": ["100.64.0.2"], "Online": true, "CurAddr": "192.0.2.2:41641", "Relay": "fra" },
      "b": { "ID": "nOFF", "UserID": 7, "OS": "macOS", "DNSName": "switched-off.example.ts.net.", "TailscaleIPs": ["100.64.0.3"], "Online": false },
      "c": { "ID": "nOTHER", "UserID": 8, "OS": "windows", "DNSName": "of-someone-else.example.ts.net.", "TailscaleIPs": ["100.64.0.4"], "Online": true },
      "d": { "ID": "nTAG", "UserID": 7, "OS": "windows", "DNSName": "tagged.example.ts.net.", "Tags": ["tag:x"], "TailscaleIPs": ["100.64.0.5"], "Online": true },
      "e": { "ID": "nSHARE", "UserID": 7, "OS": "windows", "DNSName": "shared.example.ts.net.", "ShareeNode": true, "TailscaleIPs": ["100.64.0.6"], "Online": true },
      "f": { "ID": "nPHONE", "UserID": 7, "OS": "android", "DNSName": "phone.example.ts.net.", "TailscaleIPs": ["100.64.0.7"], "Online": true },
      "g": { "ID": "nLINUX", "UserID": 7, "OS": "linux", "DNSName": "test-linux.example.ts.net.", "TailscaleIPs": ["100.64.0.8"], "Online": true },
      "h": { "ID": "nOTHERLINUX", "UserID": 8, "OS": "linux", "DNSName": "not-my-linux.example.ts.net.", "TailscaleIPs": ["100.64.0.9"], "Online": true } } }
    """
    let whois = #"{ "Node": { "StableID": "nTEST", "User": 7, "Addresses": ["127.0.0.1/32"], "ComputedName": "test-receiver" }, "UserProfile": { "ID": 7 } }"#
    return Tailscale { Data(($0[0] == "status" ? status : whois).utf8) }
}

/// The real app; it only believes that the receiver on this Mac is another machine.
@MainActor func makeApp(settings: UserDefaults, port: UInt16, receiver: FeedReceiver? = nil, cameras: TestCameras = TestCameras()) -> AppDelegate {
    let tailscale = pretendTailscale()
    let sender = FeedSender(tailscale: tailscale, route: { _ in ("127.0.0.1", port) })
    return AppDelegate(engine: Engine(settings: settings, cameras: cameras), tailscale: tailscale, sender: sender,
                       receiver: receiver ?? FeedReceiver(tailscale: tailscale, allowed: AllowedMachines(settings: settings)), cameras: cameras)
}

@MainActor func titles(_ app: AppDelegate) -> [String] {
    app.menuNeedsUpdate(app.menu)
    return app.menu.items.filter { !$0.isSeparatorItem }.map(\.title)
}

/// Opens the menu, waits for the machines and gives their lines.
@MainActor func offered(_ app: AppDelegate) async -> NSMenu? {
    _ = titles(app)
    let list = app.menu.item(withTitle: "Send to")?.submenu
    _ = await until { list?.item(withTitle: "Looking for your machines...") == nil }
    return list
}

@MainActor func press(_ menu: NSMenu?, _ title: String) -> Bool {
    guard let menu, let index = menu.items.firstIndex(where: { $0.title == title && $0.isEnabled }) else { return false }
    menu.performActionForItem(at: index)
    return true
}

@MainActor func runSend() async throws {
    let settings = UserDefaults(suiteName: "deskcam-e2e-send")!
    settings.removePersistentDomain(forName: "deskcam-e2e-send")
    defer { settings.removePersistentDomain(forName: "deskcam-e2e-send") }
    let receiver = try TestReceiver(answer: .ask)
    let bars = ReceivedBars()
    receiver.onPicture(bars.look)
    let app = makeApp(settings: settings, port: receiver.port)
    app.applicationDidFinishLaunching(Notification(name: NSApplication.didFinishLaunchingNotification))

    print("before: nothing is sent")
    let w = makeMovingWindow()
    app.engine.choose(try await filter(for: w))
    check(!titles(app).contains("Stop sending") && app.iconDescription == "DeskCam", "off, the usual icon")
    let list = await offered(app)
    let lines = list?.items.map { "\($0.title)\($0.isEnabled ? "" : " [grey]")" } ?? []
    check(lines == ["switched-off (offline) [grey]", "test-linux", "test-receiver"], "only the owner's own computers are offered: \(lines)")
    check(receiver.events.isEmpty, "nothing has connected")

    print("Send to > test-receiver")
    check(press(list, "test-receiver"), "chosen in the menu")
    await pause(0.4) // as long as a real one takes to look up who this is
    receiver.allow()
    receiver.answer(.welcome)
    var places: Set<Int> = []
    check(await until {
        if let place = bar(receiver.lastPicture) { places.insert(Int(place * 100)) }
        return places.count > 40
    }, "the moving window arrives (the bar was seen at \(places.count) heights)")
    var received = bars.take()
    check(received.pictures > 40 && received.withBar == 0, "no title bar in any of the \(received.pictures) pictures received")
    let first = receiver.frames.prefix(20).map { Int($0.time) }
    let gap = zip(first, first.dropFirst()).map { $1 - $0 }.max() ?? 0
    check(gap < 80_000, "no gap at the start: at most \(gap / 1000) ms between the first 20 pictures")
    var line: String { app.menu.items.map(\.title).first { $0.contains("test-receiver") } ?? "" }
    check(titles(app).contains("Stop sending") && app.menu.item(withTitle: "Send to") == nil, "the menu has Stop sending")
    check(await until { line == "Sending to test-receiver - direct" }, "and names the machine: \(line)")
    check(app.iconDescription == "DeskCam, sending", "the icon has changed")
    let from = receiver.frames.count
    await pause(2)
    let frames = receiver.frames.dropFirst(from)
    let late = frames.map { Int($0.arrived) - Int($0.time) }.sorted()
    check(frames.count >= 55 && late[late.count / 2] < 50_000, late.isEmpty ? "no frames in 2 seconds" :
          "\(frames.count) frames in 2 seconds, \(frames.reduce(0) { $0 + $1.bytes } * 4 / 1000) kbit/s, drawn to decoded: median \(late[late.count / 2] / 1000) ms, worst \(late.last! / 1000) ms")

    print("About DeskCam, while the picture is sent")
    let windows = Set(NSApp.windows.filter(\.isVisible).map(\.windowNumber))
    let shownBefore = receiver.frames.count
    check(press(app.menu, "About DeskCam"), "chosen in the menu")
    await pause(0.5)
    _ = titles(app)
    check(press(app.menu, "About DeskCam"), "and once more")
    await pause(1)
    let about = NSApp.windows.filter { $0.isVisible && $0.level == .normal && !windows.contains($0.windowNumber) }
    check(about.count == 1, "one dialog (\(about.count))")
    let during = receiver.frames.dropFirst(shownBefore).map { Int($0.time) }
    let pauseInPicture = zip(during, during.dropFirst()).map { $1 - $0 }.max() ?? .max
    check(during.count > 35 && pauseInPicture < 100_000, "the picture goes on: \(during.count) frames, at most \(pauseInPicture / 1000) ms apart")
    about.forEach { $0.close() }
    check(app.engine.isCapturing && app.iconDescription == "DeskCam, sending", "closed: still sending")

    print("the other machine's camera")
    receiver.camera(.hd1080, inUse: true)
    check(await until { receiver.frames.last?.size == .hd1080 && bar(receiver.lastPicture) != nil }, "1920x1080 when it asks for that")
    check(settings.integer(forKey: "height") == 720, "the owner's own size is not changed")
    receiver.camera(.hd1080, inUse: false)
    check(await until { !app.engine.isCapturing }, "not in use: this Mac captures nothing")
    let idle = receiver.frames.count
    await pause(0.5)
    check(receiver.frames.count == idle && app.iconDescription == "DeskCam, sending", "no frames, but the icon still says that sending is on")
    received = bars.take()
    check(received.withBar == 0, "no title bar in the \(received.pictures) pictures at 1920x1080")
    receiver.camera(.hd720, inUse: true)
    check(await until { app.engine.isCapturing && receiver.frames.last?.size == .hd720 }, "in use again: live again")
    check(await until { bars.startsBlack }, "black until then, and not the picture of before")
    let before = receiver.frames.count
    places = []
    check(await until {
        if let place = bar(receiver.lastPicture) { places.insert(Int(place * 100)) }
        return places.count > 20 && receiver.frames.count > before
    }, "and moving")

    received = bars.take()
    check(received.pictures > 15 && received.withBar == 0, "no title bar in the \(received.pictures) pictures received since, though the capture started again")
    app.engine.hideTitleBar = false
    check(await until { bars.take().withBar > 0 }, "Hide title bar off: the other machine sees it")
    app.engine.hideTitleBar = true
    await pause(0.5)
    _ = bars.take()
    await pause(0.5)
    received = bars.take()
    check(received.pictures > 5 && received.withBar == 0, "on: it is gone again")

    print("the source goes away")
    app.engine.stop()
    check(await until { receiver.lastPicture.map { column($0).allSatisfy(\.isBlack) } ?? false }, "Stop: the other machine sees black")
    app.engine.start()
    check(await until { bar(receiver.lastPicture) != nil }, "Start: the window is back")

    print("Stop sending")
    _ = titles(app)
    check(press(app.menu, "Stop sending"), "chosen in the menu")
    check(await until { receiver.events.suffix(2) == ["close 1", "ended"] }, "the link is closed: \(receiver.events)")
    check(await until { app.iconDescription == "DeskCam" }, "the usual icon")
    let count = receiver.frames.count
    await pause(1)
    check(receiver.frames.count == count && receiver.events.filter { $0 == "connected" }.count == 1, "nothing more is sent")
    check(app.engine.isCapturing, "the window is still shown here")

    print("quit while sending, then start again")
    _ = press(await offered(app), "test-receiver")
    check(await until { receiver.frames.count > count + 5 }, "sending again")
    app.applicationWillTerminate(Notification(name: NSApplication.willTerminateNotification))
    check(receiver.events.suffix(2).contains("close 1"), "quitting tells the other machine")
    let next = Process() // the same settings and the same receiver
    next.executableURL = Bundle.main.executableURL
    next.arguments = ["--restarted", "\(receiver.port)"]
    let said = Pipe()
    next.standardOutput = said
    try next.run()
    let menu = await Task.detached { String(decoding: said.fileHandleForReading.readDataToEndOfFile(), as: UTF8.self) }.value
    check(menu.contains("Send to") && !menu.contains("Stop sending"), "started again, its menu says that nothing is sent")
    check(receiver.events.filter { $0 == "connected" }.count == 2, "and nothing connects")
    receiver.finish()
    w.close()
}

/// The app once more, as after a restart, for two seconds.
@MainActor func runRestarted(port: UInt16) async {
    let app = makeApp(settings: UserDefaults(suiteName: "deskcam-e2e-send")!, port: port)
    app.applicationDidFinishLaunching(Notification(name: NSApplication.didFinishLaunchingNotification))
    await pause(2)
    print(titles(app).joined(separator: "\n"))
}

/// To try by hand: the app in the menu bar, a moving window to pick, and a window with what the receiver gets.
@MainActor func runByHand() async throws {
    let receiver = try TestReceiver()
    let source = makeMovingWindow()
    let shown = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 640, height: 360), styleMask: [.titled], backing: .buffered, defer: false)
    shown.isReleasedWhenClosed = false
    shown.title = "Test receiver"
    shown.contentView!.wantsLayer = true
    shown.contentView!.layer!.backgroundColor = .black
    shown.setFrameOrigin(NSPoint(x: 40, y: 90))
    shown.orderFrontRegardless()
    receiver.onPicture { picture in
        let surface = CVPixelBufferGetIOSurface(picture)?.takeUnretainedValue()
        DispatchQueue.main.async { shown.contentView!.layer!.contents = surface }
    }
    let app = makeApp(settings: UserDefaults(suiteName: "deskcam-try")!, port: receiver.port)
    NSApplication.shared.delegate = app
    app.applicationDidFinishLaunching(Notification(name: NSApplication.didFinishLaunchingNotification))
    print("Pick the window \"DeskCam test, moving\", then Send to > test-receiver. Quit DeskCam in its menu to end.")
    var told = 0
    while true {
        await pause(0.2)
        for event in receiver.events.dropFirst(told) { print("receiver: \(event)") }
        told = receiver.events.count
        shown.title = "Test receiver: \(receiver.frames.count) frames"
        withExtendedLifetime((app, source)) {}
    }
}
