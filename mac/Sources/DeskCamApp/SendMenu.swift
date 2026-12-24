import AppKit
import DeskCamCore

/// The part of the menu about sending: "Send to" with the owner's machines, or what is being sent where and
/// "Stop sending". Tailscale is asked when the menu opens; the answer is filled in while it is open.
@MainActor
final class SendMenu: NSObject {
    private let tailscale: Tailscale
    private let sender: FeedSender
    private var opening = 0

    init(tailscale: Tailscale, sender: FeedSender) {
        self.tailscale = tailscale
        self.sender = sender
    }

    func add(to menu: NSMenu) {
        let status = sender.current
        opening += 1
        let now = opening
        if status.isOn {
            let line = menu.addItem(withTitle: Self.words(status), action: nil, keyEquivalent: "")
            line.isEnabled = false
            menu.addItem(withTitle: "Stop sending", action: #selector(stop), keyEquivalent: "").target = self
            guard status.state == .connected else { return }
            Task {
                guard case .success(let machines) = await tailscale.machines(), now == opening,
                      let machine = machines.first(where: { $0.id == status.machine?.id }) else { return }
                line.title = Self.words(status) + (machine.isRelayed ? " - relayed, slower" : " - direct")
            }
            return
        }

        if let line = Self.whyItEnded(status) { menu.addItem(withTitle: line, action: nil, keyEquivalent: "").isEnabled = false }
        let list = NSMenu()
        list.autoenablesItems = false
        list.addItem(withTitle: "Looking for your machines...", action: nil, keyEquivalent: "").isEnabled = false
        menu.addItem(withTitle: "Send to", action: nil, keyEquivalent: "").submenu = list
        Task {
            let machines = await tailscale.machines()
            if now == opening { fill(list, machines) }
        }
    }

    private func fill(_ list: NSMenu, _ machines: Result<[Machine], Stranger>) {
        list.removeAllItems()
        func say(_ text: String) { list.addItem(withTitle: text, action: nil, keyEquivalent: "").isEnabled = false }
        switch machines {
        case .failure(.selfTagged): say("This Mac belongs to no user in Tailscale")
        case .failure: say("Tailscale is not running")
        case .success(let found):
            if found.isEmpty { say("No other computer of yours in Tailscale") }
            for machine in found {
                guard machine.isOnline else {
                    say("\(machine.name) (offline)")
                    continue
                }
                let entry = list.addItem(withTitle: machine.name, action: #selector(send), keyEquivalent: "")
                entry.target = self
                entry.representedObject = machine
            }
        }
    }

    @objc private func send(_ entry: NSMenuItem) {
        if let machine = entry.representedObject as? Machine { sender.send(to: machine) }
    }

    @objc private func stop() { sender.stop() }

    /// One line about sending while it is on.
    static func words(_ status: FeedSender.Status) -> String {
        let name = status.machine?.name ?? ""
        return switch status.state {
        case .off: "Not sending"
        case .connecting: "Connecting to \(name)..."
        case .waiting: "Waiting until \(name) allows this Mac"
        case .connected: status.wanted == nil ? "Connected to \(name), its camera is not in use" : "Sending to \(name)"
        case .retrying(let why): "Sending to \(name): \(why) Trying again..."
        }
    }

    static func whyItEnded(_ status: FeedSender.Status) -> String? {
        if case .off(let why?) = status.state { "Not sending: \(why)" } else { nil }
    }

    /// The Mac app, wherever the owner put it, or the command that Homebrew installs. Never through PATH.
    nonisolated static func findTailscale() -> String? {
        let apps = ["io.tailscale.ipn.macsys", "io.tailscale.ipn.macos"].compactMap {
            NSWorkspace.shared.urlForApplication(withBundleIdentifier: $0)?.path
        }
        let paths = (["/Applications/Tailscale.app"] + apps).map { $0 + "/Contents/MacOS/Tailscale" }
            + ["/opt/homebrew/bin/tailscale", "/usr/local/bin/tailscale"]
        return paths.first { FileManager.default.isExecutableFile(atPath: $0) }
    }
}
