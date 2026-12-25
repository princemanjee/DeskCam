import AppKit
import CoreVideo
import Testing
import DeskCamApp
import DeskCamCore
import TestCameras

/// What the newest frame shows at a place where no black bar is, and beside the picture.
private final class Screen: FrameSink {
    enum Sight { case black, blue, red, other }
    private let lock = NSLock()
    private var newest: CVPixelBuffer?
    private var received = 0
    private var stopped = 0
    var count: Int { lock.withLock { received } }
    var stops: Int { lock.withLock { stopped } }
    func receive(_ frame: VideoFrame) { lock.withLock { (newest, received) = (frame.pixelBuffer, received + 1) } }
    func feedDidStop() { lock.withLock { (newest, stopped) = (nil, stopped + 1) } }

    /// The colour that most of a column has, because the green bar can be anywhere.
    func sight(at x: Int) -> Sight {
        guard let picture = lock.withLock({ newest }) else { return .other }
        CVPixelBufferLockBaseAddress(picture, .readOnly)
        defer { CVPixelBufferUnlockBaseAddress(picture, .readOnly) }
        let luma = CVPixelBufferGetBaseAddressOfPlane(picture, 0)!.assumingMemoryBound(to: UInt8.self)
        let chroma = CVPixelBufferGetBaseAddressOfPlane(picture, 1)!.assumingMemoryBound(to: UInt8.self)
        let height = CVPixelBufferGetHeight(picture)
        let sights = stride(from: 0, to: height, by: 8).map { y -> Sight in
            let c = y / 2 * CVPixelBufferGetBytesPerRowOfPlane(picture, 1) + x / 2 * 2
            if chroma[c] > 200 { return .blue }
            if chroma[c + 1] > 200 { return .red }
            return luma[y * CVPixelBufferGetBytesPerRowOfPlane(picture, 0) + x] < 20 ? .black : .other
        }
        return [.black, .blue, .red].first { sight in sights.filter { $0 == sight }.count > sights.count * 3 / 4 } ?? .other
    }
    var middle: Sight { sight(at: 640) }
}

@MainActor private func until(_ done: () -> Bool) async -> Bool {
    for _ in 0..<400 {
        if done() { return true }
        try? await Task.sleep(for: .milliseconds(5))
    }
    return done()
}

private func moment(_ milliseconds: Int = 150) async { try? await Task.sleep(for: .milliseconds(milliseconds)) }

@MainActor @Suite struct ACameraAsTheSource {
    private let cameras = TestCameras()
    private let screen = Screen()
    private let engine: Engine

    init() {
        // Settings of its own. No test here changes one, so nothing is left behind.
        engine = Engine(settings: UserDefaults(suiteName: "deskcam-camera-tests")!, cameras: cameras, patience: 0.4)
        engine.feed.add(screen)
    }

    @Test func itIsShownWholeWithBlackBars() async {
        engine.choose(TestCameras.blue, isWanted: true)
        #expect(await until { screen.middle == .blue })
        #expect(engine.state == .running && engine.sourceName == "Blue camera" && engine.isCapturing)
        // 640x480 is shown at 960x720 from x = 160.
        #expect(screen.sight(at: 150) == .black && screen.sight(at: 1130) == .black)
        #expect(screen.sight(at: 166) == .blue && screen.sight(at: 1112) == .blue)
        #expect(engine.feed.titleBar == 0)
        engine.stop()
    }

    @Test func itIsOnOnlyWhileItIsWanted() async {
        engine.choose(TestCameras.blue, isWanted: false)
        await moment()
        #expect(cameras.log.isEmpty && !engine.isCapturing)
        #expect(engine.state == .running && screen.middle == .black && screen.count > 2)
        engine.isWanted = true
        #expect(await until { screen.middle == .blue })
        engine.isWanted = false
        #expect(await until { screen.middle == .black && cameras.on.isEmpty })
        let count = screen.count
        await moment()
        #expect(screen.count > count, "the frames go on")
        #expect(cameras.log == ["blue on 1280x720", "blue off"])
        engine.stop()
    }

    @Test func theLastPictureStaysUntilTheNextCameraGivesItsFirst() async {
        engine.choose(TestCameras.blue, isWanted: true)
        #expect(await until { screen.middle == .blue })
        cameras.isSilent = true
        engine.choose(TestCameras.red, isWanted: true)
        #expect(await until { cameras.on == ["red"] })
        await moment()
        #expect(screen.middle == .blue)
        cameras.newest?.isSilent = false
        #expect(await until { screen.middle == .red })
        #expect(cameras.log == ["blue on 1280x720", "blue off", "red on 1280x720"], "never two at once")
        engine.stop()
    }

    @Test func unpluggedItIsBlackAndSaysSo() async {
        engine.choose(TestCameras.blue, isWanted: true)
        #expect(await until { screen.middle == .blue })
        cameras.newest?.unplug()
        #expect(await until { engine.state == .lost("The camera was unplugged.") })
        #expect(await until { screen.middle == .black && cameras.on.isEmpty })
        let count = screen.count
        // Neither a late picture nor somebody who looks again brings it back.
        cameras.newest?.deliver()
        engine.isWanted = false
        engine.isWanted = true
        await moment()
        #expect(screen.middle == .black && screen.count > count && cameras.on.isEmpty && screen.stops == 0)
        engine.stop()
    }

    @Test func aCameraThatNeverGivesAPictureHasFailedAndStartTriesAgain() async {
        cameras.isSilent = true
        engine.choose(TestCameras.blue, isWanted: true)
        await moment()
        #expect(engine.state == .running, "not before its time is up")
        #expect(await until { engine.state == .lost("The camera gives no picture.") && cameras.on.isEmpty })
        cameras.isSilent = false
        engine.stop()
        engine.start()
        #expect(await until { engine.state == .running && screen.middle == .blue })
        engine.stop()
    }

    @Test func aCameraThatStopsGivingPicturesHasFailed() async {
        engine.choose(TestCameras.blue, isWanted: true)
        #expect(await until { screen.middle == .blue })
        await moment(600)
        #expect(engine.state == .running, "pictures keep it alive for longer than its patience")
        cameras.newest?.isSilent = true
        #expect(await until { engine.state == .lost("The camera gives no picture.") && screen.middle == .black })
        engine.stop()
    }

    @Test func thePickerDoesNotPauseIt() async {
        engine.choose(TestCameras.blue, isWanted: true)
        #expect(await until { screen.middle == .blue })
        await engine.pause()
        #expect(cameras.on == ["blue"])
        engine.resume()
        await moment()
        #expect(cameras.log == ["blue on 1280x720"])
        engine.stop()
    }

    @Test func itIsToldAboutANewSizeOnly() async {
        engine.choose(TestCameras.blue, isWanted: true)
        #expect(await until { screen.middle == .blue })
        engine.sentSize = .hd1080
        engine.sentSize = .hd1080
        engine.sentSize = nil
        #expect(cameras.log == ["blue on 1280x720", "blue resized 1920x1080", "blue resized 1280x720"])
        engine.stop()
    }

    @Test func fastStartsAndStopsEndWithTheCameraOff() async {
        engine.choose(TestCameras.blue, isWanted: true)
        for _ in 0..<5 {
            engine.stop()
            engine.start()
        }
        engine.stop()
        await moment()
        #expect(engine.state == .stopped && cameras.on.isEmpty && !engine.isCapturing)
        engine.start()
        #expect(await until { screen.middle == .blue && cameras.on == ["blue"] })
        engine.stop()
    }
}

@MainActor @Suite struct ChooseCameraInTheMenu {
    /// What the menu told the app.
    private final class Told {
        var chosen: [String] = []
        var refusals = 0
        var menu: CameraMenu? // an entry does not keep its target
    }

    private func make(_ cameras: TestCameras) -> (CameraMenu, Told) {
        let menu = CameraMenu(cameras: cameras), told = Told()
        menu.onChoose = { told.chosen.append($0.id) }
        menu.onRefused = { told.refusals += 1 }
        told.menu = menu
        return (menu, told)
    }

    private func open(_ menu: CameraMenu, current: Camera? = nil) async -> NSMenu {
        let whole = NSMenu()
        menu.add(to: whole, current: current)
        let list = whole.item(withTitle: "Choose camera")!.submenu!
        #expect(await until { list.item(withTitle: "Looking for cameras...") == nil })
        return list
    }

    /// Without NSApplication, which a menu needs to do this by itself.
    private func press(_ list: NSMenu, _ title: String) {
        let entry = list.item(withTitle: title)!
        _ = (entry.target as? NSObject)?.perform(entry.action, with: entry)
    }

    @Test func itListsTheCamerasButNotOurOwn() async {
        let ours = ["DeskCam", "DeskCam test copy (2)"].map { Camera(id: $0, name: $0) }
        let cameras = TestCameras(ours + [TestCameras.blue, TestCameras.red], permission: .notAsked)
        let list = await open(make(cameras).0, current: TestCameras.red)
        #expect(list.items.map(\.title) == ["Blue camera", "Red camera"])
        #expect(list.items.map(\.state) == [.off, .on])
        #expect(cameras.log.isEmpty, "opening the menu asks for nothing")
    }

    @Test func itSaysWhenThereIsNone() async {
        let list = await open(make(TestCameras([])).0)
        #expect(list.items.map(\.title) == ["No camera found"] && !list.items[0].isEnabled)
    }

    @Test func theFirstChoiceAsksAndWaitsForTheAnswer() async {
        let cameras = TestCameras(permission: .notAsked)
        let (menu, told) = make(cameras)
        let list = await open(menu)
        press(list, "Blue camera")
        #expect(await until { cameras.log == ["asked"] })
        #expect(told.chosen.isEmpty && told.refusals == 0)
        cameras.answer(true)
        #expect(await until { told.chosen == ["blue"] })
        press(list, "Red camera")
        #expect(told.chosen == ["blue", "red"] && cameras.log == ["asked"], "it asks once")
    }

    @Test func refusedItSaysSoAndNeverAsksAgain() async {
        let cameras = TestCameras(permission: .notAsked)
        let (menu, told) = make(cameras)
        let list = await open(menu)
        press(list, "Blue camera")
        #expect(await until { cameras.log == ["asked"] })
        cameras.answer(false)
        #expect(await until { told.refusals == 1 })
        press(list, "Blue camera")
        #expect(told.refusals == 2 && told.chosen.isEmpty && cameras.log == ["asked"])
        cameras.allow() // in System Settings
        press(list, "Blue camera")
        #expect(told.chosen == ["blue"])
    }

    @Test func anAnswerAfterAnotherChoiceChangesNothing() async {
        let cameras = TestCameras(permission: .notAsked)
        let (menu, told) = make(cameras)
        press(await open(menu), "Blue camera")
        #expect(await until { cameras.log == ["asked"] })
        menu.forget()
        cameras.answer(true)
        await moment()
        #expect(told.chosen.isEmpty && told.refusals == 0)
    }
}
