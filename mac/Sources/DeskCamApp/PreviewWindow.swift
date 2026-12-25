import AppKit
import AVFoundation
import DeskCamCore

/// Shows the frames exactly as a camera or a receiver would get them; while Receive is on, those of the other machine.
@MainActor
final class PreviewWindow: NSObject, NSWindowDelegate {
    private let window: NSWindow
    private let message = NSTextField(wrappingLabelWithString: "")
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
        message.isSelectable = false
        message.textColor = .white
        // It can be over a picture of any colour: a refused camera leaves the source of before on show.
        message.drawsBackground = true
        message.backgroundColor = NSColor(white: 0, alpha: 0.7)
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
        window.delegate = self
        window.collectionBehavior = .fullScreenPrimary // the green button; an app without a Dock icon has to ask for it
        engine.feed.add(picture.own)
        for name in [NSApplication.didHideNotification, NSApplication.didUnhideNotification] {
            NotificationCenter.default.addObserver(self, selector: #selector(look), name: name, object: nil)
        }
    }

    /// Shows the window without taking the keyboard from the app in front.
    func show() {
        if !placed {
            placed = true
            window.center()
            window.setFrameAutosaveName("Preview")
        }
        if window.isMiniaturized { window.deminiaturize(nil) }
        window.orderFrontRegardless()
        isOpen = true
        look()
    }

    /// Open, and neither minimised nor hidden with the app.
    var isShown: Bool { picture.isShown }
    /// `isShown` is another.
    var onChange: (() -> Void)?

    /// Where the pictures of another machine go.
    var received: FrameSink { picture.received }
    /// Which of the two is shown. The other one is left out.
    var isReceiving: Bool {
        get { picture.isReceiving }
        set { picture.isReceiving = newValue }
    }

    private var isOpen = false

    @objc private func look() {
        let isShown = isOpen && !window.isMiniaturized && !NSApp.isHidden
        guard isShown != picture.isShown else { return }
        picture.isShown = isShown
        onChange?()
    }

    func windowWillClose(_ notification: Notification) {
        isOpen = false
        look()
    }

    func windowDidMiniaturize(_ notification: Notification) { look() }
    func windowDidDeminiaturize(_ notification: Notification) { look() }

    func say(_ text: String) {
        message.stringValue = text
        message.isHidden = text.isEmpty
    }
}

private final class PreviewPicture {
    let layer = AVSampleBufferDisplayLayer()
    private(set) lazy var own: FrameSink = Way(self, isReceived: false)
    private(set) lazy var received: FrameSink = Way(self, isReceived: true)
    private let lock = NSLock() // the two come on queues of their own
    private var shown = false
    private var receiving = false

    /// One of the two sources of pictures.
    private final class Way: FrameSink {
        private let picture: PreviewPicture // both live as long as the app
        private let isReceived: Bool
        init(_ picture: PreviewPicture, isReceived: Bool) {
            self.picture = picture
            self.isReceived = isReceived
        }
        func receive(_ frame: VideoFrame) { picture.show(frame, isReceived) }
        func feedDidStop() { picture.clear(isReceived) }
    }

    var isShown: Bool {
        get { lock.withLock { shown } }
        set { lock.withLock { shown = newValue } }
    }

    var isReceiving: Bool {
        get { lock.withLock { receiving } }
        set {
            lock.withLock {
                guard newValue != receiving else { return }
                receiving = newValue
                flush() // the last picture of the other one
            }
        }
    }

    init() {
        layer.videoGravity = .resizeAspect
        layer.backgroundColor = .black
    }

    private func show(_ frame: VideoFrame, _ isReceived: Bool) {
        lock.withLock {
            guard shown, isReceived == receiving, let sample = Self.sample(frame) else { return }
            let renderer = layer.sampleBufferRenderer
            if renderer.status == .failed || renderer.requiresFlushToResumeDecoding { renderer.flush() }
            renderer.enqueue(sample)
        }
    }

    private func clear(_ isReceived: Bool) {
        lock.withLock { if isReceived == receiving { flush() } }
    }

    private func flush() {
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
