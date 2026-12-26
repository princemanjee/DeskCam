// To measure sending to a real PC (`bun run measure`): a busy window in a program of its own, and the real app that
// sends it. The window shows the time in black and white squares, so the PC can tell how old each picture is.
import AppKit
import DeskCamApp
import DeskCamCore
import TestCameras
import ScreenCaptureKit
import TestReceiver

/// Text that scrolls up, a detailed picture that moves sideways, and the clock of this Mac in the top left corner.
/// It moves without being drawn again, so that the measurement is not of this window.
@MainActor final class Busy: NSObject {
    private let clock = CALayer()
    private let text = CALayer(), picture = CALayer()
    private var link: CADisplayLink?

    init(_ view: NSView) {
        super.init()
        let size = view.bounds.size
        let cell = size.width / 80
        view.wantsLayer = true
        let root = view.layer!
        root.masksToBounds = true
        root.backgroundColor = NSColor.black.cgColor
        let left = (size.width * 0.62).rounded()
        let words = CGRect(x: 0, y: 0, width: left, height: size.height)
        let cloth = CGRect(x: left, y: 0, width: size.width - left, height: size.height)
        for (layer, box) in [(text, words), (picture, cloth)] {
            let image = layer === text ? Self.words(Int(box.width), Int(box.height)) : Self.cloth(Int(box.width), Int(box.height))
            let frame = CALayer()
            frame.frame = box
            frame.masksToBounds = true
            layer.frame = CGRect(origin: .zero, size: box.size)
            for i in 0..<2 { // the second follows the first, so there is no end
                let copy = CALayer()
                copy.contents = image
                copy.frame = layer.bounds.offsetBy(dx: layer === picture ? CGFloat(i) * box.width : 0, dy: layer === text ? CGFloat(-i) * box.height : 0)
                layer.addSublayer(copy)
            }
            frame.addSublayer(layer)
            root.addSublayer(frame)
        }
        clock.frame = CGRect(x: 0, y: size.height - cell, width: cell * 48, height: cell)
        clock.magnificationFilter = .nearest
        root.addSublayer(clock)
        link = view.displayLink(target: self, selector: #selector(tick))
        link?.add(to: .main, forMode: .common)
    }

    @objc private func tick() {
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        // Every 5 seconds all of it is somewhere else, as when a person changes the page.
        let time = CACurrentMediaTime(), now = time + (time / 5).rounded(.down) * 1.7
        text.position.y = text.bounds.height / 2 + (now * 180).rounded().truncatingRemainder(dividingBy: text.bounds.height)
        picture.position.x = picture.bounds.width / 2 - (now * 120).rounded().truncatingRemainder(dividingBy: picture.bounds.width)
        clock.contents = Self.squares(UInt64(Date().timeIntervalSince1970 * 1000))
        CATransaction.commit()
    }

    /// 42 bits of milliseconds, the highest first, and 6 bits to check them: the sum of its groups of 6.
    nonisolated static func squares(_ time: UInt64) -> CGImage? {
        let check = (0..<7).reduce(UInt64(0)) { $0 + (time >> (6 * UInt64($1)) & 63) } & 63
        let code = time << 6 | check
        let bytes = Data((0..<48).map { code >> (47 - UInt64($0)) & 1 == 1 ? 255 : 0 })
        return CGImage(width: 48, height: 1, bitsPerComponent: 8, bitsPerPixel: 8, bytesPerRow: 48, space: CGColorSpaceCreateDeviceGray(),
                       bitmapInfo: [], provider: CGDataProvider(data: bytes as CFData)!, decode: nil, shouldInterpolate: false, intent: .defaultIntent)
    }

    /// Small coloured text, as in an editor.
    static func words(_ width: Int, _ height: Int) -> CGImage {
        let some = ["let", "frame", "if", "return", "decoder", "=", "size.width", "+", "func", "0x47653", "queue", "{", "}", "await",
                    "// why", "\"text\"", "guard", "->", "picture", "[i]"]
        let colours: [NSColor] = [.white, .systemTeal, .systemPink, .systemYellow, .systemGreen, .lightGray]
        let font = NSFont.monospacedSystemFont(ofSize: 12, weight: .regular)
        return draw(width, height) { _ in
            NSColor(srgbRed: 0.11, green: 0.12, blue: 0.15, alpha: 1).setFill()
            NSRect(x: 0, y: 0, width: width, height: height).fill()
            for y in stride(from: 0, to: height - 15, by: 16) {
                var x = CGFloat(8 + 24 * Int.random(in: 0..<5))
                while x < CGFloat(width) {
                    let word = NSAttributedString(string: some.randomElement()! + " ", attributes: [.font: font, .foregroundColor: colours.randomElement()!])
                    word.draw(at: NSPoint(x: x, y: CGFloat(y)))
                    x += word.size().width
                }
            }
        }
    }

    /// Soft colours with fine grain over them, as in a photo.
    static func cloth(_ width: Int, _ height: Int) -> CGImage {
        // Its own bytes: on macOS 27 an image of a context into whose memory they were written is black.
        var pixels = Data(count: width * height * 4)
        for y in 0..<height {
            for x in 0..<width {
                let a = Double(x) / Double(width) * 2 * .pi, b = Double(y) / Double(height) * 2 * .pi
                let grain = Double.random(in: -14...14)
                for i in 0..<3 {
                    let phase = Double(i) * 2.1
                    let v = 128 + 60 * sin(3 * a + phase + 2 * sin(2 * b)) + 30 * sin(11 * a + 7 * b + phase) + grain
                    pixels[(y * width + x) * 4 + i] = UInt8(min(max(v, 0), 255))
                }
            }
        }
        return CGImage(width: width, height: height, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: width * 4,
                       space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipLast.rawValue),
                       provider: CGDataProvider(data: pixels as CFData)!, decode: nil, shouldInterpolate: false, intent: .defaultIntent)!
    }

    private static func draw(_ width: Int, _ height: Int, _ body: (CGContext) -> Void) -> CGImage {
        let context = CGContext(data: nil, width: width, height: height, bitsPerComponent: 8, bytesPerRow: width * 4,
                                space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue)!
        NSGraphicsContext.current = NSGraphicsContext(cgContext: context, flipped: false)
        body(context)
        return context.makeImage()!
    }
}

/// One made-up camera that gives the same picture as the busy window. macOS records no screen for it, so it also works in
/// a program that was started over ssh.
final class BusyCamera: Cameras, CameraDevice, @unchecked Sendable {
    static let camera = Camera(id: "busy", name: "Busy camera")

    private let width: Int, height: Int
    private let words: CGImage, cloth: CGImage
    private let queue = DispatchQueue(label: "deskcam.test.busy")
    private let lock = NSLock()
    private var timer: DispatchSourceTimer?

    @MainActor init(width: Int) {
        self.width = width
        height = width * 9 / 16
        let left = Int((Double(width) * 0.62).rounded())
        words = Busy.words(left, height)
        cloth = Busy.cloth(width - left, height)
    }

    func list() async -> [Camera] { [Self.camera] }
    var permission: CameraPermission { .allowed }
    func ask() async -> Bool { true }
    func device(_ camera: Camera) -> CameraDevice { self }

    func start(_ size: FrameSize, onPicture: @escaping (CVPixelBuffer) -> Void, onEnded: @escaping (CameraProblem) -> Void) {
        let t = DispatchSource.makeTimerSource(flags: .strict, queue: queue)
        t.schedule(deadline: .now(), repeating: 1.0 / 60, leeway: .nanoseconds(0))
        t.setEventHandler { [weak self] in if let picture = self?.picture() { onPicture(picture) } }
        lock.withLock {
            timer?.cancel()
            timer = t
        }
        t.resume()
    }
    func resize(_ size: FrameSize) {}
    func stop() async { lock.withLock { timer?.cancel(); timer = nil } }

    private func picture() -> CVPixelBuffer? {
        var made: CVPixelBuffer?
        CVPixelBufferCreate(nil, width, height, kCVPixelFormatType_32BGRA, [kCVPixelBufferIOSurfacePropertiesKey: [:] as CFDictionary] as CFDictionary, &made)
        guard let made else { return nil }
        CVPixelBufferLockBaseAddress(made, [])
        defer { CVPixelBufferUnlockBaseAddress(made, []) }
        guard let context = CGContext(data: CVPixelBufferGetBaseAddress(made), width: width, height: height, bitsPerComponent: 8,
                                      bytesPerRow: CVPixelBufferGetBytesPerRow(made), space: CGColorSpace(name: CGColorSpace.sRGB)!,
                                      bitmapInfo: CGImageAlphaInfo.noneSkipFirst.rawValue | CGBitmapInfo.byteOrder32Little.rawValue) else { return nil }
        context.interpolationQuality = .none
        // As in `Busy.tick`: up, and aside.
        let time = CACurrentMediaTime(), now = time + (time / 5).rounded(.down) * 1.7
        let up = Int((now * 180).rounded()) % height, aside = Int((now * 120).rounded()) % cloth.width
        for i in 0..<2 {
            context.draw(cloth, in: CGRect(x: words.width - aside + i * cloth.width, y: 0, width: cloth.width, height: height))
        }
        for i in 0..<2 { context.draw(words, in: CGRect(x: 0, y: up - i * height, width: words.width, height: height)) }
        let cell = width / 80
        if let squares = Busy.squares(UInt64(Date().timeIntervalSince1970 * 1000)) {
            context.draw(squares, in: CGRect(x: 0, y: height - cell, width: cell * 48, height: cell))
        }
        return made
    }
}

/// A titled window that may hang off the monitor, so that it does not cover the owner's work.
private final class Loose: NSWindow {
    override func constrainFrameRect(_ frame: NSRect, to screen: NSScreen?) -> NSRect { frame }
}

/// The whole program, as another app that DeskCam shows.
@MainActor func runBusyWindow(width: Double, seconds: Double) {
    let size = NSSize(width: width, height: width * 9 / 16)
    let w = Loose(contentRect: NSRect(origin: .zero, size: size), styleMask: [.titled, .closable, .miniaturizable, .resizable], backing: .buffered, defer: false)
    w.isReleasedWhenClosed = false
    w.title = "DeskCam test, busy"
    let view = NSView(frame: NSRect(origin: .zero, size: size))
    w.contentView = view
    let busy = Busy(view)
    let screen = NSScreen.main!.frame
    w.setFrameOrigin(NSPoint(x: screen.maxX - 320, y: screen.minY + 260 - w.frame.height)) // only its top left corner is seen
    w.orderFrontRegardless()
    DispatchQueue.main.asyncAfter(deadline: .now() + seconds) { exit(0) } // never left behind
    withExtendedLifetime((w, busy)) { NSApplication.shared.run() }
}

func processorSeconds() -> Double {
    var used = rusage()
    getrusage(RUSAGE_SELF, &used)
    return Double(used.ru_utime.tv_sec + used.ru_stime.tv_sec) + Double(used.ru_utime.tv_usec + used.ru_stime.tv_usec) / 1e6
}

/// `--measure <PC> [--seconds n] [--width points] [--sleep at,seconds]` and, for a detour that spoils the connection,
/// `[--kbits n] [--wait ms] [--break at,seconds]`. `[--port n]` is for both ends. With `--receive` it receives at the
/// same time, with the words of `--measure-receive`, and its lines go to standard output. `--here` sends to
/// `--measure-receive --here` on this Mac, over 127.0.0.1 and with made-up answers from Tailscale. `--as-camera` sends the
/// same picture from a made-up camera and not from a window, which needs no Screen Recording.
@MainActor func runMeasure(_ words: [String]) async throws {
    func value(_ name: String) -> String? { words.firstIndex(of: name).flatMap { $0 + 1 < words.count ? words[$0 + 1] : nil } }
    let isHere = words.contains("--here")
    let name = isHere ? "test-receiver" : value("--measure") ?? ""
    let port = value("--port").flatMap { UInt16($0) } ?? FeedProtocol.port
    let seconds = Double(value("--seconds") ?? "") ?? 60

    let ask: @Sendable ([String]) async -> Data? = { arguments in
        await Tailscale.run("/Applications/Tailscale.app/Contents/MacOS/Tailscale", arguments, limit: 5)
    }
    var tailscale = isHere ? pretendTailscale() : Tailscale(ask: ask)
    guard case .success(let machines) = await tailscale.machines(), let machine = machines.first(where: { $0.name == name }) else {
        print("Tailscale knows no computer of yours called \"\(name)\".")
        exit(1)
    }
    var detour: Detour?
    if value("--kbits") ?? value("--wait") ?? value("--break") != nil {
        let made = try Detour(to: machine.address, port: port, kbits: Int(value("--kbits") ?? "") ?? 0, wait: (Double(value("--wait") ?? "") ?? 0) / 1000)
        detour = made
        // The app finds 127.0.0.1 at the other end, so it is told who is behind that. The PC checks as ever.
        tailscale = Tailscale { arguments in
            guard arguments.first == "whois" else { return await ask(arguments) }
            guard let answer = await ask(arguments.dropLast() + ["\(machine.address):\(port)"]) else { return nil }
            return Data(String(decoding: answer, as: UTF8.self).replacingOccurrences(of: "\"\(machine.address)/32\"", with: "\"127.0.0.1/32\"").utf8)
        }
    }
    let detourPort = isHere ? port : detour?.port
    let sender = FeedSender(tailscale: tailscale, detour: detour.map { d in { d.load } }) { machine in detourPort.map { ("127.0.0.1", $0) } ?? (machine.address, port) }

    let asCamera = words.contains("--as-camera")
    let other = Process()
    defer { if other.isRunning { other.terminate() } }
    var window: SCWindow?
    if !asCamera {
        other.executableURL = Bundle.main.executableURL
        other.arguments = ["--busy-window", value("--width") ?? "1920", "\(Int(seconds) + 30)"]
        try other.run()
        await pause(2)
        window = try await SCShareableContent.excludingDesktopWindows(true, onScreenWindowsOnly: true).windows
            .first { $0.owningApplication?.processID == other.processIdentifier }
        guard window != nil else {
            print("The busy window did not open.")
            exit(1)
        }
    }
    let settings = UserDefaults(suiteName: "deskcam-measure")!
    settings.removePersistentDomain(forName: "deskcam-measure")
    defer { settings.removePersistentDomain(forName: "deskcam-measure") }
    let cameras: any Cameras = asCamera ? BusyCamera(width: Int(value("--width") ?? "") ?? 1920) : TestCameras()
    let app = AppDelegate(engine: Engine(settings: settings, cameras: cameras), tailscale: tailscale, sender: sender,
                          receiver: FeedReceiver(tailscale: tailscale, allowed: AllowedMachines(settings: settings),
                                                 place: { [tailscale] in await tailscale.ownAddress().map { ($0, port) } }), cameras: cameras)
    app.applicationDidFinishLaunching(Notification(name: NSApplication.didFinishLaunchingNotification))
    if let window { app.engine.choose(SCContentFilter(desktopIndependentWindow: window)) }
    else { app.engine.choose(BusyCamera.camera, isWanted: false) }
    sender.send(to: machine)
    let meter = words.contains("--receive") ? ReceiveMeter(app) : nil
    try await meter?.start(height: Int(value("--height") ?? "") ?? 720, allow: words.contains("--allow"), onScreen: false)

    let begin = CACurrentMediaTime()
    func say(_ line: String) { print(String(format: "%6.2f  ", CACurrentMediaTime() - begin) + line) }
    /// Does one thing at a time that was asked for, and the other some seconds later.
    func plan(_ option: String, _ first: @escaping () -> Void, then second: @escaping () -> Void) {
        guard let times = value(option)?.split(separator: ",").compactMap({ Double($0) }), times.count == 2 else { return }
        Task {
            await pause(times[0])
            first()
            await pause(times[1])
            second()
        }
    }
    plan("--break") {
        say("the connection breaks")
        detour?.isBroken = true
    } then: {
        say("the connection is whole again")
        detour?.isBroken = false
    }
    // Only this app hears it.
    let events = NSWorkspace.shared.notificationCenter
    plan("--sleep") {
        say("this Mac says that it goes to sleep")
        events.post(name: NSWorkspace.willSleepNotification, object: nil)
    } then: {
        say("and that it is awake")
        events.post(name: NSWorkspace.didWakeNotification, object: nil)
    }
    var said = "", last = (at: begin, sent: sender.sent, used: processorSeconds())
    while CACurrentMediaTime() < begin + seconds {
        await pause(0.05)
        let now = CACurrentMediaTime(), current = sender.current
        let status = "\(current.state)" + (current.wanted.map { ", \($0.width)x\($0.height) wanted" } ?? "")
        if status != said {
            say(status)
            said = status
        }
        if now - last.at >= 5 {
            let sent = sender.sent, used = processorSeconds(), time = now - last.at
            say(String(format: "%.1f frames a second, %.2f Mbit/s, %.0f %% of one core", Double(sent.frames - last.sent.frames) / time,
                       Double(sent.bytes - last.sent.bytes) * 8 / time / 1e6, (used - last.used) / time * 100))
            last = (now, sent, used)
        }
    }
    await meter?.stop()
    app.applicationWillTerminate(Notification(name: NSApplication.willTerminateNotification))
}
