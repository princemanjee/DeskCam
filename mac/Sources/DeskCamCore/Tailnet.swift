import Foundation

/// One of the owner's own computers.
public struct Machine: Equatable, Sendable {
    /// Tailscale's StableID.
    public let id: String
    /// Only for showing.
    public let name: String
    public let address: String
    public let isOnline: Bool
    /// Traffic goes through a relay, which is slower. Only says something while connected.
    public let isRelayed: Bool

    public init(id: String, name: String, address: String, isOnline: Bool, isRelayed: Bool) {
        self.id = id
        self.name = name
        self.address = address
        self.isOnline = isOnline
        self.isRelayed = isRelayed
    }
}

/// The names of docs/protocol.md, section 3.
public enum Stranger: String, Error, Sendable {
    case tailscaleOff = "tailscale-off"
    case selfTagged = "self-tagged"
    case unknown
    case thisMachine = "this-machine"
    case tagged, shared
    case otherUser = "other-user"
}

public enum Identity: Equatable, Sendable {
    case allow(id: String, name: String)
    case refuse(Stranger)
}

/// Who is at the other end of a connection, and how the traffic gets there.
public struct Visitor: Sendable {
    public let identity: Identity
    /// The owner's own number in Tailscale; an approval counts only for the same one. 0 when refused.
    public let user: Int64
    /// Nil when Tailscale does not say.
    public let isRelayed: Bool?
}

/// Asks Tailscale's own command which machines are the owner's, and who is at the other end of a connection.
/// Whatever is missing or not understood is a refusal.
public struct Tailscale: Sendable {
    /// Runs the command with these arguments; nil when it failed.
    private let ask: @Sendable ([String]) async -> Data?

    public init(ask: @escaping @Sendable ([String]) async -> Data?) {
        self.ask = ask
    }

    /// The command that `find` gives, looked up each time, because Tailscale may be installed later.
    public init(find: @escaping @Sendable () -> String?) {
        self.init(ask: { arguments in
            guard let path = find() else { return nil }
            return await Self.run(path, arguments, limit: 5)
        })
    }

    /// `address:port` is the other end, as the socket gives it.
    public func identify(_ remote: String) async -> Identity { await visitor(remote).identity }

    public func visitor(_ remote: String) async -> Visitor {
        let status = await answer("status", "--json")
        let identity = await identity(remote, status)
        guard case .allow(let id, _) = identity else { return Visitor(identity: identity, user: 0, isRelayed: nil) }
        let peer = status["Peer"].values.first { $0["ID"].text == id }
        return Visitor(identity: identity, user: status["Self"]["UserID"].id ?? 0, isRelayed: peer.flatMap(Self.isRelayed))
    }

    /// The address of this Mac in Tailscale, the only one to listen on.
    public func ownAddress() async -> Result<String, Stranger> {
        let status = await answer("status", "--json")
        return owner(status).flatMap { _ in
            let address = status["Self"]["TailscaleIPs"].list.compactMap(\.text).first(where: Self.isAddress)
            return address.map { .success($0) } ?? .failure(.tailscaleOff)
        }
    }

    private static func isRelayed(_ peer: JSON) -> Bool? {
        if peer["CurAddr"].text != nil { return false }
        return (peer["Relay"].text ?? peer["PeerRelay"].text) == nil ? nil : true
    }

    private func identity(_ remote: String, _ status: JSON) async -> Identity {
        let me: (id: String, user: Int64)
        switch owner(status) {
        case .failure(let why): return .refuse(why)
        case .success(let found): me = found
        }
        let whois = await answer("whois", "--json", "--proto", "tcp", remote)
        let node = whois["Node"]
        let address = remote.prefix { $0 != ":" }
        guard let id = node["StableID"].text, let user = node["User"].id, let profile = whois["UserProfile"]["ID"].id,
              node["Addresses"].list.contains(.text("\(address)/32"))
        else { return .refuse(.unknown) }
        if id == me.id { return .refuse(.thisMachine) }
        if !node["Tags"].isEmptyList { return .refuse(.tagged) }
        if node["Sharer"] != .null && node["Sharer"] != .number(0) { return .refuse(.shared) }
        if user != me.user || profile != me.user { return .refuse(.otherUser) }
        return .allow(id: id, name: node["ComputedName"].text ?? "")
    }

    /// The owner's own Windows, Mac and Linux computers, by name, without this one.
    public func machines() async -> Result<[Machine], Stranger> {
        let status = await answer("status", "--json")
        return owner(status).map { me in
            status["Peer"].values.compactMap { peer in
                guard peer["UserID"].id == me.user, let id = peer["ID"].text, id != me.id,
                      peer["Tags"].isEmptyList, peer["ShareeNode"] == .null || peer["ShareeNode"] == .bool(false),
                      ["windows", "macOS", "linux"].contains(peer["OS"].text),
                      let address = peer["TailscaleIPs"].list.compactMap(\.text).first(where: Self.isAddress)
                else { return nil }
                let name = peer["DNSName"].text?.prefix { $0 != "." }
                return Machine(id: id, name: name.map(String.init) ?? peer["HostName"].text ?? address, address: address,
                               isOnline: peer["Online"] == .bool(true),
                               isRelayed: Self.isRelayed(peer) ?? false)
            }
            .sorted { ($0.name, $0.id) < ($1.name, $1.id) }
        }
    }

    /// Tailscale gives out 100.64.0.0/10.
    public static func isAddress(_ address: String) -> Bool {
        var parsed = in_addr()
        guard inet_pton(AF_INET, address, &parsed) == 1 else { return false }
        return UInt32(bigEndian: parsed.s_addr) >> 22 == 0x6440_0000 >> 22
    }

    private func owner(_ status: JSON) -> Result<(id: String, user: Int64), Stranger> {
        let me = status["Self"]
        guard status["BackendState"] == .text("Running"), let id = me["ID"].text, let user = me["UserID"].id else {
            return .failure(.tailscaleOff)
        }
        return me["Tags"].isEmptyList ? .success((id, user)) : .failure(.selfTagged)
    }

    private func answer(_ arguments: String...) async -> JSON {
        guard let data = await ask(arguments) else { return .null }
        return (try? JSONDecoder().decode(JSON.self, from: data)) ?? .null
    }

    /// What the command wrote, or nil if it failed or took more than `limit` seconds. No shell, no PATH.
    public static func run(_ path: String, _ arguments: [String], limit: Double) async -> Data? {
        await withCheckedContinuation { done in
            DispatchQueue.global(qos: .userInitiated).async {
                let process = Process()
                process.executableURL = URL(filePath: path)
                process.arguments = arguments
                // The Mac app's program is both the app and the command; this makes sure it is the command.
                process.environment = ProcessInfo.processInfo.environment.merging(["TAILSCALE_BE_CLI": "1"]) { $1 }
                let output = Pipe()
                process.standardOutput = output
                process.standardError = FileHandle.nullDevice
                process.standardInput = FileHandle.nullDevice
                guard (try? process.run()) != nil else { return done.resume(returning: nil) }
                let tooLong = DispatchWorkItem { kill(process.processIdentifier, SIGKILL) }
                DispatchQueue.global().asyncAfter(deadline: .now() + limit, execute: tooLong)
                let data = try? output.fileHandleForReading.readToEnd()
                process.waitUntilExit()
                tooLong.cancel()
                let isGood = process.terminationReason == .exit && process.terminationStatus == 0
                done.resume(returning: isGood ? data ?? Data() : nil)
            }
        }
    }
}

/// JSON that keeps 64 bit user ids exact and says nothing about what it does not know.
enum JSON: Codable, Equatable {
    case null, bool(Bool), number(Int64), text(String), list([JSON]), object([String: JSON])
    /// A number that is not a whole one of 64 bits.
    case other

    init(from decoder: Decoder) throws {
        let value = try decoder.singleValueContainer()
        if value.decodeNil() {
            self = .null
        } else if let bool = try? value.decode(Bool.self) {
            self = .bool(bool)
        } else if let number = try? value.decode(Int64.self) {
            self = .number(number)
        } else if let text = try? value.decode(String.self) {
            self = .text(text)
        } else if let list = try? value.decode([JSON].self) {
            self = .list(list)
        } else if let object = try? value.decode([String: JSON].self) {
            self = .object(object)
        } else {
            self = .other
        }
    }

    func encode(to encoder: Encoder) throws {
        var value = encoder.singleValueContainer()
        switch self {
        case .null, .other: try value.encodeNil()
        case .bool(let v): try value.encode(v)
        case .number(let v): try value.encode(v)
        case .text(let v): try value.encode(v)
        case .list(let v): try value.encode(v)
        case .object(let v): try value.encode(v)
        }
    }

    subscript(key: String) -> JSON {
        if case .object(let fields) = self { fields[key] ?? .null } else { .null }
    }

    /// Not empty.
    var text: String? {
        if case .text(let v) = self, !v.isEmpty { v } else { nil }
    }

    /// Not zero.
    var id: Int64? {
        if case .number(let v) = self, v > 0 { v } else { nil }
    }

    var list: [JSON] {
        if case .list(let v) = self { v } else { [] }
    }

    var values: [JSON] {
        if case .object(let v) = self { Array(v.values) } else { [] }
    }

    var isEmptyList: Bool { self == .null || self == .list([]) }
}
