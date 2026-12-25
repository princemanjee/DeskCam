import AppKit
import DeskCamCore

/// "Choose camera" in the menu, and the question for the permission. macOS is asked when a camera is chosen, never before.
@MainActor
public final class CameraMenu: NSObject {
    public static let refusal = "DeskCam may not use the camera. Allow it in System Settings > Privacy & Security > Camera, then choose it again."

    /// A camera was chosen, and DeskCam may use it.
    public var onChoose: ((Camera) -> Void)?
    /// A camera was chosen, but DeskCam may not use it.
    public var onRefused: (() -> Void)?

    private let cameras: Cameras
    private var opening = 0
    private var choosing = 0

    public init(cameras: Cameras) {
        self.cameras = cameras
    }

    /// - current: the camera that is the source
    public func add(to menu: NSMenu, current: Camera?) {
        let list = NSMenu()
        list.autoenablesItems = false
        list.addItem(withTitle: "Looking for cameras...", action: nil, keyEquivalent: "").isEnabled = false
        menu.addItem(withTitle: "Choose camera", action: nil, keyEquivalent: "").submenu = list
        opening += 1
        let now = opening
        Task {
            let found = await cameras.list().filter { !isOwnCamera($0.name) }
            if now == opening { fill(list, found, current) }
        }
    }

    /// Another source was chosen: an answer that comes now is too late to show the camera.
    public func forget() { choosing += 1 }

    private func fill(_ list: NSMenu, _ found: [Camera], _ current: Camera?) {
        list.removeAllItems()
        if found.isEmpty { list.addItem(withTitle: "No camera found", action: nil, keyEquivalent: "").isEnabled = false }
        for camera in found {
            let entry = list.addItem(withTitle: camera.name, action: #selector(choose), keyEquivalent: "")
            entry.target = self
            entry.representedObject = camera
            entry.state = camera.id == current?.id ? .on : .off
        }
    }

    @objc private func choose(_ entry: NSMenuItem) {
        guard let camera = entry.representedObject as? Camera else { return }
        choosing += 1
        let now = choosing
        switch cameras.permission {
        case .allowed: onChoose?(camera)
        case .refused: onRefused?()
        case .notAsked:
            Task {
                let isAllowed = await cameras.ask()
                guard now == choosing else { return }
                isAllowed ? onChoose?(camera) : onRefused?()
            }
        }
    }
}
