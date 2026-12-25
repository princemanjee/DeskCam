import AVFoundation
import DeskCamCore

/// The real cameras, through AVFoundation. No test uses this: macOS could count the request as that of the terminal.
public struct SystemCameras: Cameras {
    public init() {}

    public func list() async -> [Camera] {
        // Not on the main thread: the first time takes a moment.
        await Task.detached {
            // A phone used as a camera is among the built-in ones, as long as Info.plist does not ask for its own type.
            AVCaptureDevice.DiscoverySession(deviceTypes: [.builtInWideAngleCamera, .external, .continuityCamera], mediaType: .video, position: .unspecified)
                .devices.map { Camera(id: $0.uniqueID, name: $0.localizedName) }
        }.value
    }

    public var permission: CameraPermission {
        switch AVCaptureDevice.authorizationStatus(for: .video) {
        case .authorized: .allowed
        case .notDetermined: .notAsked
        default: .refused
        }
    }

    public func ask() async -> Bool { await AVCaptureDevice.requestAccess(for: .video) }

    public func device(_ camera: Camera) -> CameraDevice { SystemCamera(id: camera.id) }
}

private final class SystemCamera: NSObject, CameraDevice, AVCaptureVideoDataOutputSampleBufferDelegate, @unchecked Sendable {
    private let id: String
    /// Everything that can block, `startRunning` above all.
    private let queue = DispatchQueue(label: "deskcam.camera", qos: .userInitiated)
    private let pictures = DispatchQueue(label: "deskcam.camera.pictures", qos: .userInteractive)

    // Only used on `queue`.
    private var session: AVCaptureSession?
    private var device: AVCaptureDevice?
    private var choice: CameraFormatChoice?
    private var isStopped = false
    private var watching: [Any] = []
    private var onEnded: ((CameraProblem) -> Void)?

    // Set before the first picture.
    private var onPicture: ((CVPixelBuffer) -> Void)?

    init(id: String) {
        self.id = id
    }

    func start(_ size: FrameSize, onPicture: @escaping (CVPixelBuffer) -> Void, onEnded: @escaping (CameraProblem) -> Void) {
        queue.async { [self] in
            guard !isStopped else { return }
            self.onPicture = onPicture
            self.onEnded = onEnded
            if let problem = open(size) { onEnded(problem) }
        }
    }

    func resize(_ size: FrameSize) {
        queue.async { [self] in
            guard let session, let device, let new = best(device, size), new != choice else { return }
            session.stopRunning()
            run(session, device, new)
        }
    }

    func stop() async {
        await withCheckedContinuation { done in
            queue.async { [self] in
                isStopped = true
                watching.forEach { NotificationCenter.default.removeObserver($0) }
                watching = []
                session?.stopRunning()
                session = nil
                device = nil
                done.resume()
            }
        }
    }

    func captureOutput(_ output: AVCaptureOutput, didOutput sample: CMSampleBuffer, from connection: AVCaptureConnection) {
        if let picture = sample.imageBuffer { onPicture?(picture) }
    }

    // MARK: - On `queue`

    private func open(_ size: FrameSize) -> CameraProblem? {
        // Making an input would ask the person, and only a choice in the menu may do that.
        guard AVCaptureDevice.authorizationStatus(for: .video) == .authorized else { return .noPicture }
        guard let device = AVCaptureDevice(uniqueID: id), device.isConnected else { return .unplugged }
        guard let input = try? AVCaptureDeviceInput(device: device) else { return .noPicture }
        let session = AVCaptureSession()
        let output = AVCaptureVideoDataOutput()
        guard session.canAddInput(input), session.canAddOutput(output) else { return .noPicture }
        session.beginConfiguration()
        session.addInput(input)
        session.addOutput(output)
        output.videoSettings = [kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA]
        output.setSampleBufferDelegate(self, queue: pictures)
        if let connection = output.connection(with: .video), connection.isVideoMirroringSupported {
            connection.automaticallyAdjustsVideoMirroring = false
            connection.isVideoMirrored = false
        }
        session.commitConfiguration()

        self.session = session
        self.device = device
        watch(session)
        run(session, device, best(device, size))
        return nil
    }

    private func watch(_ session: AVCaptureSession) {
        let center = NotificationCenter.default
        watching = [
            center.addObserver(forName: AVCaptureDevice.wasDisconnectedNotification, object: nil, queue: nil) { [weak self] news in
                if let self, (news.object as? AVCaptureDevice)?.uniqueID == id { ended(.unplugged) }
            },
            center.addObserver(forName: AVCaptureSession.runtimeErrorNotification, object: session, queue: nil) { [weak self] _ in self?.ended(.noPicture) },
        ]
    }

    /// On any thread. An error can come before macOS says that the camera is gone, so look.
    private func ended(_ why: CameraProblem) {
        queue.async { [self] in
            guard let device else { return }
            onEnded?(device.isConnected ? why : .unplugged)
        }
    }

    private func best(_ device: AVCaptureDevice, _ size: FrameSize) -> CameraFormatChoice? {
        bestFormat(of: device.formats.map { format in
            let pixels = CMVideoFormatDescriptionGetDimensions(format.formatDescription)
            return CameraFormat(size: FrameSize(width: Int(pixels.width), height: Int(pixels.height)),
                                rates: format.videoSupportedFrameRateRanges.map { min($0.minFrameRate, $0.maxFrameRate)...$0.maxFrameRate },
                                isCompressed: Self.compressed.contains(format.formatDescription.mediaSubType.rawValue))
        }, for: size)
    }

    private static let compressed: Set<FourCharCode> = [
        kCMVideoCodecType_JPEG, kCMVideoCodecType_JPEG_OpenDML, kCMVideoCodecType_H264, kCMVideoCodecType_HEVC,
    ]

    private func run(_ session: AVCaptureSession, _ device: AVCaptureDevice, _ choice: CameraFormatChoice?) {
        self.choice = choice
        // Locked until the session runs, or macOS may choose a format of its own.
        let isLocked = (try? device.lockForConfiguration()) != nil
        if isLocked, let choice {
            let format = device.formats[choice.format], range = format.videoSupportedFrameRateRanges[choice.range]
            // The camera's own numbers at both ends: any other time, however near, is an exception.
            let time = choice.rate >= range.maxFrameRate ? range.minFrameDuration
                : choice.rate <= range.minFrameRate ? range.maxFrameDuration
                : CMTime(value: 1, timescale: CMTimeScale(choice.rate.rounded()))
            device.activeFormat = format
            device.activeVideoMinFrameDuration = time
            device.activeVideoMaxFrameDuration = time
        }
        session.startRunning()
        if isLocked { device.unlockForConfiguration() }
    }
}
