import CoreGraphics

public struct FrameSize: Equatable, Sendable {
    public let width: Int
    public let height: Int

    public init(width: Int, height: Int) {
        self.width = width
        self.height = height
    }

    public static let hd720 = FrameSize(width: 1280, height: 720)
    public static let hd1080 = FrameSize(width: 1920, height: 1080)
}

/// Where content of this size goes in the frame: whole, centred, aspect kept. The rest is black bars.
/// Edges are even, because the frame's colour is stored once per 2x2 pixels.
public func fit(_ content: CGSize, into frame: FrameSize) -> CGRect {
    guard content.width > 0, content.height > 0 else { return .zero }
    let scale = min(CGFloat(frame.width) / content.width, CGFloat(frame.height) / content.height)
    func bar(_ whole: Int, _ part: CGFloat) -> CGFloat {
        ((CGFloat(whole) - part) / 4).rounded() * 2
    }
    let x = min(bar(frame.width, content.width * scale), CGFloat(frame.width / 2 - 1))
    let y = min(bar(frame.height, content.height * scale), CGFloat(frame.height / 2 - 1))
    return CGRect(x: x, y: y, width: CGFloat(frame.width) - 2 * x, height: CGFloat(frame.height) - 2 * y)
}

/// Height in points of a window's title bar, or nil if it cannot be told right now.
///
/// While a window is captured, macOS covers its close, minimise and zoom buttons with a small "sharing" button.
/// That button is a window of its own, always 66x20, and centred in the title bar, also when the bar holds a
/// toolbar. For an app that places its buttons itself it stays at the standard place, which gives 32. `others` are the other windows of the same app on screen. All in screen
/// points with y down.
public func titleBarHeight(window: CGRect, others: [CGRect]) -> CGFloat? {
    let button = others.first {
        $0.size == CGSize(width: 66, height: 20)
            && (0...60).contains($0.minX - window.minX)
            && (-40...60).contains($0.minY - window.minY)
    }
    // In full screen the bar is a window above the content.
    return button.map { max(0, 2 * ($0.midY - window.minY)) }
}

/// The part of a captured surface to show, in whole pixels, y down. A pixel that is partly title bar is left out.
/// - content: where the window is in the surface, in points
/// - contentScale: how much the window was shrunk to fit the surface
/// - titleBar: height to leave out, in points of the window
public func visiblePart(content: CGRect, pixelsPerPoint: CGFloat, contentScale: CGFloat, titleBar: CGFloat) -> CGRect {
    let noise: CGFloat = 0.001
    let left = (content.minX * pixelsPerPoint - noise).rounded(.up)
    let right = (content.maxX * pixelsPerPoint + noise).rounded(.down)
    let top = ((content.minY + titleBar * contentScale) * pixelsPerPoint - noise).rounded(.up)
    let bottom = (content.maxY * pixelsPerPoint + noise).rounded(.down)
    guard right > left, bottom > top else { return .zero }
    return CGRect(x: left, y: top, width: right - left, height: bottom - top)
}
