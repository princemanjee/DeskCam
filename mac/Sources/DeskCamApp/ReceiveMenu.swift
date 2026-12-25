import AppKit
import DeskCamCore

/// The part of the menu about receiving: the switch, what is going on, and the machines that are allowed.
@MainActor
final class ReceiveMenu: NSObject {
    private let receiver: FeedReceiver
    /// The switch was used, and is now on or off.
    var onToggle: ((Bool) -> Void)?

    init(receiver: FeedReceiver) {
        self.receiver = receiver
    }

    func add(to menu: NSMenu) {
        let status = receiver.current
        let entry = menu.addItem(withTitle: "Receive from my machines", action: #selector(toggle), keyEquivalent: "")
        entry.target = self
        entry.state = status.isOn ? .on : .off
        for line in status.lines {
            let item = menu.addItem(withTitle: line, action: nil, keyEquivalent: "")
            item.isEnabled = false
            item.indentationLevel = 1
        }

        let machines = receiver.allowed.all
        guard !machines.isEmpty else { return }
        let list = NSMenu()
        list.autoenablesItems = false
        for machine in machines {
            let item = list.addItem(withTitle: "Remove \(shownName(machine.name))", action: #selector(forget), keyEquivalent: "")
            item.target = self
            item.representedObject = machine.id
        }
        menu.addItem(withTitle: "Allowed machines", action: nil, keyEquivalent: "").submenu = list
    }

    @objc private func toggle() {
        let isOn = !receiver.current.isOn
        isOn ? receiver.switchOn() : receiver.switchOff()
        onToggle?(isOn)
    }

    @objc private func forget(_ entry: NSMenuItem) {
        if let id = entry.representedObject as? String { receiver.forget(id) }
    }
}
