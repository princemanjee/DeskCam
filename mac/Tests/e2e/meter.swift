// The receiving half of `bun run measure` on a Mac: the real app with the real Tailscale and settings of its own. It
// prints the same lines as deskcam_meter does on Windows (tests/meter.cpp): when each picture came, and the time of the
// other computer that it shows.
import AppKit
import DeskCamApp
import DeskCamCore
import ScreenCaptureKit
import TestCameras

private func wallClock() -> Double { Date().timeIntervalSince1970 * 1e6 } // microseconds

/// The time in the 48 squares of the busy window, or 0 when they cannot be read. `row` is its first line of pixels.
func timeShown(_ picture: CVPixelBuffer, row: Int = 0) -> UInt64 {
    let luma = CVPixelBufferGetBaseAddressOfPlane(picture, 0)!.assumingMemoryBound(to: UInt8.self)
    let cell = CVPixelBufferGetWidth(picture) / 80
    let line = (row + cell / 2) * CVPixelBufferGetBytesPerRowOfPlane(picture, 0)
    var code: UInt64 = 0
    for i in 0..<48 {
        let y = luma[line + i * cell + cell / 2]
        if y > 90, y < 160 { return 0 }
        code = code << 1 | (y > 125 ? 1 : 0)
    }
    let time = code >> 6
    let sum = (0..<7).reduce(UInt64(0)) { $0 + (time >> (6 * UInt64($1)) & 63) } & 63
    return sum == code & 63 ? time : 0
}

private func say(_ picture: CVPixelBuffer, at time: Double, row: Int = 0) {
    CVPixelBufferLockBaseAddress(picture, .readOnly)
    defer { CVPixelBufferUnlockBaseAddress(picture, .readOnly) }
    let luma = CVPixelBufferGetBaseAddressOfPlane(picture, 0)!.assumingMemoryBound(to: UInt8.self)
    let stride = CVPixelBufferGetBytesPerRowOfPlane(picture, 0)
    let isBlack = !(row..<CVPixelBufferGetHeight(picture)).contains { y in
        Swift.stride(from: 0, to: CVPixelBufferGetWidth(picture), by: 8).contains { luma[y * stride + $0] >= 24 }
    }
    print("frame \(Int(time)) \(isBlack ? 0 : timeShown(picture, row: row)) \(isBlack ? 1 : 0)")
}

/// Every received picture at the moment when it is handed to the preview, which gets it as ever.
private final class Tap: FrameSink {
    private let preview: FrameSink?
    private let lock = NSLock()
    private var newest: CVPixelBuffer?
    init(_ preview: FrameSink?) { self.preview = preview }
    var last: CVPixelBuffer? { lock.withLock { newest } }
    func receive(_ frame: VideoFrame) {
        let now = wallClock()
        lock.withLock { newest = frame.pixelBuffer }
        preview?.receive(frame)
        say(frame.pixelBuffer, at: now)
    }
    func feedDidStop() { preview?.feedDidStop() }
}

/// The preview as it is on the monitor, with the time at which macOS showed it.
private final class Screen: NSObject, SCStreamOutput {
    private var stream: SCStream?

    @MainActor func start(_ preview: NSWindow) async throws {
        let configuration = SCStreamConfiguration()
        (configuration.width, configuration.height) = (1280, Int(1280 * preview.frame.height / preview.frame.width))
        configuration.pixelFormat = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange
        configuration.minimumFrameInterval = CMTime(value: 1, timescale: 60)
        configuration.showsCursor = false
        let made = SCStream(filter: try await filter(for: preview), configuration: configuration, delegate: nil)
        try made.addStreamOutput(self, type: .screen, sampleHandlerQueue: DispatchQueue(label: "screen"))
        try await made.startCapture()
        stream = made
    }

    func stop() async { try? await stream?.stopCapture() }

    func stream(_ stream: SCStream, didOutputSampleBuffer sample: CMSampleBuffer, of type: SCStreamOutputType) {
        guard let all = CMSampleBufferGetSampleAttachmentsArray(sample, createIfNecessary: false) as? [[SCStreamFrameInfo: Any]],
              let info = all.first, info[.status] as? Int == SCFrameStatus.complete.rawValue, let picture = sample.imageBuffer else { return }
        let shown = (info[.displayTime] as? UInt64).map { CMTimeGetSeconds(CMClockMakeHostTimeFromSystemUnits($0)) }
        let now = CMTimeGetSeconds(CMClockGetTime(CMClockGetHostTimeClock()))
        // The picture is at the bottom of the window, under the title bar.
        say(picture, at: wallClock() - (now - (shown ?? now)) * 1e6, row: CVPixelBufferGetHeight(picture) - 720)
    }
}

/// Turns Receive on in the real menu and prints what comes. `allow`: presses Allow when DeskCam asks.
@MainActor final class ReceiveMeter {
    private let app: AppDelegate
    private let screen = Screen()
    private var asker: Timer?
    private var tap: Tap?

    init(_ app: AppDelegate) { self.app = app }

    func start(height: Int, allow: Bool, onScreen: Bool) async throws {
        app.engine.size = height == 1080 ? .hd1080 : .hd720
        if !onScreen {
            let made = Tap(app.receiver.sink)
            app.receiver.sink = made
            tap = made
        }
        _ = titles(app)
        guard press(app.menu, "Receive from my machines"), await until(12, { self.app.receiver.current.state == .waiting }),
              let preview = window("DeskCam Preview") else {
            print("Receiving did not start: \(app.receiver.current.lines)")
            exit(1)
        }
        // At the bottom of the monitor, the whole picture on it, so that each square of the clock is 16 pixels wide.
        preview.setContentSize(NSSize(width: 1280, height: 720))
        preview.setFrameOrigin(NSPoint(x: NSScreen.main!.frame.maxX - 1290, y: 10))
        if onScreen { try await screen.start(preview) }
        asker = Timer.scheduledTimer(withTimeInterval: 0.2, repeats: true) { [app] _ in
            MainActor.assumeIsolated {
                if allow, app.receiver.current.question != nil { _ = press("Allow", in: NSApp.windows.first { $0.title == "DeskCam" && $0.isVisible }) }
            }
        }
        print("ready 1280x\(height)")
    }

    func stop() async {
        asker?.invalidate()
        await screen.stop()
        window("DeskCam Preview")?.close()
    }

    /// The newest picture that came, as a file to look at. Needs no permission, as a picture of the screen would.
    func save(_ path: String) throws {
        guard let picture = tap?.last else { return }
        let image = CIImage(cvPixelBuffer: picture)
        try CIContext().writePNGRepresentation(of: image, to: URL(filePath: path), format: .RGBA8, colorSpace: CGColorSpace(name: CGColorSpace.sRGB)!)
    }
}

/// `--measure-receive [--height 1080] [--seconds n] [--port n] [--allow] [--screen] [--pictures folder] [--here]`
@MainActor func runMeasureReceive(_ words: [String]) async throws {
    func value(_ name: String) -> String? { words.firstIndex(of: name).flatMap { $0 + 1 < words.count ? words[$0 + 1] : nil } }
    let port = value("--port").flatMap { UInt16($0) } ?? FeedProtocol.port
    let settings = UserDefaults(suiteName: "deskcam-measure-receive")!
    settings.removePersistentDomain(forName: "deskcam-measure-receive")
    defer { settings.removePersistentDomain(forName: "deskcam-measure-receive") }
    let isHere = words.contains("--here")
    let tailscale = isHere ? pretendOtherMac() : Tailscale(find: AppDelegate.findTailscale)
    let receiver = FeedReceiver(tailscale: tailscale, allowed: AllowedMachines(settings: settings),
                                place: { isHere ? .success(("127.0.0.1", port)) : await tailscale.ownAddress().map { ($0, port) } })
    let cameras = TestCameras() // so that no real camera is looked for
    let app = AppDelegate(engine: Engine(settings: settings, cameras: cameras), tailscale: tailscale, sender: FeedSender(tailscale: tailscale), receiver: receiver, cameras: cameras)
    app.applicationDidFinishLaunching(Notification(name: NSApplication.didFinishLaunchingNotification))
    let meter = ReceiveMeter(app)
    try await meter.start(height: Int(value("--height") ?? "") ?? 720, allow: words.contains("--allow"), onScreen: words.contains("--screen"))
    let seconds = Int(value("--seconds") ?? "") ?? 60
    for second in 0..<seconds {
        print("cpu \(Int(wallClock())) \(String(format: "%.4f", processorSeconds()))")
        await pause(1)
        if second == seconds / 2, let folder = value("--pictures") { try meter.save("\(folder)/preview.png") }
    }
    FileHandle.standardError.write(Data("The menu at the end: \(app.receiver.current.lines.joined(separator: " | "))\n".utf8))
    await meter.stop()
    app.applicationWillTerminate(Notification(name: NSApplication.willTerminateNotification))
}
