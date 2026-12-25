import AppKit
import DeskCamCore

/// The About panel of macOS: one window however often it is asked for, light or dark as the system is.
/// It is not modal, so the picture goes on. The version is the one in Info.plist, where the build puts that of
/// package.json.
@MainActor
enum AboutPanel {
    static func show() {
        NSApp.activate(ignoringOtherApps: true) // a menu bar app is never in front by itself
        NSApp.orderFrontStandardAboutPanel(options: [
            .applicationName: "DeskCam",
            .version: "", // or macOS puts the number of the build in brackets behind the version
            .credits: credits,
        ])
    }

    private static var credits: NSAttributedString {
        let middle = NSMutableParagraphStyle()
        middle.alignment = .center
        middle.paragraphSpacing = 8
        let look: [NSAttributedString.Key: Any] = [
            .font: NSFont.systemFont(ofSize: NSFont.systemFontSize),
            .foregroundColor: NSColor.labelColor, // or the text stays black in dark mode
            .paragraphStyle: middle,
        ]
        let all = NSMutableAttributedString(string: About.text + "\n", attributes: look)
        all.append(NSAttributedString(string: "Open the DeskCam page", attributes: look.merging([
            .link: About.page,
            .toolTip: About.page.absoluteString,
        ]) { $1 }))
        return all
    }
}
