// "Choose camera" in the real app, with its real menu, preview, encoder and connection. The cameras and macOS's question
// for the permission are made up, and the other machine is a test receiver on this Mac.
import AppKit
import DeskCamApp
import DeskCamCore
import TestCameras
import TestReceiver

/// Opens the menu and gives the list of cameras, when it is filled.
@MainActor func offeredCameras(_ app: AppDelegate) async -> NSMenu? {
    _ = titles(app)
    let list = app.menu.item(withTitle: "Choose camera")?.submenu
    _ = await until { list?.item(withTitle: "Looking for cameras...") == nil }
    return list
}

/// The pictures of a made-up camera are blue, or red, with a green bar.
func isCamera(_ c: [Colour]) -> Bool {
    c.filter { $0.isBlue || $0.cr > 200 }.count > c.count / 2
}

@MainActor func runCamera() async throws {
    let settings = UserDefaults(suiteName: "deskcam-e2e-camera")!
    settings.removePersistentDomain(forName: "deskcam-e2e-camera")
    defer { settings.removePersistentDomain(forName: "deskcam-e2e-camera") }
    let cameras = TestCameras(permission: .notAsked), receiver = try TestReceiver()
    let app = makeApp(settings: settings, port: receiver.port, cameras: cameras)
    app.applicationDidFinishLaunching(Notification(name: NSApplication.didFinishLaunchingNotification))
    let seen = Watcher()
    app.engine.feed.add(seen)
    let folder = CommandLine.arguments.firstIndex(of: "--pictures").map { CommandLine.arguments[$0 + 1] }
    var status: String { titles(app).first ?? "" }

    print("a window, and then a camera that may not be used")
    let w = makeWindow()
    app.use(try await filter(for: w))
    check(await until { isWhole(seen.last) }, "the window is shown")
    guard let preview = window("DeskCam Preview") else { return check(false, "the preview has opened") }
    preview.setFrame(NSRect(x: NSScreen.main!.frame.maxX - 700, y: 460, width: 640, height: 392), display: true)
    var list = await offeredCameras(app)
    check(list?.items.map(\.title) == ["Blue camera", "Red camera"] && cameras.log.isEmpty, "the menu lists the cameras, and asks for nothing")
    check(press(list, "Blue camera"), "chosen in the menu")
    check(await until { cameras.log == ["asked"] }, "macOS is asked now")
    check(isWhole(seen.last), "until the answer, the window goes on")
    cameras.answer(false)
    check(await until { status == CameraMenu.refusal }, "refused: \(status)")
    await pause(0.5)
    check(isWhole(seen.last) && app.engine.camera == nil && cameras.on.isEmpty, "the window stays, and no camera is on")
    if let folder {
        try await save(preview, folder + "/refused.png")
        let large = preview.frame
        preview.setContentSize(NSSize(width: 320, height: 180))
        await pause(0.3)
        try await save(preview, folder + "/refused-small.png")
        preview.setFrame(large, display: true)
    }
    app.use(try await filter(for: w))
    check(status.hasPrefix("Showing"), "a window can be chosen as before: \(status)")

    print("allowed in System Settings")
    cameras.allow()
    check(press(await offeredCameras(app), "Blue camera"), "chosen again")
    check(await until { isCamera(seen.last) }, "the camera is shown")
    check(cameras.log == ["asked", "blue on 1280x720"], "switched on once, and asked no more: \(cameras.log)")
    check(status == "Showing Blue camera", status)
    list = await offeredCameras(app)
    check(list?.item(withTitle: "Blue camera")?.state == .on && list?.item(withTitle: "Red camera")?.state == .off, "it has the check mark")
    let eye = try await Eye(preview)
    var places: Set<Int> = []
    let end = Date().addingTimeInterval(1.5)
    while Date() < end { if let place = try await eye.green() { places.insert(Int(place * 50)) } }
    check(places.count > 8, "on the screen, the preview moves (its bar was seen at \(places.count) heights)")
    if let folder { try await save(preview, folder + "/camera.png") }

    print("nobody looks")
    preview.miniaturize(nil)
    check(await until { cameras.on.isEmpty && !app.engine.isCapturing }, "minimised: the camera is off")
    check(await until { seen.last.allSatisfy(\.isBlack) }, "black")
    preview.deminiaturize(nil)
    check(await until { isCamera(seen.last) }, "restored: on again")
    preview.close()
    check(await until { cameras.on.isEmpty }, "closed: off, though DeskCam does not send")
    let before = cameras.log.count
    check(press(await offeredCameras(app), "Red camera"), "another camera, with the preview closed")
    check(await until { cameras.on == ["red"] && isCamera(seen.last) } && preview.isVisible, "it is on, and the preview is open")
    check(Array(cameras.log.dropFirst(before)) == ["red on 1280x720"], "the camera of before did not come on again")

    print("Send to > test-receiver")
    check(press(await offered(app), "test-receiver"), "chosen in the menu")
    check(await until { isCamera(receiver.lastPicture.map(column) ?? []) }, "the camera arrives")
    let from = receiver.frames.count
    await pause(1)
    check(receiver.frames.count - from > 25, "\(receiver.frames.count - from) frames in a second")
    preview.close()
    await pause(0.3)
    check(cameras.on == ["red"], "the preview is closed: the camera stays on for the other machine")
    receiver.camera(.hd1080, inUse: true)
    check(await until { receiver.frames.last?.size == .hd1080 } && cameras.log.last == "red resized 1920x1080", "the other machine sets the size")
    receiver.camera(.hd1080, inUse: false)
    check(await until { cameras.on.isEmpty }, "not in use there: the camera is off")
    receiver.camera(.hd720, inUse: true)
    check(await until { cameras.on == ["red"] && isCamera(receiver.lastPicture.map(column) ?? []) && receiver.frames.last?.size == .hd720 }, "in use again: on again")

    print("unplugged")
    _ = press(app.menu, "Show preview")
    cameras.newest?.unplug()
    check(await until { status == "The camera was unplugged. Choose another source." }, status)
    check(await until { receiver.lastPicture.map { column($0).allSatisfy(\.isBlack) } ?? false }, "the other machine sees black")
    let count = seen.count
    await pause(0.5)
    check(seen.count > count + 8 && receiver.events.filter { $0 == "connected" }.count == 1 && app.iconDescription == "DeskCam, sending", "frames go on, and so does the connection")
    if let folder { try await save(preview, folder + "/unplugged.png") }
    app.use(try await filter(for: w))
    check(await until { isWhole(seen.last) }, "a window can be chosen as before")
    preview.close()
    receiver.finish()
    app.applicationWillTerminate(Notification(name: NSApplication.willTerminateNotification))
    w.close()
}
