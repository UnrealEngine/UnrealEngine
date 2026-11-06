import Foundation

/// What a command handler gets.
struct CommandContext: @unchecked Sendable {
    let cmd: String
    let args: Args
    let reply: Reply
    let client: Client
}

/// Command dispatch. Handlers run on the main thread (WebKit, UIKit) or on the file queue (`fs.*`), in
/// arrival order per queue. Each command gets a timeout (`timeoutMs`, default 30 s).
final class Router: @unchecked Sendable {
    static let shared = Router()

    typealias MainHandler = @MainActor (CommandContext) throws -> Void
    typealias BackgroundHandler = (CommandContext) throws -> Void

    private enum Handler {
        case main(MainHandler)
        case background(BackgroundHandler)
    }

    private var handlers: [String: Handler] = [:]
    private let lock = NSLock()
    let fileQueue = DispatchQueue(label: "harness.files", qos: .userInitiated)

    static let defaultTimeoutMs = 30000.0
    /// timeoutMs is clamped to a day, so huge values cannot overflow the Int conversion below.
    static let maxTimeoutMs = 86_400_000.0

    /// The command's timeout: `timeoutMs` if it is a positive finite number (not a boolean), capped at a day;
    /// otherwise the default. Handlers that check durations against the timeout use this too.
    static func timeoutMs(_ args: Args) -> Double {
        guard let v = args.raw["timeoutMs"] as? NSNumber, CFGetTypeID(v) != CFBooleanGetTypeID(),
              v.doubleValue.isFinite, v.doubleValue > 0 else { return defaultTimeoutMs }
        return min(v.doubleValue, maxTimeoutMs)
    }

    func main(_ name: String, _ h: @escaping MainHandler) {
        lock.withLock { handlers[name] = .main(h) }
    }

    func background(_ name: String, _ h: @escaping BackgroundHandler) {
        lock.withLock { handlers[name] = .background(h) }
    }

    var commandNames: [String] { lock.withLock { handlers.keys.sorted() } }

    /// Running requests and their deadlines. One timer checks them (on its own queue, so main-thread work cannot
    /// delay a timeout), instead of a delayed closure per request that would linger until its deadline.
    private struct InFlight {
        let reply: Reply
        let deadline: TimeInterval  // systemUptime
        let cmd: String
        let ms: Int
        weak var client: Client?
    }
    private var inFlight: [ObjectIdentifier: InFlight] = [:]
    private var inFlightBytesTotal = 0
    static let maxInFlightBytesTotal = 512 << 20
    private let timerQueue = DispatchQueue(label: "harness.timeouts")
    private var timer: DispatchSourceTimer?

    private func startTimer() {
        let t = DispatchSource.makeTimerSource(queue: timerQueue)
        t.schedule(deadline: .now() + 0.1, repeating: 0.1, leeway: .milliseconds(20))
        t.setEventHandler { [weak self] in
            guard let self else { return }
            let now = ProcessInfo.processInfo.systemUptime
            let due = self.lock.withLock { self.inFlight.values.filter { $0.deadline <= now } }
            for e in due {
                e.reply.fail("timeout", "\(e.cmd) did not finish in \(e.ms) ms")
                // A claimed operation that has still not completed a minute past its deadline is not coming back.
                if now - e.deadline > 60 {
                    e.reply.forceFail("timeout", "\(e.cmd) did not complete within a minute of its deadline; it may still finish")
                }
            }
        }
        t.resume()
        timer = t
    }

    /// A client went away: its unfinished requests end now (their replies have nowhere to go).
    func cancelRequests(of client: Client) {
        let mine = lock.withLock { inFlight.values.filter { $0.client === client } }
        for e in mine { e.reply.forceFail("disconnected", "the client disconnected") }
    }

    /// Releases a request's in-flight reservation once both its reply has finished and its handler has run (or been
    /// skipped): until then the queued handler still holds the request's arguments in memory.
    private final class Reservation: @unchecked Sendable {
        private let lock = NSLock()
        private var remaining = 2
        private let release: () -> Void
        init(_ release: @escaping () -> Void) { self.release = release }
        func done() {
            let last: Bool = lock.withLock {
                remaining -= 1
                return remaining == 0
            }
            if last { release() }
        }
    }

    /// When the last command arrived (systemUptime): the status screen dims after a while without any.
    private var _lastCommand = ProcessInfo.processInfo.systemUptime
    var secondsSinceLastCommand: TimeInterval {
        ProcessInfo.processInfo.systemUptime - lock.withLock { _lastCommand }
    }

    func dispatch(cmd: String, args: Args, reply: Reply, client: Client, bytes: Int = 0) {
        lock.withLock { _lastCommand = ProcessInfo.processInfo.systemUptime }
        guard let handler = lock.withLock({ handlers[cmd] }) else {
            reply.fail("unknown_command", "no such command '\(cmd)'")
            return
        }
        let timeoutMs = Router.timeoutMs(args)
        // Per client, and in total across clients (reconnecting does not reset what queued handlers still hold).
        let admitted: Bool = lock.withLock {
            if inFlightBytesTotal > 0 && inFlightBytesTotal + bytes > Router.maxInFlightBytesTotal { return false }
            inFlightBytesTotal += bytes
            return true
        }
        guard admitted else {
            reply.fail("internal", "too much request data in flight; wait for replies")
            return
        }
        guard client.requestStarted(bytes: bytes) else {
            lock.withLock { inFlightBytesTotal -= bytes }
            reply.fail("internal", "too many requests in flight on this connection; wait for replies")
            return
        }
        let key = ObjectIdentifier(reply)
        lock.withLock {
            if timer == nil { startTimer() }
            inFlight[key] = InFlight(reply: reply, deadline: reply.startedUptime + timeoutMs / 1000,
                                     cmd: cmd, ms: Int(timeoutMs), client: client)
        }
        let deadline = reply.startedUptime + timeoutMs / 1000
        let reservation = Reservation { [weak self, weak client] in
            client?.requestFinished(bytes: bytes)
            _ = self?.lock.withLock { self?.inFlightBytesTotal -= bytes }
        }
        // Reached the front of its queue after its deadline (the timer may not have fired yet): do not run it.
        let expired = { () -> Bool in
            guard ProcessInfo.processInfo.systemUptime >= deadline else { return false }
            reply.fail("timeout", "\(cmd) did not start within \(Int(timeoutMs)) ms")
            return true
        }
        reply.onFinish { [weak self] in
            _ = self?.lock.withLock { self?.inFlight.removeValue(forKey: key) }
            reservation.done()
        }
        let ctx = CommandContext(cmd: cmd, args: args, reply: reply, client: client)
        switch handler {
        case .main(let h):
            DispatchQueue.main.async {
                MainActor.assumeIsolated {
                    defer { reservation.done() }
                    // Timed out while queued: the client has its error; do not act on the request afterwards.
                    if reply.isDone || expired() { return }
                    do { try h(ctx) } catch { reply.failFromHandler(error) }
                }
            }
        case .background(let h):
            fileQueue.async {
                defer { reservation.done() }
                if reply.isDone || expired() { return }
                do { try h(ctx) } catch { reply.failFromHandler(error) }
            }
        }
    }
}
