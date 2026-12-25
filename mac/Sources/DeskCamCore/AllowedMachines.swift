import Foundation

/// The machines that the owner has allowed to send, kept in the settings of the app. Being on it does not switch Receive on.
public final class AllowedMachines: @unchecked Sendable {
    public struct Entry: Equatable, Sendable {
        /// Tailscale's StableID.
        public let id: String
        /// The Tailscale user this Mac had then. The entry counts only while it is the same.
        public let user: Int64
        /// Only for showing.
        public let name: String

        public init(id: String, user: Int64, name: String) {
            self.id = id
            self.user = user
            self.name = name
        }
    }

    private static let key = "allowedMachines"
    private let settings: UserDefaults
    private let lock = NSLock()

    public init(settings: UserDefaults = .standard) {
        self.settings = settings
    }

    /// By name.
    public var all: [Entry] {
        let stored = settings.dictionary(forKey: Self.key) as? [String: [String: String]] ?? [:]
        return stored.compactMap { id, fields in
            guard let user = fields["user"].flatMap(Int64.init) else { return nil }
            return Entry(id: id, user: user, name: fields["name"] ?? "")
        }
        .sorted { ($0.name, $0.id) < ($1.name, $1.id) }
    }

    public func has(id: String, user: Int64) -> Bool { all.contains { $0.id == id && $0.user == user } }

    public func add(_ entry: Entry) { change { $0[entry.id] = ["user": String(entry.user), "name": entry.name] } }

    public func remove(_ id: String) { change { $0[id] = nil } }

    private func change(_ edit: (inout [String: [String: String]]) -> Void) {
        lock.withLock {
            var stored = settings.dictionary(forKey: Self.key) as? [String: [String: String]] ?? [:]
            edit(&stored)
            settings.set(stored, forKey: Self.key)
        }
    }
}

/// Text that came from elsewhere, fit for one line of a menu or a question.
public func shownName(_ name: String) -> String {
    let plain = String(String.UnicodeScalarView(name.unicodeScalars.filter {
        switch $0.properties.generalCategory {
        // Among them those that turn the direction of the text around.
        case .control, .format, .lineSeparator, .paragraphSeparator, .surrogate, .privateUse, .unassigned: false
        default: true
        }
    }))
    if plain.isEmpty { return "A machine without a name" }
    return plain.count > 40 ? plain.prefix(39) + "…" : plain
}
