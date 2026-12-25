// Made-up cameras. No test uses a real one: macOS could count the request as that of the terminal that runs it.
import CoreVideo
import DeskCamApp
import DeskCamCore
import Foundation

public final class TestCameras: Cameras, @unchecked Sendable {
    public static let blue = Camera(id: "blue", name: "Blue camera"), red = Camera(id: "red", name: "Red camera")

    private let lock = NSLock()
    private var found: [Camera]
    private var allowed: CameraPermission
    private var waiting: [CheckedContinuation<Bool, Never>] = []
    private var events: [String] = []
    private var devices: [TestCamera] = []
    private var silent = false
    private let answer: Bool?

    /// - answer: what the person says at once when asked. Without it they wait for `answer(_:)`.
    public init(_ found: [Camera] = [blue, red], permission: CameraPermission = .allowed, answer: Bool? = nil) {
        self.found = found
        allowed = permission
        self.answer = answer
    }

    /// "asked", "blue on 1280x720", "blue resized 1920x1080", "blue off", in their order.
    public var log: [String] { lock.withLock { events } }
    /// The cameras that are on now.
    public var on: [String] { lock.withLock { devices.filter(\.isOn).map(\.id) } }
    /// The camera that was opened last.
    public var newest: TestCamera? { lock.withLock { devices.last } }
    /// Cameras opened from now on give no picture.
    public var isSilent: Bool {
        get { lock.withLock { silent } }
        set { lock.withLock { silent = newValue } }
    }

    /// What the person says to macOS.
    public func answer(_ yes: Bool) {
        let all = lock.withLock {
            allowed = yes ? .allowed : .refused
            defer { waiting = [] }
            return waiting
        }
        all.forEach { $0.resume(returning: yes) }
    }

    /// Changed in System Settings.
    public func allow() { lock.withLock { allowed = .allowed } }

    public func list() async -> [Camera] { lock.withLock { found } }
    public var permission: CameraPermission { lock.withLock { allowed } }

    public func ask() async -> Bool {
        note("asked")
        if let answer {
            self.answer(answer)
            return answer
        }
        return await withCheckedContinuation { asking in lock.withLock { waiting.append(asking) } }
    }

    public func device(_ camera: Camera) -> CameraDevice {
        let device = TestCamera(id: camera.id, isSilent: isSilent) { [weak self] in self?.note($0) }
        lock.withLock { devices.append(device) }
        return device
    }

    private func note(_ event: String) { lock.withLock { events.append(event) } }
}

/// 640x480, all blue or all red, with a green bar that runs from the top to the bottom.
public final class TestCamera: CameraDevice, @unchecked Sendable {
    public let id: String
    private let queue = DispatchQueue(label: "deskcam.test.camera")
    private let note: (String) -> Void
    private let lock = NSLock()
    private var running = false
    private var silent: Bool
    private var timer: DispatchSourceTimer?
    private var onPicture: ((CVPixelBuffer) -> Void)?
    private var onEnded: ((CameraProblem) -> Void)?

    init(id: String, isSilent: Bool, note: @escaping (String) -> Void) {
        self.id = id
        silent = isSilent
        self.note = note
    }

    public var isOn: Bool { lock.withLock { running } }
    /// It gives no more pictures, or gives them again.
    public var isSilent: Bool {
        get { lock.withLock { silent } }
        set { lock.withLock { silent = newValue } }
    }

    public func unplug() { onEnded?(.unplugged) }
    /// A picture that was on its way, also after `stop`.
    public func deliver() { onPicture?(picture()) }

    public func start(_ size: FrameSize, onPicture: @escaping (CVPixelBuffer) -> Void, onEnded: @escaping (CameraProblem) -> Void) {
        note("\(id) on \(size.width)x\(size.height)")
        lock.withLock { running = true }
        self.onPicture = onPicture
        self.onEnded = onEnded
        let t = DispatchSource.makeTimerSource(queue: queue)
        t.schedule(deadline: .now(), repeating: 1.0 / 30)
        t.setEventHandler { [weak self] in if let self, !isSilent { deliver() } }
        timer = t
        t.resume()
    }

    public func resize(_ size: FrameSize) { note("\(id) resized \(size.width)x\(size.height)") }

    public func stop() async {
        timer?.cancel()
        // One that never started was never on.
        if lock.withLock({ defer { running = false }; return running }) { note("\(id) off") }
    }

    private func picture() -> CVPixelBuffer {
        var made: CVPixelBuffer?
        CVPixelBufferCreate(nil, 640, 480, kCVPixelFormatType_32BGRA, [kCVPixelBufferIOSurfacePropertiesKey: [:] as CFDictionary] as CFDictionary, &made)
        let picture = made!
        CVPixelBufferLockBaseAddress(picture, [])
        defer { CVPixelBufferUnlockBaseAddress(picture, []) }
        let row = CVPixelBufferGetBytesPerRow(picture) / 4, pixels = CVPixelBufferGetBaseAddress(picture)!.assumingMemoryBound(to: UInt32.self)
        let background: UInt32 = id == "red" ? 0xffff_0000 : 0xff00_00ff
        let bar = Int(ProcessInfo.processInfo.systemUptime.truncatingRemainder(dividingBy: 1.5) / 1.5 * 440)
        for y in 0..<480 {
            (pixels + y * row).update(repeating: (bar..<bar + 40).contains(y) ? 0xff00_ff00 : background, count: 640)
        }
        return picture
    }
}
