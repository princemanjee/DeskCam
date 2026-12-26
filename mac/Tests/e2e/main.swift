// Captures coloured test windows through the real engine and reads the frames a camera would get.
// Shows small windows at the bottom right of the main monitor for about 20 seconds; never takes the focus.
// Needs screen recording for the terminal that runs it; the app itself does not, because its user picks.
import AppKit
import DeskCamApp
import DeskCamCore
import TestCameras
import ScreenCaptureKit

setvbuf(stdout, nil, _IONBF, 0)

/// Y, Cb, Cr.
struct Colour { let y, cb, cr: Int
    var isBlack: Bool { y < 24 }
    var isBlue: Bool { cb > 190 }
    var isGreen: Bool { cb < 90 && cr < 90 }
    /// Title bars are grey or white; the test windows have no such colour.
    var isTitleBar: Bool { y > 60 && abs(cb - 128) < 12 && abs(cr - 128) < 12 }
}

func column(_ b: CVPixelBuffer) -> [Colour] {
    CVPixelBufferLockBaseAddress(b, .readOnly)
    defer { CVPixelBufferUnlockBaseAddress(b, .readOnly) }
    let luma = CVPixelBufferGetBaseAddressOfPlane(b, 0)!.assumingMemoryBound(to: UInt8.self)
    let chroma = CVPixelBufferGetBaseAddressOfPlane(b, 1)!.assumingMemoryBound(to: UInt8.self)
    let x = CVPixelBufferGetWidth(b) / 2 / 2 * 2
    return (0..<CVPixelBufferGetHeight(b)).map { y in
        let c = y / 2 * CVPixelBufferGetBytesPerRowOfPlane(b, 1) + x
        return Colour(y: Int(luma[y * CVPixelBufferGetBytesPerRowOfPlane(b, 0) + x]), cb: Int(chroma[c]), cr: Int(chroma[c + 1]))
    }
}

/// Reads the middle column of every frame.
final class Watcher: FrameSink {
    private let lock = NSLock()
    private var columns: [[Colour]] = []
    private var times: [Double] = []
    private(set) var stops = 0
    func receive(_ frame: VideoFrame) {
        let c = column(frame.pixelBuffer)
        lock.withLock { columns.append(c); times.append(frame.time.seconds) }
    }
    func feedDidStop() { lock.withLock { stops += 1 } }
    var last: [Colour] { lock.withLock { columns.last ?? [] } }
    var count: Int { lock.withLock { columns.count } }
    func since(_ n: Int) -> [[Colour]] { lock.withLock { Array(columns[n...]) } }
    func longestGap(since n: Int) -> Double { lock.withLock { zip(times[n...], times[n...].dropFirst()).map { $1 - $0 }.max() ?? 0 } }
}

var failures = 0
func check(_ ok: Bool, _ what: String) {
    print(ok ? "  ok    \(what)" : "  FAIL  \(what)")
    if !ok { failures += 1 }
}
func pause(_ seconds: Double) async { try? await Task.sleep(for: .seconds(seconds)) }

@MainActor func until(_ seconds: Double = 3, _ done: () -> Bool) async -> Bool {
    let end = Date().addingTimeInterval(seconds)
    while Date() < end {
        if done() { return true }
        await pause(0.02)
    }
    return done()
}

/// Green content with a blue strip as its first 20 points, so a cut that is off by a pixel shows.
final class Content: NSView {
    override func draw(_ r: NSRect) {
        NSColor(srgbRed: 0, green: 1, blue: 0, alpha: 1).setFill()
        bounds.fill()
        NSColor(srgbRed: 0, green: 0, blue: 1, alpha: 1).setFill()
        NSRect(x: 0, y: bounds.maxY - 20, width: bounds.width, height: 20).fill()
    }
}

@MainActor func makeWindow(toolbar: Bool = false, bare: Bool = false, buttons: Bool = true, title: String = "DeskCam test") -> NSWindow {
    let style: NSWindow.StyleMask = bare ? .borderless : !buttons ? .titled : [.titled, .closable, .miniaturizable, .resizable]
    let w = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 400, height: 300), styleMask: style, backing: .buffered, defer: false)
    w.isReleasedWhenClosed = false
    w.title = title
    if toolbar {
        w.toolbar = NSToolbar(identifier: "test")
        w.toolbarStyle = .unified
    }
    w.contentView = Content()
    w.setContentSize(NSSize(width: 400, height: 300))
    w.setFrameOrigin(NSPoint(x: NSScreen.main!.frame.maxX - 760, y: 90))
    w.orderFrontRegardless()
    return w
}

@MainActor func filter(for w: NSWindow) async throws -> SCContentFilter {
    for _ in 0..<50 {
        let all = try await SCShareableContent.excludingDesktopWindows(true, onScreenWindowsOnly: true)
        if let found = all.windows.first(where: { $0.windowID == CGWindowID(w.windowNumber) }) { return SCContentFilter(desktopIndependentWindow: found) }
        await pause(0.05)
    }
    throw CocoaError(.featureUnsupported)
}

/// 400x300 content is shown at 960x720: blue from the first row, green to the last.
func isWhole(_ c: [Colour]) -> Bool {
    c.count == 720 && c[0].isBlue && c[40].isBlue && c[56].isGreen && c[719].isGreen && !c.contains { $0.isTitleBar }
}

@MainActor func run() async throws {
    let settings = UserDefaults(suiteName: "deskcam-e2e")!
    settings.removePersistentDomain(forName: "deskcam-e2e")
    let engine = Engine(settings: settings, cameras: TestCameras())
    let seen = Watcher()
    engine.feed.add(seen)

    print("a window with a plain title bar")
    let w = makeWindow()
    engine.choose(try await filter(for: w))
    check(await until { isWhole(seen.last) }, "shows its content only, to the pixel")
    check(!seen.since(0).joined().contains { $0.isTitleBar }, "the title bar was never seen")

    print("moving, resizing, covering")
    var from = seen.count
    for i in 0..<50 {
        w.setFrame(NSRect(x: w.frame.minX - 2, y: 90, width: 400 + CGFloat(i * 5), height: 332 + CGFloat(i % 25) * 9), display: true)
        await pause(0.02)
    }
    await pause(0.3)
    let live = seen.since(from)
    check(!live.joined().contains { $0.isTitleBar }, "no title bar in \(live.count) frames of live resizing")
    check(live.allSatisfy { ($0.first { !$0.isBlack && $0.y > 28 })?.isBlue == true }, "every one of them starts at the first row of content")
    w.setFrame(NSRect(x: NSScreen.main!.frame.maxX - 150, y: 90, width: 400, height: 332), display: true)
    check(await until { isWhole(seen.last) }, "whole when mostly off the monitor")
    w.setFrameOrigin(NSPoint(x: NSScreen.main!.frame.maxX - 760, y: 90))
    let cover = NSWindow(contentRect: w.frame, styleMask: .borderless, backing: .buffered, defer: false)
    cover.isReleasedWhenClosed = false
    cover.backgroundColor = .red
    cover.orderFrontRegardless()
    from = seen.count
    await pause(0.5)
    check(seen.since(from).allSatisfy(isWhole), "whole when covered by another window")
    cover.orderOut(nil)

    print("Hide title bar")
    engine.hideTitleBar = false
    check(await until { seen.last.prefix(20).contains { $0.isTitleBar } }, "off: the title bar is back")
    engine.hideTitleBar = true
    check(await until { isWhole(seen.last) }, "on: gone again")

    print("minimised")
    w.miniaturize(nil)
    await pause(1)
    check(engine.state == .running && isWhole(seen.last), "the last picture stays (\(engine.state))")
    w.deminiaturize(nil)
    check(await until { isWhole(seen.last) }, "live again when restored")

    print("another source while running")
    let tall = makeWindow(toolbar: true)
    await pause(0.5) // its opening animation; nobody picks a window faster
    let height = tall.frame.height - tall.contentLayoutRect.height
    from = seen.count
    engine.choose(try await filter(for: tall))
    await pause(1)
    check(isWhole(seen.last), "a window with a toolbar in a \(Int(height)) point title bar: content only")
    check(!seen.since(from).joined().contains { $0.isTitleBar }, "no title bar during the change")
    let bare = makeWindow(bare: true)
    engine.choose(try await filter(for: bare))
    from = seen.count
    await pause(1.5)
    check(isWhole(seen.last) && !seen.since(from).joined().contains { $0.isTitleBar }, "a window without a title bar is not cut")
    bare.close()
    // To the window server these two look the same (ADR 2), and cutting the one would cut content off the other.
    let buttonless = makeWindow(buttons: false)
    engine.choose(try await filter(for: buttonless))
    check(await until { seen.last.prefix(20).contains { $0.isTitleBar } && seen.last.last?.isGreen == true },
          "a title bar without close, minimise and zoom buttons cannot be measured, so it stays")
    buttonless.close()
    let all = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
    let monitor = all.displays.first { $0.displayID == CGMainDisplayID() }!
    engine.choose(SCContentFilter(display: monitor, excludingWindows: []))
    check(await until { !seen.last.contains { $0.isBlue } || !isWhole(seen.last) }, "a monitor takes over")
    check(seen.longestGap(since: from) < 0.1 && seen.stops == 0, "frames never stopped (longest gap \(Int(seen.longestGap(since: from) * 1000)) ms)")

    print("size")
    engine.size = .hd1080
    check(await until { seen.last.count == 1080 }, "1920x1080")
    engine.size = .hd720
    check(await until { seen.last.count == 720 }, "1280x720")

    print("the picker is open")
    engine.choose(try await filter(for: w))
    _ = await until { isWhole(seen.last) }
    from = seen.count
    await engine.pause()
    await pause(0.3)
    check(seen.since(from).allSatisfy(isWhole) && seen.count > from + 5, "frames go on with the last picture")
    w.setContentSize(NSSize(width: 800, height: 300))
    await pause(0.2)
    check(isWhole(seen.last), "the source is not captured meanwhile")
    engine.resume()
    check(await until { seen.last[0].isBlack && seen.last[360].isGreen }, "cancelled: live again")
    w.setContentSize(NSSize(width: 400, height: 300))
    _ = await until { isWhole(seen.last) }

    print("stop and start")
    engine.choose(try await filter(for: w))
    _ = await until { isWhole(seen.last) }
    engine.stop()
    from = seen.count
    await pause(0.3)
    check(engine.state == .stopped && seen.count == from && seen.stops == 1, "stop: no more frames")
    engine.start()
    check(await until { seen.count > from && isWhole(seen.last) }, "start: the same window is back")
    engine.start(); engine.stop(); engine.start(); engine.stop()
    from = seen.count
    await pause(0.7)
    check(engine.state == .stopped && seen.count == from, "fast start and stop ends stopped")
    engine.start()
    _ = await until { seen.count > from && isWhole(seen.last) }

    print("the window closes, but its app keeps it")
    w.close()
    from = seen.count
    await pause(0.7)
    check(isWhole(seen.last) && seen.count > from + 15, "it cannot be told from a minimised one: the last picture stays")

    print("the window's app quits")
    let other = Process()
    other.executableURL = Bundle.main.executableURL
    other.arguments = ["--window"]
    try other.run()
    defer { other.terminate() }
    await pause(1)
    let windows = try await SCShareableContent.excludingDesktopWindows(true, onScreenWindowsOnly: true).windows
    guard let theirs = windows.first(where: { $0.owningApplication?.processID == other.processIdentifier }) else {
        return check(false, "the other app shows a window")
    }
    engine.choose(SCContentFilter(desktopIndependentWindow: theirs))
    check(await until { isWhole(seen.last) }, "its window is shown without title bar")
    other.terminate()
    check(await until { engine.state == .lost("The window was closed.") }, "DeskCam says that it closed (\(engine.state))")
    check(await until { seen.last.allSatisfy { $0.isBlack } }, "the picture is black")
    from = seen.count
    await pause(0.3)
    check(seen.count > from + 5, "frames go on")
    engine.stop()
    tall.close()
    settings.removePersistentDomain(forName: "deskcam-e2e")
}

let app = NSApplication.shared
app.setActivationPolicy(.accessory)
if CommandLine.arguments.contains("--window") {
    let w = MainActor.assumeIsolated { makeWindow(title: "DeskCam test, other app") }
    DispatchQueue.main.asyncAfter(deadline: .now() + 20) { exit(0) } // never left behind
    withExtendedLifetime(w) { app.run() }
}
if let at = CommandLine.arguments.firstIndex(of: "--busy-window") {
    MainActor.assumeIsolated { runBusyWindow(width: Double(CommandLine.arguments[at + 1])!, seconds: Double(CommandLine.arguments[at + 2])!) }
}
if CommandLine.arguments.contains("--by-hand") {
    Task { @MainActor in
        do { try await runByHand() } catch { print("stopped by an error: \(error)"); exit(1) }
    }
    app.run()
}
if let at = CommandLine.arguments.firstIndex(of: "--restarted") {
    let port = UInt16(CommandLine.arguments[at + 1])!
    Task { @MainActor in
        await runRestarted(port: port)
        exit(0)
    }
    app.run()
}
if CommandLine.arguments.contains("--remembered") {
    Task { @MainActor in
        do { try await runRemembered() } catch { print("stopped by an error: \(error)") }
        exit(0)
    }
    app.run()
}
if CommandLine.arguments.contains("--receive-restarted") {
    Task { @MainActor in
        await runReceiveRestarted()
        exit(0)
    }
    app.run()
}
if CommandLine.arguments.contains("--receive-by-hand") {
    MainActor.assumeIsolated { runReceiveByHand() }
}
if CommandLine.arguments.contains("--listen") {
    Task { @MainActor in
        await runListen()
        exit(failures == 0 ? 0 : 1)
    }
    app.run()
}
if CommandLine.arguments.contains("--measure-receive") {
    Task { @MainActor in
        do { try await runMeasureReceive(CommandLine.arguments) } catch { print("stopped by an error: \(error)"); exit(1) }
        exit(0)
    }
    app.run()
}
guard CommandLine.arguments.contains("--as-camera") || CGPreflightScreenCaptureAccess() else {
    print("This terminal needs Screen Recording in System Settings > Privacy & Security.")
    exit(2)
}
guard !CommandLine.arguments.contains("--system") || AXIsProcessTrusted() else {
    print("This terminal needs Accessibility in System Settings > Privacy & Security.")
    exit(2)
}
if CommandLine.arguments.contains("--measure") {
    Task { @MainActor in
        do { try await runMeasure(CommandLine.arguments) } catch { print("stopped by an error: \(error)"); exit(1) }
        exit(0)
    }
    app.run()
}
Task { @MainActor in
    do {
        if let at = CommandLine.arguments.firstIndex(of: "--system") {
            try await runSystem(copy: URL(fileURLWithPath: CommandLine.arguments[at + 1]))
        } else if CommandLine.arguments.contains("--camera") {
            try await runCamera()
        } else if CommandLine.arguments.contains("--send") {
            try await runSend()
        } else if CommandLine.arguments.contains("--receive") {
            try await runReceive()
        } else {
            try await run()
        }
    } catch { check(false, "stopped by an error: \(error)") }
    print(failures == 0 ? "e2e: all passed" : "e2e: \(failures) failed")
    exit(failures == 0 ? 0 : 1)
}
DispatchQueue.main.asyncAfter(deadline: .now() + 60) { print("e2e: took too long"); exit(1) }
app.run()
