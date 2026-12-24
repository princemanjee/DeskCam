import CoreGraphics
import Testing
import DeskCamCore

@Suite struct Fitting {
    @Test func aWideWindowGetsBarsAboveAndBelow() {
        #expect(fit(CGSize(width: 1000, height: 300), into: .hd720) == CGRect(x: 0, y: 168, width: 1280, height: 384))
    }

    @Test func aTallWindowGetsBarsLeftAndRight() {
        #expect(fit(CGSize(width: 800, height: 600), into: .hd720) == CGRect(x: 160, y: 0, width: 960, height: 720))
    }

    @Test func aMonitorOfTheSameShapeFillsTheFrame() {
        #expect(fit(CGSize(width: 3840, height: 2160), into: .hd1080) == CGRect(x: 0, y: 0, width: 1920, height: 1080))
    }

    @Test func edgesFallOnEvenPixelsSoColourDoesNotBleedIntoTheBars() {
        let r = fit(CGSize(width: 777, height: 555), into: .hd720)
        for edge in [r.minX, r.minY, r.maxX, r.maxY] { #expect(edge.truncatingRemainder(dividingBy: 2) == 0) }
    }

    @Test func nothingToShowGivesAnEmptyPlace() {
        #expect(fit(.zero, into: .hd720).isEmpty)
    }
}

// Window and close-button rectangles as macOS 27.2.1 reported them.
@Suite struct TitleBarHeight {
    @Test func plainTitleBar() { // TextEdit
        #expect(titleBarHeight(window: CGRect(x: 213, y: 77, width: 1313, height: 797),
                               closeButton: CGRect(x: 221, y: 85, width: 16, height: 16)) == 32)
    }

    @Test func toolbarInTheTitleBar() { // Safari
        #expect(titleBarHeight(window: CGRect(x: 398, y: 112, width: 1281, height: 850),
                               closeButton: CGRect(x: 416, y: 130, width: 16, height: 16)) == 52)
    }

    @Test func aBarTheAppDrawsItself() { // Claude
        #expect(titleBarHeight(window: CGRect(x: 229, y: 186, width: 1602, height: 789),
                               closeButton: CGRect(x: 245, y: 200, width: 16, height: 16)) == 44)
    }

    @Test func aWindowWithoutACloseButtonHasNoTitleBar() {
        #expect(titleBarHeight(window: CGRect(x: 0, y: 0, width: 400, height: 300), closeButton: nil) == 0)
    }

    @Test func aButtonThatIsNotAtTheTopIsNotBelieved() {
        #expect(titleBarHeight(window: CGRect(x: 0, y: 0, width: 400, height: 300),
                               closeButton: CGRect(x: 10, y: 200, width: 16, height: 16)) == 0)
        #expect(titleBarHeight(window: CGRect(x: 0, y: 500, width: 400, height: 300),
                               closeButton: CGRect(x: 10, y: 0, width: 16, height: 16)) == 0)
    }
}

// Frame details as ScreenCaptureKit sends them: points inside the captured surface.
@Suite struct VisiblePart {
    @Test func theTitleBarIsLeftOut() {
        #expect(visiblePart(content: CGRect(x: 0, y: 0, width: 400, height: 332), pixelsPerPoint: 1, contentScale: 1, titleBar: 32)
            == CGRect(x: 0, y: 32, width: 400, height: 300))
    }

    @Test func onARetinaMonitorPointsBecomePixels() {
        #expect(visiblePart(content: CGRect(x: 0, y: 0, width: 400, height: 332), pixelsPerPoint: 2, contentScale: 1, titleBar: 32)
            == CGRect(x: 0, y: 64, width: 800, height: 600))
    }

    @Test func aWindowThatOutgrewTheSurfaceIsShrunkAndSoIsItsTitleBar() {
        // A 700x332 window in a 400x332 surface, as measured. 32 * 0.5714 = 18.3, so the bar ends inside row 18.
        let r = visiblePart(content: CGRect(x: 0, y: 0, width: 400.00001788139343, height: 189.71429419517517),
                            pixelsPerPoint: 1, contentScale: 0.5714285969734192, titleBar: 32)
        #expect(r == CGRect(x: 0, y: 19, width: 400, height: 170))
    }

    @Test func aTitleBarTallerThanTheWindowLeavesNothing() {
        #expect(visiblePart(content: CGRect(x: 0, y: 0, width: 200, height: 20), pixelsPerPoint: 1, contentScale: 1, titleBar: 32).isEmpty)
    }
}
