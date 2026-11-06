import Foundation

/// A protocol error (Protocol.md, "Errors").
struct HarnessError: Error, LocalizedError {
    var errorDescription: String? { message }

    let code: String
    let message: String
    var details: [String: Any]?

    init(_ code: String, _ message: String, details: [String: Any]? = nil) {
        self.code = code
        self.message = message
        self.details = details
    }

    static func badRequest(_ m: String) -> HarnessError { HarnessError("bad_request", m) }
    static func badPath(_ m: String) -> HarnessError { HarnessError("bad_path", m) }
    static func notFound(_ m: String) -> HarnessError { HarnessError("not_found", m) }
    static func unsupported(_ m: String) -> HarnessError { HarnessError("unsupported", m) }
    static func `internal`(_ m: String) -> HarnessError { HarnessError("internal", m) }
    static func tooLarge(_ m: String) -> HarnessError { HarnessError("too_large", m) }
    static let noWebView = HarnessError("no_webview", "there is no web view; send webview.create first")
    static let processTerminated = HarnessError("content_process_terminated", "the web content process was terminated")

    static func from(_ error: Error) -> HarnessError {
        if let h = error as? HarnessError { return h }
        return .internal(error.localizedDescription)
    }
}

/// The single reply to one request. The first `ok`/`fail` wins; later calls (late results after a timeout)
/// are dropped. Thread-safe.
final class Reply: @unchecked Sendable {
    let id: Any
    let cmd: String
    let started = Date()
    /// When the request arrived on the monotonic clock (timeouts must not move with the wall clock).
    let startedUptime = ProcessInfo.processInfo.systemUptime
    private let lock = NSLock()
    private var finished = false
    /// Set by `claim()`: only the claimer may finish the reply now (a timeout arriving meanwhile is ignored).
    private var claimed = false
    private var hooks: [() -> Void] = []
    /// The reply line has been handed to the client (hooks registered from now on run at once).
    private var sent = false
    private let sink: (Data) -> Void

    init(id: Any, cmd: String, sink: @escaping (Data) -> Void) {
        self.id = id
        self.cmd = cmd
        self.sink = sink
    }

    var isDone: Bool { lock.withLock { finished || claimed } }

    /// Takes the exclusive right to finish this reply, before doing something that must not happen once the client
    /// has been told the command failed (writing a file, say). False if the reply already finished or was claimed;
    /// then do nothing. After a successful claim, finish with `ok(_:claimed: true)` or `fail(_:claimed: true)`.
    func claim() -> Bool {
        lock.withLock {
            if finished || claimed { return false }
            claimed = true
            return true
        }
    }

    var elapsedMs: Int { Int(Date().timeIntervalSince(started) * 1000) }

    func ok(_ result: Any = [String: Any](), claimed byClaimer: Bool = false) {
        finish(["id": id, "ok": true, "result": result], byClaimer: byClaimer)
    }

    func fail(_ error: HarnessError, claimed byClaimer: Bool = false) {
        var err: [String: Any] = ["code": error.code, "message": error.message]
        if let d = error.details { err["details"] = d }
        finish(["id": id, "ok": false, "error": err], byClaimer: byClaimer)
    }

    func fail(_ error: Error) { fail(HarnessError.from(error), claimed: false) }

    /// Ends a reply even if it was claimed: for a claimed operation that never completed (long past its deadline) or
    /// a client that disconnected.
    func forceFail(_ code: String, _ message: String) {
        // The message must say so if the operation may still be running (callers word it accordingly).
        fail(HarnessError(code, message), claimed: true)
    }

    /// An error thrown by the command's own handler: delivered even if that handler had claimed the reply.
    func failFromHandler(_ error: Error) { fail(HarnessError.from(error), claimed: true) }

    func fail(_ code: String, _ message: String, details: [String: Any]? = nil) {
        fail(HarnessError(code, message, details: details), claimed: false)
    }

    /// Runs `hook` once the reply is sent (immediately if it already was).
    func onFinish(_ hook: @escaping () -> Void) {
        lock.lock()
        if sent {
            lock.unlock()
            hook()
            return
        }
        hooks.append(hook)
        lock.unlock()
    }

    private func finish(_ message: [String: Any], byClaimer: Bool = false) {
        lock.lock()
        if finished || (claimed && !byClaimer) {
            lock.unlock()
            return
        }
        finished = true
        lock.unlock()
        sink(JSON.line(message))
        // Hooks run after the reply is sent, including any registered while it was being sent.
        while true {
            lock.lock()
            let h = hooks
            hooks = []
            if h.isEmpty { sent = true }
            lock.unlock()
            if h.isEmpty { break }
            h.forEach { $0() }
        }
    }
}
