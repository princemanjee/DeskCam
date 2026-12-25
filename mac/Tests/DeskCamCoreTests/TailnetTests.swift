import Foundation
import Testing
@testable import DeskCamCore

@Suite struct TailnetTests {
    @Test(arguments: Samples.files("identity", ".json"))
    func identity(_ file: String) async throws {
        // The two answers, taken out of the sample as text, so that no other JSON reader touches the numbers.
        let sample = try JSONDecoder().decode(JSON.self, from: Samples.data(file))
        let status = try JSONEncoder().encode(sample["status"])
        let whois = sample["whois"] == .null ? nil : try JSONEncoder().encode(sample["whois"])
        let remote = try #require(sample["remote"].text)
        let tailnet = Tailscale { arguments in
            switch arguments {
            case ["status", "--json"]: status
            case ["whois", "--json", "--proto", "tcp", remote]: whois
            default: nil
            }
        }
        let said = switch await tailnet.identify(remote) {
        case .allow(let id, let name): "allow id=\(id) name=\(name)\n"
        case .refuse(let why): "refuse \(why.rawValue)\n"
        }
        #expect(try said == Samples.answer(file))
    }

    static let status = """
    { "BackendState": "Running",
      "Self": { "ID": "nSELF", "UserID": 9007199254740993, "OS": "macOS" },
      "Peer": {
        "a": { "ID": "nPC", "UserID": 9007199254740993, "OS": "windows", "HostName": "DESKTOP-1", "DNSName": "example-pc.tail.ts.net.",
               "TailscaleIPs": ["fd7a:115c:a1e0::2", "100.64.0.2"], "Online": true, "CurAddr": "", "Relay": "fra" },
        "b": { "ID": "nMAC", "UserID": 9007199254740993, "OS": "macOS", "HostName": "example-mac", "DNSName": "",
               "TailscaleIPs": ["100.64.0.3"], "Online": false, "CurAddr": "192.0.2.1:41641", "Relay": "fra" },
        "c": { "ID": "nOTHER", "UserID": 9007199254740992, "OS": "windows", "HostName": "not-mine", "TailscaleIPs": ["100.64.0.4"], "Online": true },
        "d": { "ID": "nTAG", "UserID": 9007199254740993, "OS": "windows", "HostName": "tagged", "Tags": ["tag:server"], "TailscaleIPs": ["100.64.0.5"], "Online": true },
        "e": { "ID": "nSHARE", "UserID": 9007199254740993, "OS": "windows", "HostName": "shared", "ShareeNode": true, "TailscaleIPs": ["100.64.0.6"], "Online": true },
        "f": { "ID": "nPHONE", "UserID": 9007199254740993, "OS": "iOS", "HostName": "phone", "TailscaleIPs": ["100.64.0.7"], "Online": true },
        "g": { "ID": "nLAN", "UserID": 9007199254740993, "OS": "windows", "HostName": "odd-address", "TailscaleIPs": ["192.168.1.5"], "Online": true },
        "h": { "ID": "nNOUSER", "OS": "windows", "HostName": "no-user", "TailscaleIPs": ["100.64.0.8"], "Online": true },
        "i": { "ID": "nLINUX", "UserID": 9007199254740993, "OS": "linux", "HostName": "example-linux", "DNSName": "example-linux.tail.ts.net.",
               "TailscaleIPs": ["100.64.0.9"], "Online": true, "CurAddr": "192.0.2.3:41641" },
        "j": { "ID": "nOTHERLINUX", "UserID": 9007199254740992, "OS": "linux", "HostName": "not-my-linux", "TailscaleIPs": ["100.64.0.10"], "Online": true },
        "k": "nonsense"
      } }
    """

    static func answering(_ text: String?) -> Tailscale { Tailscale { _ in text.map { Data($0.utf8) } } }

    @Test func onlyTheOwnersOwnComputersAreOffered() async throws {
        let machines = try await Self.answering(Self.status).machines().get()
        #expect(machines == [
            Machine(id: "nLINUX", name: "example-linux", address: "100.64.0.9", isOnline: true, isRelayed: false),
            Machine(id: "nMAC", name: "example-mac", address: "100.64.0.3", isOnline: false, isRelayed: false),
            Machine(id: "nPC", name: "example-pc", address: "100.64.0.2", isOnline: true, isRelayed: true),
        ])
    }

    @Test func nothingIsOfferedWithoutAUser() async {
        #expect(await Self.answering(nil).machines() == .failure(.tailscaleOff))
        #expect(await Self.answering("not JSON").machines() == .failure(.tailscaleOff))
        #expect(await Self.answering(Self.status.replacingOccurrences(of: "Running", with: "Stopped")).machines() == .failure(.tailscaleOff))
        let tagged = Self.status.replacingOccurrences(of: "\"ID\": \"nSELF\"", with: "\"ID\": \"nSELF\", \"Tags\": [\"tag:x\"]")
        #expect(await Self.answering(tagged).machines() == .failure(.selfTagged))
    }

    @Test func onlyAddressesOfTailscaleCount() {
        for good in ["100.64.0.0", "100.127.255.255", "100.100.1.2"] { #expect(Tailscale.isAddress(good), "\(good)") }
        for bad in ["100.63.255.255", "100.128.0.0", "192.168.1.1", "127.0.0.1", "0.0.0.0", "100.64.0", "100.64.0.1.2", "100.64.0.256", "fd7a::1", ""] {
            #expect(!Tailscale.isAddress(bad), "\(bad)")
        }
    }

    @Test func aCommandIsStoppedWhenItTakesTooLong() async {
        let start = ContinuousClock.now
        #expect(await Tailscale.run("/bin/sleep", ["20"], limit: 0.3) == nil)
        #expect(ContinuousClock.now - start < .seconds(3))
        #expect(await Tailscale.run("/bin/echo", ["hi"], limit: 5) == Data("hi\n".utf8))
        #expect(await Tailscale.run("/usr/bin/false", [], limit: 5) == nil)
        #expect(await Tailscale.run("/no/such/command", [], limit: 5) == nil)
        // More than a pipe holds.
        #expect(await Tailscale.run("/usr/bin/head", ["-c", "300000", "/dev/zero"], limit: 5)?.count == 300_000)
    }
}
