// "Receive from my machines" in the real app, with its real menu, question and preview. The other machine is a second
// copy of the real app in this program, which sends a moving window. Only Tailscale's answers are made up, and the
// receiver listens on 127.0.0.1. What the preview shows is read off the screen, as a person would see it.
import AppKit
import DeskCamApp
import DeskCamCore
import TestCameras
import ScreenCaptureKit
import TestReceiver

/// What `tailscale` says on the receiving side about everybody who connects from this Mac.
func pretendOtherMac() -> Tailscale {
    let status = #"{ "BackendState": "Running", "Self": { "ID": "nSELF", "UserID": 7 }, "Peer": { "a": { "ID": "nMAC", "CurAddr": "192.0.2.3:41641", "Relay": "fra" } } }"#
    let whois = #"{ "Node": { "StableID": "nMAC", "User": 7, "Addresses": ["127.0.0.1/32"], "ComputedName": "other-mac" }, "UserProfile": { "ID": 7 } }"#
    return Tailscale { Data(($0[0] == "status" ? status : whois).utf8) }
}

/// Free now, for the receiver to listen on.
func freePort() throws -> UInt16 {
    let probe = try TestReceiver()
    defer { probe.finish() }
    return probe.port
}

func answers(_ port: UInt16) -> Bool {
    let fd = socket(AF_INET, SOCK_STREAM, 0)
    defer { close(fd) }
    var there = sockaddr_in()
    there.sin_family = sa_family_t(AF_INET)
    there.sin_addr.s_addr = inet_addr("127.0.0.1")
    there.sin_port = port.bigEndian
    return withUnsafePointer(to: &there) {
        $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { connect(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) == 0 }
    }
}

/// The preview as a person sees it, read off the screen in single pictures, about 20 a second. A second lasting capture
/// beside that of the source would be simpler, but macOS sometimes gives pictures to only one of them.
@MainActor struct Eye {
    private let filter: SCContentFilter
    private let configuration = SCStreamConfiguration()

    init(_ window: NSWindow) async throws {
        filter = try await e2e.filter(for: window)
        (configuration.width, configuration.height) = (640, 392)
    }

    /// The middle of the green in the middle column, from 0 at the top to 1, or nil without any.
    func green() async throws -> Double? {
        let picture = try await SCScreenshotManager.captureImage(contentFilter: filter, configuration: configuration)
        var bytes = [UInt8](repeating: 0, count: 640 * 392 * 4)
        let isDrawn = bytes.withUnsafeMutableBytes {
            let context = CGContext(data: $0.baseAddress, width: 640, height: 392, bitsPerComponent: 8, bytesPerRow: 640 * 4,
                                    space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue)
            context?.draw(picture, in: CGRect(x: 0, y: 0, width: 640, height: 392))
            return context != nil
        }
        guard isDrawn else { return nil }
        let rows = (40..<392).filter { // without the title bar of the preview
            let at = ($0 * 640 + 320) * 4
            return bytes[at + 1] > 120 && bytes[at] < 100 && bytes[at + 2] < 100
        }
        return rows.isEmpty ? nil : Double(rows.reduce(0, +) - 40 * rows.count) / Double(rows.count) / 352
    }

    /// Looks until it is green, or until it is not.
    func sees(green wanted: Bool) async throws -> Bool {
        let end = Date().addingTimeInterval(3)
        while Date() < end { if try await (green() != nil) == wanted { return true } }
        return false
    }
}

/// A picture for the other Mac to send without a capture: black with a green bar.
func drawnBar(_ place: Double) -> SourcePicture {
    var made: CVPixelBuffer?
    CVPixelBufferCreate(nil, 1280, 720, kCVPixelFormatType_32BGRA, [kCVPixelBufferIOSurfacePropertiesKey: [:] as CFDictionary] as CFDictionary, &made)
    let picture = made!
    CVPixelBufferLockBaseAddress(picture, [])
    let row = CVPixelBufferGetBytesPerRow(picture), bytes = CVPixelBufferGetBaseAddress(picture)!.assumingMemoryBound(to: UInt32.self)
    for y in 0..<720 {
        let isBar = abs(Double(y) - place * 720) < 24
        for x in 0..<1280 { bytes[y * row / 4 + x] = isBar ? 0xff00ff00 : 0xff000000 }
    }
    CVPixelBufferUnlockBaseAddress(picture, [])
    return SourcePicture(pixelBuffer: picture, content: CGRect(x: 0, y: 0, width: 1280, height: 720), pixelsPerPoint: 1, contentScale: 1)
}

@MainActor func window(_ title: String) -> NSWindow? { NSApp.windows.first { $0.title == title && ($0.isVisible || $0.isMiniaturized) } }

/// Presses a button of the question.
@MainActor func press(_ button: String, in window: NSWindow?) -> Bool {
    func find(_ view: NSView) -> NSButton? {
        if let found = view as? NSButton, found.title == button { return found }
        return view.subviews.lazy.compactMap(find).first
    }
    guard let found = window?.contentView.flatMap(find) else { return false }
    found.performClick(nil)
    return true
}

@MainActor func runReceive() async throws {
    let mine = UserDefaults(suiteName: "deskcam-e2e-receive")!, theirs = UserDefaults(suiteName: "deskcam-e2e-other")!
    func clean() {
        mine.removePersistentDomain(forName: "deskcam-e2e-receive")
        theirs.removePersistentDomain(forName: "deskcam-e2e-other")
    }
    clean()
    defer { clean() }
    let port = try freePort()
    let third = try TestReceiver() // for what the receiving app itself sends
    let receiver = FeedReceiver(tailscale: pretendOtherMac(), allowed: AllowedMachines(settings: mine), place: { .success(("127.0.0.1", port)) })
    let app = makeApp(settings: mine, port: third.port, receiver: receiver)
    let other = makeApp(settings: theirs, port: port)
    for one in [app, other] { one.applicationDidFinishLaunching(Notification(name: NSApplication.didFinishLaunchingNotification)) }
    let source = makeMovingWindow()
    other.engine.choose(try await filter(for: source))
    var lines: [String] { titles(app) }
    var question: NSWindow? { NSApp.windows.first { $0.title == "DeskCam" && $0.isVisible } }

    print("Receive is off")
    check(lines.contains("Receive from my machines") && app.menu.item(withTitle: "Receive from my machines")?.state == .off, "the menu has the switch, off")
    check(!lines.contains("Allowed machines") && !answers(port), "nothing listens, and no machine is allowed")
    _ = press(await offered(other), "test-receiver")
    check(await until { if case .off(_?) = other.sender.current.state { true } else { false } }, "the other Mac is not let in")

    print("Receive from my machines")
    _ = titles(app)
    check(press(app.menu, "Receive from my machines"), "chosen in the menu")
    check(await until { lines.contains("Waiting for one of your machines") }, "it waits")
    check(app.iconDescription == "DeskCam, receiving", "the icon has changed")
    let preview = window("DeskCam Preview")
    check(preview != nil, "the preview has opened")
    guard let preview else { return }
    preview.setFrame(NSRect(x: NSScreen.main!.frame.maxX - 700, y: 60, width: 640, height: 392), display: true)

    print("a new machine, and No")
    _ = press(await offered(other), "test-receiver")
    check(await until { question != nil }, "DeskCam asks")
    check(lines.contains("other-mac asks to send its picture") && !app.engine.isCapturing, "the menu says so too")
    if let at = CommandLine.arguments.firstIndex(of: "--pictures"), let question { try await save(question, CommandLine.arguments[at + 1] + "/question.png") }
    check(press("Refuse", in: question), "Refuse")
    check(await until { other.sender.current.state == .off("test-receiver does not allow this Mac to send.") }, "the other Mac is told")
    check(receiver.received.frames == 0 && !titles(app).contains("Allowed machines"), "no picture came")
    _ = press(await offered(other), "test-receiver")
    check(await until { if case .off(_?) = other.sender.current.state { true } else { false } } && question == nil, "it is not asked about again")

    print("the same machine after Receive was off and on, and Yes")
    for _ in 0..<2 {
        _ = titles(app)
        _ = press(app.menu, "Receive from my machines")
        await pause(0.2)
    }
    _ = press(await offered(other), "test-receiver")
    check(await until { question != nil } && press("Allow", in: question), "asked again, Allow")
    check(await until { receiver.received.frames > 5 }, "pictures come")
    check(lines.contains("Receiving from other-mac - direct") && question == nil, "the menu names the machine")
    check(app.menu.item(withTitle: "Allowed machines")?.submenu?.items.map(\.title) == ["Remove other-mac"], "Allowed machines has it")

    print("what the preview shows, read off the screen")
    let eye = try await Eye(preview)
    check(try await eye.sees(green: true), "the bar is there")
    var from = receiver.received.frames, places: [Double?] = []
    let begin = Date()
    while Date().timeIntervalSince(begin) < 3 { places.append(try await eye.green()) }
    let perSecond = Double(receiver.received.frames - from) / Date().timeIntervalSince(begin)
    check((29...31).contains(perSecond), "\(String(format: "%.1f", perSecond)) pictures a second were given to it")
    // The bar runs without a stop, and is out of the picture for a moment at the top and the bottom.
    let moved = zip(places, places.dropFirst()).filter { $0 != $1 }.count
    check(places.count > 25 && moved >= (places.count - 1) * 9 / 10, "looked at \(places.count) times, and the bar had moved \(moved) times")
    if let at = CommandLine.arguments.firstIndex(of: "--pictures") { try await save(preview, CommandLine.arguments[at + 1] + "/preview.png") }

    // Not in `bun run e2e`, because it takes the whole monitor for some seconds.
    if CommandLine.arguments.contains("--full-screen") {
        print("full screen")
        preview.standardWindowButton(.zoomButton)?.performClick(nil)
        check(await until(5) { preview.styleMask.contains(.fullScreen) && preview.frame.width == preview.screen?.frame.width }, "the green button: \(preview.frame) of \(preview.screen?.frame ?? .zero)") // the menu bar may stay, a setting of macOS
        await pause(1)
        from = receiver.received.frames
        await pause(1)
        check(receiver.received.frames - from > 25, "\(receiver.received.frames - from) pictures in a second")
        if let at = CommandLine.arguments.firstIndex(of: "--pictures") {
            let all = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
            let monitor = all.displays.first { $0.displayID == CGMainDisplayID() }!
            try await save(SCContentFilter(display: monitor, excludingWindows: []), monitor.frame.size, CommandLine.arguments[at + 1] + "/full-screen.png")
        }
        preview.toggleFullScreen(nil)
        check(await until(5) { !preview.styleMask.contains(.fullScreen) }, "and back")
        await pause(1)
    }

    print("1920x1080")
    _ = titles(app)
    check(press(app.menu, "1920 x 1080"), "chosen in the menu")
    check(await until { other.sender.current.wanted == .hd1080 }, "the other Mac is asked for it")
    from = receiver.received.frames
    await pause(2)
    check(receiver.received.frames - from > 50, "\(receiver.received.frames - from) pictures in 2 seconds")
    _ = titles(app)
    _ = press(app.menu, "1280 x 720")
    check(await until { other.sender.current.wanted == .hd720 && other.engine.isCapturing }, "and back")

    print("the preview is closed, minimised, and opened")
    preview.performClose(nil)
    check(await until { !other.engine.isCapturing }, "closed: the other Mac captures nothing")
    check(lines.contains("Connected to other-mac - direct") && lines.contains("The preview is not shown"), "the menu says so")
    from = receiver.received.frames
    await pause(0.5)
    check(receiver.received.frames == from, "no pictures come")
    _ = titles(app)
    _ = press(app.menu, "Show preview")
    check(try await eye.sees(green: true), "opened: the picture is back")
    check(other.engine.isCapturing, "and captured again")
    preview.miniaturize(nil)
    check(await until { !other.engine.isCapturing }, "minimised: the other Mac captures nothing")
    preview.deminiaturize(nil)
    check(await until { other.engine.isCapturing }, "restored: live again")

    print("sending and receiving at once")
    // The other Mac sends drawn pictures from here on, so that only this one captures.
    other.engine.stop()
    other.engine.feed.titleBar = 0
    other.engine.feed.start()
    var step = 0.0
    let drawing = Timer.scheduledTimer(withTimeInterval: 1.0 / 30, repeats: true) { _ in
        step += 1
        other.engine.feed.show(drawnBar(0.1 + (step / 60).truncatingRemainder(dividingBy: 0.8)))
    }
    let still = makeWindow(title: "DeskCam test, own")
    app.engine.choose(try await filter(for: still))
    check(receiver.current.state == .connected, "choosing a source leaves Receive on")
    await pause(0.3)
    check(!app.engine.isCapturing, "nobody sees the own source, so it is not captured")
    _ = press(await offered(app), "test-receiver")
    check(await until { third.lastPicture.map { isWhole(column($0)) } ?? false }, "the third machine gets this Mac's own window")
    check(app.iconDescription == "DeskCam, sending and receiving", "the icon says both")
    nonisolated(unsafe) var strangePictures = 0, ownPictures = 0
    // Only the own window has blue in it, also in the middle of a change of its size.
    third.onPicture { column($0).contains { $0.isBlue } ? (ownPictures += 1) : (strangePictures += 1) }
    // Something has to move, or nothing new is sent.
    from = receiver.received.frames
    for i in 0..<20 {
        still.setContentSize(NSSize(width: 400 + CGFloat(i % 2) * 40, height: 300 + CGFloat(i % 2) * 30))
        await pause(0.1)
    }
    check(ownPictures > 20 && strangePictures == 0, "never the received one: \(ownPictures) of its own, \(strangePictures) others")
    places = []
    for _ in 0..<8 { places.append(try await eye.green()) }
    // The own window would have its green always at the same place.
    check(receiver.received.frames - from > 50 && Set(places).count >= 6, "\(receiver.received.frames - from) pictures came meanwhile, and the preview shows them")
    _ = titles(app)
    _ = press(app.menu, "Stop sending")
    drawing.invalidate()

    print("the other Mac stops")
    _ = titles(other)
    _ = press(other.menu, "Stop sending")
    check(await until { lines.contains("other-mac stopped sending.") }, "the menu says why")
    check(try await eye.sees(green: false), "the picture is gone")

    print("Allowed machines")
    _ = press(await offered(other), "test-receiver")
    check(await until { receiver.current.state == .connected } && question == nil, "it is not asked about twice")
    _ = titles(app)
    check(press(app.menu.item(withTitle: "Allowed machines")?.submenu, "Remove other-mac"), "removed in the menu")
    check(await until { other.sender.current.state == .off("test-receiver does not allow this Mac to send.") }, "and closed")
    receiver.allowed.add(.init(id: "nMAC", user: 7, name: "other-mac"))

    print("Receive off")
    _ = press(await offered(other), "test-receiver")
    _ = await until { receiver.current.state == .connected }
    _ = titles(app)
    _ = press(app.menu, "Receive from my machines")
    check(await until { other.sender.current.state == .off("test-receiver switched Receive off.") }, "the other Mac is told")
    check(await until { !answers(port) } && app.iconDescription == "DeskCam", "nothing listens, the usual icon")
    let isBack = try await eye.sees(green: true)
    check(app.engine.isCapturing && isBack, "the preview shows this Mac's own window again")

    print("quit with Receive on, then start again")
    _ = titles(app)
    _ = press(app.menu, "Receive from my machines")
    _ = await until { answers(port) }
    _ = press(await offered(other), "test-receiver")
    _ = await until { receiver.current.state == .connected }
    app.applicationWillTerminate(Notification(name: NSApplication.willTerminateNotification))
    check(await until { other.sender.current.state == .off("test-receiver switched Receive off.") } && !answers(port), "the other Mac is told, and nothing listens")
    let next = Process() // the same settings
    next.executableURL = Bundle.main.executableURL
    next.arguments = ["--receive-restarted", "\(port)"]
    let said = Pipe()
    next.standardOutput = said
    try next.run()
    await pause(1)
    check(!answers(port), "started again: nothing listens")
    let menu = await Task.detached { String(decoding: said.fileHandleForReading.readDataToEndOfFile(), as: UTF8.self) }.value
    check(menu.contains("Receive from my machines off") && menu.contains("Allowed machines"), "Receive is off, and the machine is still allowed")
    other.applicationWillTerminate(Notification(name: NSApplication.willTerminateNotification))
    third.finish()
    for one in [preview, source, still] { one.close() }
}

/// A picture of a window, for a person to look at.
@MainActor func save(_ window: NSWindow, _ path: String) async throws {
    try await save(try await filter(for: window), window.frame.size, path)
}

@MainActor func save(_ filter: SCContentFilter, _ size: CGSize, _ path: String) async throws {
    let configuration = SCStreamConfiguration()
    (configuration.width, configuration.height) = (Int(size.width), Int(size.height))
    let picture = try await SCScreenshotManager.captureImage(contentFilter: filter, configuration: configuration)
    try NSBitmapImageRep(cgImage: picture).representation(using: .png, properties: [:])!.write(to: URL(filePath: path))
}

/// The receiving app once more, as after a restart, for two seconds.
@MainActor func runReceiveRestarted() async {
    let port = UInt16(CommandLine.arguments.last!)!, settings = UserDefaults(suiteName: "deskcam-e2e-receive")!
    let receiver = FeedReceiver(tailscale: pretendOtherMac(), allowed: AllowedMachines(settings: settings), place: { .success(("127.0.0.1", port)) })
    let app = makeApp(settings: settings, port: 1, receiver: receiver)
    app.applicationDidFinishLaunching(Notification(name: NSApplication.didFinishLaunchingNotification))
    await pause(2)
    app.menuNeedsUpdate(app.menu)
    for item in app.menu.items { print(item.title, item.state == .on ? "on" : "off") }
}

/// A copy with settings of its own, but with the real Tailscale.
@MainActor func makeRealReceiver() -> AppDelegate {
    let settings = UserDefaults(suiteName: "deskcam-try")!
    let tailscale = Tailscale(find: AppDelegate.findTailscale)
    let cameras = TestCameras()
    return AppDelegate(engine: Engine(settings: settings, cameras: cameras), tailscale: tailscale, sender: FeedSender(tailscale: tailscale),
                       receiver: FeedReceiver(tailscale: tailscale, allowed: AllowedMachines(settings: settings)), cameras: cameras)
}

/// To try by hand with another real machine.
@MainActor func runReceiveByHand() -> Never {
    let app = makeRealReceiver()
    NSApplication.shared.delegate = app
    print("Turn on \"Receive from my machines\" in the menu of the new icon, then choose this Mac under \"Send to\" on another machine. Quit DeskCam in its menu to end.")
    NSApplication.shared.run()
    exit(0)
}

/// With the real Tailscale: where does it listen, and who gets in? For a few seconds; not a part of `bun run e2e`,
/// because it needs Tailscale and the real port.
@MainActor func runListen() async {
    func listening() -> [String] {
        let lsof = Process(), said = Pipe()
        lsof.executableURL = URL(filePath: "/usr/sbin/lsof")
        lsof.arguments = ["-nP", "-a", "-p", "\(getpid())", "-iTCP", "-sTCP:LISTEN", "-Fn"]
        lsof.standardOutput = said
        try? lsof.run()
        let text = String(decoding: said.fileHandleForReading.readDataToEndOfFile(), as: UTF8.self)
        return text.split(separator: "\n").filter { $0.hasPrefix("n") }.map { String($0.dropFirst()) }
    }
    let app = makeRealReceiver()
    app.applicationDidFinishLaunching(Notification(name: NSApplication.didFinishLaunchingNotification))
    check(listening().isEmpty, "Receive off: nothing listens")
    _ = titles(app)
    _ = press(app.menu, "Receive from my machines")
    check(await until(12) { app.receiver.current.state == .waiting }, "Receive on: \(app.receiver.current.lines)")
    let places = listening()
    let address = places.first?.split(separator: ":").first.map(String.init) ?? ""
    check(places.count == 1 && Tailscale.isAddress(address) && places[0].hasSuffix(":\(FeedProtocol.port)"), "only Tailscale's address listens, port \(FeedProtocol.port)")

    let fd = socket(AF_INET, SOCK_STREAM, 0)
    var there = sockaddr_in()
    there.sin_family = sa_family_t(AF_INET)
    inet_pton(AF_INET, address, &there.sin_addr)
    there.sin_port = FeedProtocol.port.bigEndian
    let isConnected = withUnsafePointer(to: &there) {
        $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { connect(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) == 0 }
    }
    let got = await Task.detached { () -> Int in
        var byte: UInt8 = 0
        return recv(fd, &byte, 1, 0)
    }.value
    close(fd)
    check(isConnected && got == 0, "a connection from this Mac itself is closed without a byte")
    check(await until { app.receiver.current.why != nil }, app.receiver.current.why ?? "no reason")
    app.applicationWillTerminate(Notification(name: NSApplication.willTerminateNotification))
    check(listening().isEmpty, "quit: nothing listens")
}
