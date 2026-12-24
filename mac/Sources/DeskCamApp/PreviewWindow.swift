import AppKit
import AVFoundation
import DeskCamCore

/// Shows the frames exactly as a camera or a receiver would get them.
@MainActor
final class PreviewWindow: NSObject, NSWindowDelegate {
    private let window: NSWindow
    private let message = NSTextField(labelWithString: "")
    private let picture: PreviewPicture
    private var placed = false

    init(engine: Engine) {
        let start = NSRect(x: 0, y: 0, width: 640, height: 360)
        window = NSWindow(contentRect: start, styleMask: [.titled, .closable, .miniaturizable, .resizable], backing: .buffered, defer: true)
        picture = PreviewPicture()
        super.init()

        let view = NSView(frame: start)
        view.wantsLayer = true
        view.layer = picture.layer
        message.textColor = .white
        message.alignment = .center
        message.maximumNumberOfLines = 3
        message.translatesAutoresizingMaskIntoConstraints = false
        view.addSubview(message)
        NSLayoutConstraint.activate([
            message.centerXAnchor.constraint(equalTo: view.centerXAnchor),
            message.centerYAnchor.constraint(equalTo: view.centerYAnchor),
            message.widthAnchor.constraint(lessThanOrEqualTo: view.widthAnchor, constant: -40),
        ])

        window.title = "DeskCam Preview"
        window.contentView = view
        window.contentAspectRatio = NSSize(width: 16, height: 9)
        window.contentMinSize = NSSize(width: 320, height: 180)
        window.isReleasedWhenClosed = false
        // Or a captured monitor would show the preview inside the preview. `--args -previewInCaptures YES` is for tests.
        if !UserDefaults.standard.bool(forKey: "previewInCaptures") { window.sharingType = .none }
        window.delegate = self
        engine.feed.add(picture)
    }

    /// Shows the window without taking the keyboard from the app in front.
    func show() {
        if !placed {
            placed = true
            window.center()
            window.setFrameAutosaveName("Preview")
        }
        window.orderFrontRegardless()
        picture.isShown = true
    }

    func windowWillClose(_ notification: Notification) {
        picture.isShown = false
    }

    func say(_ text: String) {
        message.stringValue = text
        message.isHidden = text.isEmpty
    }
}

private final class PreviewPicture: FrameSink {
    let layer = AVSampleBufferDisplayLayer()
    private let lock = NSLock()
    private var shown = false

    var isShown: Bool {
        get { lock.withLock { shown } }
        set { lock.withLock { shown = newValue } }
    }

    init() {
        layer.videoGravity = .resizeAspect
        layer.backgroundColor = .black
    }

    func receive(_ frame: VideoFrame) {
        guard isShown, let sample = Self.sample(frame) else { return }
        let renderer = layer.sampleBufferRenderer
        if renderer.status == .failed || renderer.requiresFlushToResumeDecoding { renderer.flush() }
        renderer.enqueue(sample)
    }

    func feedDidStop() {
        layer.sampleBufferRenderer.flush(removingDisplayedImage: true, completionHandler: nil)
    }

    private static func sample(_ frame: VideoFrame) -> CMSampleBuffer? {
        var format: CMVideoFormatDescription?
        CMVideoFormatDescriptionCreateForImageBuffer(allocator: nil, imageBuffer: frame.pixelBuffer, formatDescriptionOut: &format)
        guard let format else { return nil }
        var timing = CMSampleTimingInfo(duration: .invalid, presentationTimeStamp: frame.time, decodeTimeStamp: .invalid)
        var sample: CMSampleBuffer?
        CMSampleBufferCreateReadyWithImageBuffer(allocator: nil, imageBuffer: frame.pixelBuffer, formatDescription: format,
                                                 sampleTiming: &timing, sampleBufferOut: &sample)
        guard let sample, let all = CMSampleBufferGetSampleAttachmentsArray(sample, createIfNecessary: true) else { return nil }
        let first = unsafeBitCast(CFArrayGetValueAtIndex(all, 0), to: CFMutableDictionary.self)
        CFDictionarySetValue(first, Unmanaged.passUnretained(kCMSampleAttachmentKey_DisplayImmediately).toOpaque(),
                             Unmanaged.passUnretained(kCFBooleanTrue).toOpaque())
        return sample
    }
}
