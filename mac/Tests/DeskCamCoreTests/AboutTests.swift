import DeskCamCore
import Foundation
import Testing

@Test func aboutSaysWhatTheDocumentSays() throws {
    let root = (1...4).reduce(URL(fileURLWithPath: #filePath)) { url, _ in url.deletingLastPathComponent() }
    let lines = try String(contentsOf: root.appendingPathComponent("docs/about.md"), encoding: .utf8).components(separatedBy: "\n")
    #expect(lines.contains(About.text))
    #expect(lines.contains("<\(About.page.absoluteString)>"))
}
