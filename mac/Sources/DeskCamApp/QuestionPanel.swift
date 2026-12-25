import AppKit

/// "Let this machine send its picture to this Mac?" In front of other windows, but without taking the keyboard.
/// Return, Escape and closing it all mean Refuse.
@MainActor
final class QuestionPanel: NSObject, NSWindowDelegate {
    let number: Int
    private let window: NSWindow
    private var answered: ((Bool) -> Void)?

    init(number: Int, machine: String, answered: @escaping (Bool) -> Void) {
        self.number = number
        self.answered = answered
        window = Panel(contentRect: .zero, styleMask: [.titled, .closable], backing: .buffered, defer: true)
        super.init()

        let question = NSTextField(wrappingLabelWithString: "Let \(machine) send its picture to this Mac?")
        question.font = .boldSystemFont(ofSize: NSFont.systemFontSize)
        let more = NSTextField(wrappingLabelWithString: "The DeskCam preview then shows its picture whenever you switch on Receive. "
            + "DeskCam does not ask again for this machine; you can remove it in the DeskCam menu.")
        let allow = button("Allow", #selector(allow))
        let refuse = button("Refuse", #selector(refuse))
        refuse.keyEquivalent = "\r"
        let buttons = NSStackView(views: [allow, refuse])
        let all = NSStackView(views: [question, more, buttons])
        all.orientation = .vertical
        all.alignment = .leading
        all.spacing = 12
        all.edgeInsets = NSEdgeInsets(top: 20, left: 20, bottom: 20, right: 20)
        for text in [question, more] { text.widthAnchor.constraint(equalToConstant: 360).isActive = true }
        buttons.trailingAnchor.constraint(equalTo: all.trailingAnchor, constant: -20).isActive = true

        window.title = "DeskCam"
        window.contentView = all
        window.setContentSize(all.fittingSize)
        window.isReleasedWhenClosed = false
        window.hidesOnDeactivate = false // a panel does by default, and this app is rarely the one in front
        window.level = .floating
        window.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
        window.delegate = self
        window.center()
        window.orderFrontRegardless()
    }

    /// The question is over without an answer.
    func takeBack() {
        answered = nil
        window.close()
    }

    @objc private func allow() { answer(true) }
    @objc private func refuse() { answer(false) }

    private func answer(_ allow: Bool) {
        let call = answered
        takeBack()
        call?(allow)
    }

    func windowWillClose(_ notification: Notification) {
        let call = answered
        answered = nil
        call?(false)
    }

    /// Works with the first click, although another app is in front.
    private final class Button: NSButton {
        override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }
    }

    private final class Panel: NSPanel {
        override func cancelOperation(_ sender: Any?) { close() }
    }

    private func button(_ title: String, _ action: Selector) -> NSButton {
        let button = Button(frame: .zero)
        button.title = title
        button.bezelStyle = .push
        button.target = self
        button.action = action
        return button
    }
}
