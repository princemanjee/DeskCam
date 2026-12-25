import Testing
import DeskCamCore

private func format(_ width: Int, _ height: Int, _ rates: ClosedRange<Double>..., compressed: Bool = false) -> CameraFormat {
    CameraFormat(size: FrameSize(width: width, height: height), rates: rates, isCompressed: compressed)
}

/// The rules of docs/spec.md, "A camera as the source", in their order.
@Suite struct ChoosingAFormat {
    @Test func thirtyASecondGoesBeforeSize() {
        let formats = [format(1920, 1080, 1...15), format(640, 480, 1...30)]
        #expect(bestFormat(of: formats, for: .hd1080) == CameraFormatChoice(format: 1, range: 0, rate: 30))
    }

    @Test func aCameraOf2997CountsAsThirty() {
        let formats = [format(640, 480, 30...30), format(1280, 720, 29.97...29.97)]
        #expect(bestFormat(of: formats, for: .hd720) == CameraFormatChoice(format: 1, range: 0, rate: 29.97))
    }

    @Test func withoutThirtyTheFastestWins() {
        let formats = [format(1920, 1080, 5...10), format(640, 480, 5...20), format(1280, 720, 5...15)]
        #expect(bestFormat(of: formats, for: .hd720) == CameraFormatChoice(format: 1, range: 0, rate: 20))
    }

    @Test func largeEnoughGoesBeforeShape() {
        let formats = [format(1024, 576, 30...30), format(1600, 1200, 30...30)]
        #expect(bestFormat(of: formats, for: .hd720)?.format == 1)
    }

    @Test func bothSidesMustBeLargeEnough() {
        let formats = [format(1920, 640, 30...30), format(1280, 720, 30...30)]
        #expect(bestFormat(of: formats, for: .hd720)?.format == 1)
    }

    @Test func wideGoesBeforeOtherShapes() {
        let formats = [format(1280, 960, 30...30), format(1920, 1080, 30...30)]
        #expect(bestFormat(of: formats, for: .hd720)?.format == 1)
    }

    @Test func theSmallestThatIsLargeEnoughAndElseTheLargest() {
        let formats = [format(640, 360, 30...30), format(3840, 2160, 30...30), format(1920, 1080, 30...30), format(1280, 720, 30...30)]
        #expect(bestFormat(of: formats, for: .hd720)?.format == 3)
        #expect(bestFormat(of: formats, for: .hd1080)?.format == 2)
        #expect(bestFormat(of: [formats[0], formats[3]], for: .hd1080)?.format == 1)
    }

    @Test func theRateNearestToThirtyAndNeverASlowOneForIt() {
        let formats = [format(1280, 720, 60...60), format(1280, 720, 15...15, 50...50)]
        #expect(bestFormat(of: formats, for: .hd720) == CameraFormatChoice(format: 1, range: 1, rate: 50))
        #expect(bestFormat(of: [format(1280, 720, 1...60)], for: .hd720)?.rate == 30)
    }

    @Test func uncompressedOnlyWhenAllElseIsEqual() {
        let formats = [format(1280, 720, 30...30, compressed: true), format(1280, 720, 30...30), format(1280, 720, 60...60)]
        #expect(bestFormat(of: formats, for: .hd720)?.format == 1)
        #expect(bestFormat(of: [formats[0], formats[2]], for: .hd720)?.format == 0)
    }

    @Test func aCameraWithoutFormatsGivesNone() {
        #expect(bestFormat(of: [], for: .hd720) == nil)
        #expect(bestFormat(of: [format(1280, 720)], for: .hd720) == nil)
    }
}

@Test(arguments: [
    ("DeskCam", true), ("DeskCam test copy", true), ("DeskCam (Windows Virtual Camera)", true), ("DeskCam test copy (2)", true),
    ("DeskCamera", false), ("DeskCam Pro", false), ("My DeskCam", false), ("Built-in camera", false), ("", false),
])
func ourOwnCameraIsKnownByItsName(name: String, isOurs: Bool) {
    #expect(isOwnCamera(name) == isOurs)
}
