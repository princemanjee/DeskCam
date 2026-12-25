import Testing

/// For tests that encode. A Mac Studio (M3 Ultra) gives 31 encoders at once, to all its programs together; the next
/// one fails with -12912, and a sender without an encoder gives up. Swift Testing starts all tests at once, so three
/// test runs side by side asked for more than that. With this, one run has six such tests at a time.
struct FewEncoders: TestTrait, SuiteTrait, TestScoping {
    var isRecursive: Bool { true }

    func scopeProvider(for test: Test, testCase: Test.Case?) -> Self? { testCase == nil ? nil : self }

    func provideScope(for test: Test, testCase: Test.Case?, performing function: @Sendable () async throws -> Void) async throws {
        await Places.shared.take()
        do {
            try await function()
        } catch {
            await Places.shared.give()
            throw error
        }
        await Places.shared.give()
    }

    private actor Places {
        static let shared = Places()
        private var free = 6
        private var waiting: [CheckedContinuation<Void, Never>] = []

        func take() async {
            if free > 0 { free -= 1 } else { await withCheckedContinuation { waiting.append($0) } }
        }

        func give() {
            if waiting.isEmpty { free += 1 } else { waiting.removeFirst().resume() }
        }
    }
}

extension Trait where Self == FewEncoders {
    static var fewEncoders: Self { Self() }
}
