// What DeskCam does together with macOS itself: starting again, being opened twice, Stop Sharing, full screen.
// The first two drive a test copy of the real app with its own name and settings, so a DeskCam in use is left alone.
// Buttons and menus are pressed through accessibility, so the terminal needs that permission too. For about 25 seconds
// it opens Apple's picker and macOS's sharing panel once each, and one test window in full screen, which takes the
// monitor for a few seconds.
import AppKit
import ApplicationServices
import DeskCamApp
import DeskCamCore
import ScreenCaptureKit
import TestCameras

/// One element of another app's screen, or one of its menu.
struct Element {
    let ax: AXUIElement

    init(app pid: pid_t) { ax = AXUIElementCreateApplication(pid) }
    init(_ ax: AXUIElement) { self.ax = ax }

    func value(_ name: String) -> AnyObject? {
        var v: CFTypeRef?
        return AXUIElementCopyAttributeValue(ax, name as CFString, &v) == .success ? v : nil
    }
    var words: [String] { [kAXTitleAttribute, kAXDescriptionAttribute, kAXValueAttribute].compactMap { value($0) as? String }.filter { !$0.isEmpty } }
    var children: [Element] { (value(kAXChildrenAttribute) as? [AXUIElement] ?? []).map(Element.init) }
    var everything: [Element] { [self] + children.flatMap(\.everything) }
    /// The menu of an app that lives in the menu bar.
    var iconMenu: Element? { value("AXExtrasMenuBar").map { Element($0 as! AXUIElement) } }
    var place: CGRect {
        var p = CGPoint.zero, s = CGSize.zero
        if let v = value(kAXPositionAttribute) { AXValueGetValue(v as! AXValue, .cgPoint, &p) }
        if let v = value(kAXSizeAttribute) { AXValueGetValue(v as! AXValue, .cgSize, &s) }
        return CGRect(origin: p, size: s)
    }
    var isMarked: Bool { value(kAXMenuItemMarkCharAttribute) != nil }
    @discardableResult func press() -> Bool { AXUIElementPerformAction(ax, kAXPressAction as CFString) == .success }
}

/// Apple's picker and its "currently sharing" panel are windows of Control Center.
@MainActor func systemPanel() -> [Element] {
    guard let center = NSRunningApplication.runningApplications(withBundleIdentifier: "com.apple.controlcenter").first else { return [] }
    return Element(app: center.processIdentifier).children.flatMap(\.everything)
}

@MainActor func isPickerOpen() -> Bool { systemPanel().contains { $0.words.contains("Shared Content Picker Controls") } }

@MainActor func cancelPicker() async -> Bool {
    systemPanel().first { $0.words == ["Cancel"] }?.press()
    return await until { !isPickerOpen() }
}

// MARK: - The test copy of the app

let copyID = "io.github.princemanjee.deskcam.e2e"

@MainActor func copies() -> [NSRunningApplication] {
    NSRunningApplication.runningApplications(withBundleIdentifier: copyID).filter { !$0.isTerminated }
}

/// Opens it as Finder does.
@MainActor func open(_ app: URL) async throws {
    let how = NSWorkspace.OpenConfiguration()
    how.activates = false
    _ = try await NSWorkspace.shared.openApplication(at: app, configuration: how)
}

@MainActor func entry(_ title: String) -> Element? {
    copies().first.flatMap { Element(app: $0.processIdentifier).iconMenu }?.everything.first { $0.words.first == title }
}

@MainActor func marked() -> [String] {
    ["Hide title bar", "1280 x 720", "1920 x 1080"].filter { entry($0)?.isMarked == true }
}

@MainActor func quitCopy() async -> Bool {
    entry("Quit DeskCam")?.press()
    return await until(5) { copies().isEmpty }
}

@MainActor func runCopy(_ app: URL) async throws {
    let settings = UserDefaults(suiteName: copyID)!
    settings.removePersistentDomain(forName: copyID)
    defer {
        copies().forEach { $0.terminate() }
        settings.removePersistentDomain(forName: copyID)
    }
    guard copies().isEmpty, !isPickerOpen() else { return check(false, "a test copy or a picker is already open") }

    print("the settings after a restart")
    try await open(app)
    check(await until(5) { marked() == ["Hide title bar", "1280 x 720"] }, "at first: \(marked())")
    let first = copies().first?.processIdentifier
    entry("1920 x 1080")?.press()
    entry("Hide title bar")?.press()
    check(await quitCopy(), "both changed in its menu, then Quit: no process is left")
    try await open(app)
    check(await until(5) { marked() == ["1920 x 1080"] } && copies().first?.processIdentifier != first, "started again, its menu has \(marked())")
    entry("1280 x 720")?.press()
    entry("Hide title bar")?.press()
    _ = await quitCopy()
    try await open(app)
    check(await until(5) { marked() == ["Hide title bar", "1280 x 720"] }, "changed back and started again: \(marked())")

    print("opened twice")
    let running = copies().map(\.processIdentifier)
    check(!isPickerOpen(), "no picker after the first time")
    try await open(app)
    check(await until(5) { isPickerOpen() }, "the second time the picker opens")
    check(copies().map(\.processIdentifier) == running && running.count == 1, "in the copy that was running; there is no second one")
    check(await cancelPicker(), "cancelled, it is gone")
    check(await quitCopy(), "Quit leaves no process")
}

// MARK: - The picture after a restart

/// The app once more, in a process of its own: says what the picture of its window is like.
@MainActor func runRemembered() async throws {
    let engine = Engine(settings: UserDefaults(suiteName: "deskcam-e2e-system")!, cameras: TestCameras())
    let seen = Watcher()
    engine.feed.add(seen)
    let w = makeWindow(title: "DeskCam test, after a restart")
    engine.choose(try await filter(for: w))
    _ = await until { seen.last.contains { $0.isGreen } }
    await pause(0.3)
    print("\(seen.last.count) rows, title bar \(seen.last.prefix(30).contains { $0.isTitleBar } ? "shown" : "hidden")")
    engine.stop()
    w.close()
}

@MainActor func pictureAfterRestart() async throws -> String {
    let next = Process()
    next.executableURL = Bundle.main.executableURL
    next.arguments = ["--remembered"]
    let said = Pipe()
    next.standardOutput = said
    try next.run()
    return await Task.detached { String(decoding: said.fileHandleForReading.readDataToEndOfFile(), as: UTF8.self) }.value
        .trimmingCharacters(in: .whitespacesAndNewlines)
}

// MARK: -

@MainActor func runSystem(copy: URL) async throws {
    let name = "deskcam-e2e-system"
    let settings = UserDefaults(suiteName: name)!
    settings.removePersistentDomain(forName: name)
    defer { settings.removePersistentDomain(forName: name) }

    try await runCopy(copy)

    print("the picture after a restart")
    let engine = Engine(settings: settings, cameras: TestCameras())
    engine.size = .hd1080
    engine.hideTitleBar = false
    var said = try await pictureAfterRestart()
    check(said == "1080 rows, title bar shown", "1920x1080, Hide title bar off: \(said)")
    engine.size = .hd720
    engine.hideTitleBar = true
    said = try await pictureAfterRestart()
    check(said == "720 rows, title bar hidden", "1280x720, Hide title bar on: \(said)")

    try await stopSharing(settings)
    try await fullScreen(settings)
}

/// The app that macOS names for this process: the terminal that started it.
func nameToSystem() -> String? {
    typealias Ask = @convention(c) (pid_t) -> pid_t
    guard let found = dlsym(UnsafeMutableRawPointer(bitPattern: -2), "responsibility_get_pid_responsible_for_pid") else { return nil }
    var path = [CChar](repeating: 0, count: 4096)
    guard proc_pidpath(unsafeBitCast(found, to: Ask.self)(getpid()), &path, UInt32(path.count)) > 0 else { return nil }
    var place = URL(fileURLWithPath: String(cString: path))
    while place.pathExtension != "app" && place.path != "/" { place.deleteLastPathComponent() }
    let app = Bundle(url: place)
    return ["CFBundleDisplayName", "CFBundleName"].compactMap {
        app?.localizedInfoDictionary?[$0] as? String ?? app?.object(forInfoDictionaryKey: $0) as? String
    }.first
}

/// The button of macOS's panel, only while the panel is about this process: another app may be sharing too.
@MainActor func stopSharingButton() -> Element? {
    let all = systemPanel()
    // The tabs of all apps are small; the name of the one that the panel is about is not.
    let about = all.filter { $0.value(kAXRoleAttribute) as? String == kAXButtonRole && $0.place.height >= 30 }.first?.words.first
    guard let about, about == nameToSystem(), all.contains(where: { $0.words.contains("Currently Sharing") }) else { return nil }
    return all.last { $0.words == ["Stop Sharing"] }
}

@MainActor func stopSharing(_ settings: UserDefaults) async throws {
    print("macOS's own Stop Sharing")
    let app = makeApp(settings: settings, port: 9) // nothing is sent
    app.applicationDidFinishLaunching(Notification(name: NSApplication.didFinishLaunchingNotification))
    defer { app.applicationWillTerminate(Notification(name: NSApplication.willTerminateNotification)) }
    let engine = app.engine
    let seen = Watcher()
    engine.feed.add(seen)
    let w = makeWindow(title: "DeskCam test, sharing")
    defer { w.close() }
    engine.choose(try await filter(for: w))
    check(await until { isWhole(seen.last) }, "a window is shown")

    _ = titles(app)
    _ = press(app.menu, "Stop")
    await pause(0.3)
    let afterStop = titles(app)
    check(engine.state == .stopped && seen.stops == 1, "Stop in the menu, to compare")
    _ = press(app.menu, "Start")
    var from = seen.count
    check(await until { seen.count > from && isWhole(seen.last) }, "Start")

    // The panel comes when an app opens the picker while it is captured. DeskCam itself pauses first.
    SCContentSharingPicker.shared.isActive = true
    var asked = 0
    repeat { // now and then macOS does not answer the first time
        SCContentSharingPicker.shared.present()
        asked += 1
    } while await !until(4, { stopSharingButton() != nil }) && asked < 3
    await pause(0.7) // its opening animation; nobody presses faster
    guard let button = stopSharingButton() else { return check(false, "macOS shows its panel for this app: \(systemPanel().flatMap(\.words))") }
    check(engine.state == .running, "macOS shows its panel (asked \(asked) times); the window is still shown")
    check(button.press(), "Stop Sharing takes the press")
    check(await until { engine.state == .stopped }, "Stop Sharing pressed: DeskCam is stopped (\(engine.state))")
    await pause(0.3)
    from = seen.count
    await pause(0.7)
    check(seen.count == from && seen.stops == 2 && !engine.isCapturing, "no more frames")
    check(titles(app) == afterStop, "the menu is the same as after Stop: \(titles(app).prefix(4))")
    _ = press(app.menu, "Start")
    check(await until { seen.count > from && isWhole(seen.last) }, "Start brings the same window back")
}

@MainActor func fullScreen(_ settings: UserDefaults) async throws {
    print("a full-screen window")
    let engine = Engine(settings: settings, cameras: TestCameras())
    let seen = Watcher()
    engine.feed.add(seen)
    let w = makeWindow(title: "DeskCam test, full screen")
    w.collectionBehavior = .fullScreenPrimary
    defer { w.close() }
    engine.choose(try await filter(for: w))
    check(await until { isWhole(seen.last) }, "a window is shown")

    /// Blue from its first row, green to its last, and nothing else: black only around it. A pointer at the top of the
    /// monitor brings the title bar over the content; it is cut off there, and the 20 blue points under it with it.
    var barIsOut: Bool { NSEvent.mouseLocation.y > NSScreen.main!.frame.maxY - 80 }
    func isContent(_ c: [Colour]) -> Bool {
        let rows = c.drop { $0.isBlack }.reversed().drop { $0.isBlack }.reversed()
        return rows.count > 600 && (rows.first!.isBlue || barIsOut) && rows.last!.isGreen && !c.contains { $0.isTitleBar }
    }
    /// What the middle of the picture is made of, from top to bottom, to read a failure by.
    func parts(_ c: [Colour]) -> String {
        var runs: [(name: String, rows: Int)] = []
        for p in c {
            let name = p.isBlack ? "black" : p.isBlue ? "blue" : p.isGreen ? "green" : p.isTitleBar ? "grey" : "other(\(p.y),\(p.cb),\(p.cr))"
            if runs.last?.name == name { runs[runs.count - 1].rows += 1 } else { runs.append((name, 1)) }
        }
        return runs.map { "\($0.rows) \($0.name)" }.joined(separator: ", ")
    }
    /// What could make a good picture fail, said only then.
    func why() -> String {
        if isContent(seen.last) { return parts(seen.last) }
        let idle = CGEventSource.secondsSinceLastEventType(.combinedSessionState, eventType: CGEventType(rawValue: ~0)!)
        if let to = ProcessInfo.processInfo.environment["DESKCAM_SHOT"] {
            let shot = Process()
            shot.executableURL = URL(fileURLWithPath: "/usr/sbin/screencapture")
            shot.arguments = ["-x", to]
            try? shot.run()
            shot.waitUntilExit()
        }
        return "\(parts(seen.last)); \(engine.state), on the Space in front: \(w.isOnActiveSpace), visible: \(w.occlusionState.contains(.visible)), "
            + "in front: \(NSWorkspace.shared.frontmostApplication?.localizedName ?? "nobody"), last input \(Int(idle)) s ago, "
            + "display asleep: \(CGDisplayIsAsleep(CGMainDisplayID()) != 0)"
    }
    var from = seen.count
    w.toggleFullScreen(nil)
    check(await until(6) { w.styleMask.contains(.fullScreen) && w.frame.width == w.screen?.frame.width }, "it fills the monitor: \(w.frame)")
    await pause(1.5)
    check(isContent(seen.last), "all of its content, and no title bar: \(why())")
    var way = seen.since(from)
    check(!way.joined().contains { $0.isTitleBar }, "no title bar in the \(way.count) frames on the way")

    engine.stop()
    from = seen.count
    engine.choose(try await filter(for: w))
    check(await until { seen.count > from && isContent(seen.last) }, "chosen while it is in full screen: the same: \(why())")
    await pause(1.2)
    check(isContent(seen.last), "and it stays so: \(why())")

    from = seen.count
    w.toggleFullScreen(nil)
    check(await until(6) { !w.styleMask.contains(.fullScreen) && isWhole(seen.last) }, "back to a window: its content only")
    way = seen.since(from)
    check(!way.joined().contains { $0.isTitleBar }, "no title bar in the \(way.count) frames on the way")
    engine.stop()
}
