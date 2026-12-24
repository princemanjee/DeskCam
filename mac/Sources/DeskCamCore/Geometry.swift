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

/// Height in points of a window's title bar. macOS centres the close button in it, also when the bar holds
/// a toolbar or the app draws it. Both rectangles are in screen points with y down.
public func titleBarHeight(window: CGRect, closeButton: CGRect?) -> CGFloat {
    let tallestBar: CGFloat = 100
    guard let closeButton else { return 0 }
    let height = 2 * (closeButton.midY - window.minY)
    return height > 0 && height <= tallestBar ? height : 0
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
