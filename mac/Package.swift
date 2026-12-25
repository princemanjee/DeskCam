// swift-tools-version:6.0
import PackageDescription

let package = Package(
    name: "DeskCam",
    platforms: [.macOS("15.2")],
    targets: [
        // Frames: geometry, composing and pacing. No windows, no permissions, all tested by `bun run check`.
        .target(name: "DeskCamCore"),
        // Everything that talks to the desktop: picker, capture, menu, preview.
        .target(name: "DeskCamApp", dependencies: ["DeskCamCore"]),
        .executableTarget(name: "DeskCam", dependencies: ["DeskCamApp"]),
        // Captures real test windows; needs screen recording for the terminal that runs it.
        .executableTarget(name: "e2e", dependencies: ["DeskCamApp", "DeskCamCore", "TestReceiver", "TestCameras"], path: "Tests/e2e"),
        // Stands in for the other machine: listens on this Mac only, checks and decodes what is sent.
        .target(name: "TestReceiver", dependencies: ["DeskCamCore"], path: "Tests/TestReceiver"),
        .testTarget(name: "DeskCamCoreTests", dependencies: ["DeskCamCore", "TestReceiver"]),
        // A camera as the source, with made-up cameras and nothing on screen.
        .testTarget(name: "DeskCamAppTests", dependencies: ["DeskCamApp", "DeskCamCore", "TestCameras"]),
        .target(name: "TestCameras", dependencies: ["DeskCamApp", "DeskCamCore"], path: "Tests/TestCameras"),
    ],
    swiftLanguageModes: [.v5]
)
