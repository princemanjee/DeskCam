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

// Rectangles as macOS 27.2.1 reported them while the window was captured.
@Suite struct TitleBarHeight {
    let own = CGRect(x: 1300, y: 658, width: 500, height: 332)

    @Test func plainTitleBar() { // TextEdit
        #expect(titleBarHeight(window: CGRect(x: 213, y: 77, width: 1313, height: 797),
                               others: [CGRect(x: 219, y: 83, width: 66, height: 20)]) == 32)
    }

    @Test func toolbarInTheTitleBar() { // Safari
        #expect(titleBarHeight(window: CGRect(x: 398, y: 112, width: 1281, height: 850),
                               others: [CGRect(x: 414, y: 128, width: 66, height: 20)]) == 52)
    }

    @Test func aFullScreenWindowHasItsTitleBarOutsideItself() {
        #expect(titleBarHeight(window: CGRect(x: 0, y: 30, width: 1920, height: 1050),
                               others: [CGRect(x: 6, y: 4, width: 66, height: 20), CGRect(x: 0, y: 30, width: 1920, height: 32)]) == 0)
    }

    @Test func inFullScreenThePointerAtTheTopBringsTheTitleBarIntoTheWindow() {
        // macOS draws it over the content, also in the picture, so it is left out as in any window.
        #expect(titleBarHeight(window: CGRect(x: 0, y: 30, width: 1920, height: 1050),
                               others: [CGRect(x: 12, y: 34, width: 66, height: 20), CGRect(x: 0, y: 30, width: 1920, height: 44)]) == 28)
    }

    @Test func withoutTheSharingButtonNothingIsKnown() {
        #expect(titleBarHeight(window: own, others: []) == nil)
        #expect(titleBarHeight(window: own, others: [CGRect(x: 0, y: 0, width: 0, height: 0)]) == nil) // just made, not placed yet
    }

    @Test func otherWindowsOfTheAppAreNotTakenForIt() {
        #expect(titleBarHeight(window: own, others: [
            CGRect(x: 1306, y: 900, width: 66, height: 20), // the button of a window lower down
            CGRect(x: 1700, y: 664, width: 66, height: 20), // of one to the right
            CGRect(x: 1300, y: 658, width: 200, height: 332), // a panel
            CGRect(x: 1306, y: 664, width: 60, height: 18), // shrinking, while the window closes
        ]) == nil)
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
