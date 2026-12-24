import Foundation
import Testing
@testable import DeskCamCore

/// The files that both apps are tested against; docs/protocol.md says what they mean.
enum Samples {
    static let folder = URL(filePath: #filePath).deletingLastPathComponent()
        .appending(path: "../../../tests/protocol/samples").standardizedFileURL

    static func files(_ group: String, _ ending: String) -> [String] {
        ["good", "bad"].flatMap { quality in
            let here = folder.appending(path: "\(group)/\(quality)")
            let names = (try? FileManager.default.contentsOfDirectory(atPath: here.path)) ?? []
            return names.filter { $0.hasSuffix(ending) }.sorted().map { "\(group)/\(quality)/\($0)" }
        }
    }

    static func data(_ file: String) throws -> Data { try Data(contentsOf: folder.appending(path: file)) }
    static func answer(_ file: String) throws -> String {
        try String(contentsOf: folder.appending(path: file).deletingPathExtension().appendingPathExtension("txt"), encoding: .utf8)
    }
}

/// What a reader understood, in the words of the samples.
func words(_ side: FeedReader.Side, _ data: Data, step: Int) -> String {
    var reader = FeedReader(side: side)
    var lines: [String] = []
    /// False when nothing more is to be read.
    func take() -> Bool {
        do {
            while let message = try reader.next() {
                switch message {
                case .hello: lines.append("hello version=1")
                case .wait: lines.append("wait")
                case .welcome: lines.append("welcome version=1")
                case .camera(let size, let inUse): lines.append("camera size=\(size.width)x\(size.height) in-use=\(inUse ? 1 : 0)")
                case .frame(let f): lines.append("frame time=\(f.time) size=\(f.size.width)x\(f.size.height) key=\(f.isKey ? 1 : 0) data=\(f.picture.count)")
                case .key: lines.append("key")
                case .ping: lines.append("ping")
                case .close(let reason, let version):
                    lines.append("close reason=\(reason) version=\(version)")
                    return false
                }
            }
            return true
        } catch {
            lines.append("error \((error as! FeedReader.Refused).rawValue)")
            return false
        }
    }
    var at = 0
    while at < data.count {
        let end = min(at + step, data.count)
        reader.add(data[at..<end])
        at = end
        if !take() { return lines.joined(separator: "\n") + "\n" }
    }
    lines.append(reader.isInsideMessage ? "error cut-short" : "end")
    return lines.joined(separator: "\n") + "\n"
}

@Suite struct ProtocolSampleTests {
    @Test func theSamplesAreThere() {
        #expect(Samples.files("to-sender", ".bin").count >= 20)
        #expect(Samples.files("to-receiver", ".bin").count >= 40)
        #expect(Samples.files("identity", ".json").count >= 13)
    }

    // In one piece, and in the small pieces a network may deliver.
    @Test(arguments: Samples.files("to-sender", ".bin"), [1_000_000, 1])
    func senderReads(_ file: String, step: Int) throws {
        #expect(try words(.sender, Samples.data(file), step: step) == Samples.answer(file))
    }

    @Test(arguments: Samples.files("to-receiver", ".bin"), [1_000_000, 7])
    func receiverReads(_ file: String, step: Int) throws {
        #expect(try words(.receiver, Samples.data(file), step: step) == Samples.answer(file))
    }

    @Test func aHugeLengthIsRefusedBeforeItsBodyArrives() {
        var reader = FeedReader(side: .sender)
        reader.add(Data([3, 0, 0, 0, 0xff, 0xff, 0xff, 0xff]))
        #expect(throws: FeedReader.Refused.length) { try reader.next() }
    }

    /// The samples were made without this code, so writing their messages again must give their bytes.
    @Test(arguments: ["to-receiver/good/720p.bin", "to-receiver/good/second-key-frame.bin",
                      "to-sender/good/camera-changes.bin", "to-sender/good/new-machine-declined.bin"])
    func writes(_ file: String) throws {
        let data = try Samples.data(file)
        var reader = FeedReader(side: file.hasPrefix("to-sender") ? .sender : .receiver)
        reader.add(data)
        var again = Data()
        while let message = try reader.next() { again.append(message.bytes) }
        #expect(again == data)
    }
}
