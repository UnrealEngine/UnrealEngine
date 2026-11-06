import Foundation
import Network

/// One command client: line framing in, replies and events out.
final class Client: @unchecked Sendable {
    let connection: NWConnection
    let address: String
    /// Connected through the TLS-PSK listener (network clients); false for loopback clients on the plain port.
    let isTLS: Bool
    private weak var server: HarnessServer?
    private let queue: DispatchQueue

    private let lock = NSLock()
    private var _name: String
    private var closed = false
    private var finishing = false
    private var pendingBytes = 0
    private var inFlight = 0
    private var readEOF = false
    private var live = false

    private var buffer = Data()
    private var scanFrom = 0
    private var discarding = false
    private var sawFirstLine = false
    private var receivedAny = false
    private var firstByteChecked = false
    private var firstByteScan = 0
    private var firstLineComplete = false
    /// Bytes this client holds in `buffer`, counted in `Client.totalBuffered` (shared by all clients).
    private var accounted = 0
    private static let budgetLock = NSLock()
    private static var totalBuffered = 0
    private static var totalPending = 0
    /// All clients' queued, unsent output together may hold at most this much.
    static let maxTotalPending = 1 << 30
    /// All clients' incomplete lines together may hold at most this much.
    static let maxTotalBuffered = 256 << 20

    private func account() {
        let delta = buffer.count - accounted
        accounted = buffer.count
        Client.budgetLock.withLock { Client.totalBuffered += delta }
    }

    static let maxLineBytes = 64 << 20
    static let maxPendingBytes = 512 << 20

    init(connection: NWConnection, server: HarnessServer, queue: DispatchQueue, isTLS: Bool) {
        self.connection = connection
        self.server = server
        self.queue = queue
        self.isTLS = isTLS
        self.address = Client.describe(connection.endpoint)
        self._name = address
    }

    var name: String {
        get { lock.withLock { _name } }
        set { lock.withLock { _name = newValue } }
    }

    var id: ObjectIdentifier { ObjectIdentifier(self) }

    func start() {
        connection.stateUpdateHandler = { [weak self] state in
            guard let self else { return }
            switch state {
            case .ready:
                self.server?.clientReady(self)
                self.receive()
            case .failed, .cancelled:
                self.close()
            default:
                break
            }
        }
        connection.start(queue: queue)
        // A TLS handshake (or a TCP connect) that never completes must not hold a connection slot.
        queue.asyncAfter(deadline: .now() + 10) { [weak self] in
            guard let self else { return }
            if case .ready = self.connection.state { return }
            self.close()
        }
        // Nor may a client that has not sent a complete (newline-terminated) first line within 30 s.
        queue.asyncAfter(deadline: .now() + 30) { [weak self] in
            guard let self, !self.firstLineComplete else { return }
            self.close()
        }
    }

    func close() {
        let wasOpen: Bool = lock.withLock {
            let w = !closed
            closed = true
            return w
        }
        guard wasOpen else { return }
        queue.async {  // on the queue that owns buffer
            self.buffer = Data()
            self.account()
        }
        connection.cancel()
        server?.clientClosed(self)
    }

    /// Ends the connection after everything already queued has been sent (FIN, not a cancel that could drop replies).
    private func finish() {
        // Under the lock, like send(): nothing can be queued after the final message.
        lock.withLock {
            if closed || finishing { return }
            finishing = true
            connection.send(content: nil, contentContext: .finalMessage, isComplete: true,
                            completion: .contentProcessed { [weak self] _ in
                guard let self else { return }
                self.queue.async { self.close() }
            })
        }
    }

    func send(_ data: Data) {
        let n = data.count
        let overLimit: Bool = lock.withLock {
            if closed || finishing { return false }  // closed: drop late replies and events
            if pendingBytes + n > Client.maxPendingBytes { return true }
            // All clients' unsent output together is bounded too.
            let totalOK: Bool = Client.budgetLock.withLock {
                if Client.totalPending + n > Client.maxTotalPending { return false }
                Client.totalPending += n
                return true
            }
            if !totalOK { return true }
            pendingBytes += n
            // Queued under the lock so the order of sends (and finish()) is the order they were accepted in.
            connection.send(content: data, completion: .contentProcessed { [weak self] _ in
                Client.budgetLock.withLock { Client.totalPending -= n }
                guard let self else { return }
                self.lock.withLock { self.pendingBytes -= n }
            })
            return false
        }
        if overLimit {
            // The client stopped reading; drop it rather than buffer without bound. Close asynchronously: send() can be
            // called from EventLog.emit with the log lock held, and close() emits client.disconnected.
            queue.async { self.close() }
        }
    }

    // MARK: Events

    /// Whether events are delivered to this client (from its first non-HTTP line on).
    var receivesEvents: Bool { lock.withLock { live } }

    /// Starts live event delivery, first sending the newest `replay` buffered events. Runs under the event log's lock,
    /// so no event is emitted in between: the client sees one gap-free, duplicate-free stream in seq order.
    func goLive(replay: Int) {
        EventLog.shared.atomically { lastSeq in
            if replay > 0 {
                for e in EventLog.shared.lastLocked(replay) where e.seq <= lastSeq { send(e.line) }
            }
            lock.withLock { live = true }
        }
    }

    // MARK: Requests

    /// Requests (and the bytes of their lines) dispatched but not yet replied to. Beyond these limits further
    /// requests are refused, so a client pipelining large writes cannot pile them up in memory.
    static let maxInFlight = 64
    static let maxInFlightBytes = 256 << 20
    private var inFlightBytes = 0

    /// Reserves room for a request of `bytes`; false if the client already has too much outstanding.
    func requestStarted(bytes: Int) -> Bool {
        lock.withLock {
            if inFlight >= Client.maxInFlight || (inFlight > 0 && inFlightBytes + bytes > Client.maxInFlightBytes) {
                return false
            }
            inFlight += 1
            inFlightBytes += bytes
            return true
        }
    }

    func requestFinished(bytes: Int) {
        let done: Bool = lock.withLock {
            inFlight -= 1
            inFlightBytes -= bytes
            return readEOF && inFlight == 0
        }
        if done { queue.async { self.finish() } }
    }

    private func receive() {
        connection.receive(minimumIncompleteLength: 1, maximumLength: 4 << 20) { [weak self] data, _, complete, error in
            guard let self else { return }
            if let data, !data.isEmpty { self.ingest(data) }
            if error != nil {
                self.close()
                return
            }
            if complete {
                // The peer closed its sending side; it may still be reading. Finish once in-flight replies are out.
                let idle: Bool = self.lock.withLock {
                    self.readEOF = true
                    return self.inFlight == 0
                }
                if idle { self.finish() }
                return
            }
            self.receive()
        }
    }

    private func ingest(_ data: Data) {
        receivedAny = true
        if discarding {
            // The rest of an oversized line: do not buffer it, only look for its end.
            guard let nl = data.firstIndex(of: 0x0A) else { return }
            discarding = false
            firstLineComplete = true  // the oversized line (answered already) has ended: it was a complete line
            let rest = data.suffix(from: data.index(after: nl))
            if !rest.isEmpty { ingest(Data(rest)) }
            return
        }
        let overBudget = Client.budgetLock.withLock { Client.totalBuffered + data.count > Client.maxTotalBuffered }
        if overBudget {
            close()  // the app as a whole is holding too much incomplete input
            return
        }
        buffer.append(data)
        defer { account() }
        var lineStart = buffer.startIndex
        var searchFrom = max(scanFrom, lineStart)
        while searchFrom < buffer.endIndex, let nl = buffer[searchFrom..<buffer.endIndex].firstIndex(of: 0x0A) {
            if discarding {
                discarding = false  // the rest of an oversized line, already answered
            } else {
                var end = nl
                if end > lineStart && buffer[end - 1] == 0x0D { end -= 1 }
                if end > lineStart {
                    let line = buffer.subdata(in: lineStart..<end)
                    let first = !sawFirstLine
                    if first {
                        sawFirstLine = true
                        firstLineComplete = true
                        if !Client.startsLikeJSONObject(line) {
                            // Not this protocol. In particular a web page (including one in our own web view) can
                            // send any HTTP request to 127.0.0.1:7790; never run the body of one as commands.
                            close()
                            return
                        }
                    }
                    if line.count > Client.maxLineBytes {
                        if first { goLive(replay: 0) }
                        sendTooLong(id: Client.requestId(in: line))
                    } else {
                        server?.handleLine(line, from: self, first: first)
                    }
                }
            }
            lineStart = nl + 1
            searchFrom = lineStart
        }
        if lineStart > buffer.startIndex {
            buffer = buffer.subdata(in: lineStart..<buffer.endIndex)
            firstByteScan = 0  // offsets into the old buffer no longer apply
        }
        scanFrom = buffer.endIndex
        if !sawFirstLine && !firstByteChecked,
           let firstByte = buffer[min(firstByteScan, buffer.count)...].first(where: { $0 != 0x20 && $0 != 0x09 && $0 != 0x0D && $0 != 0x0A }) {
            firstByteChecked = true  // decided once, not rescanned on every chunk
            if firstByte != 0x7B {
                close()  // the first line will not be a JSON object (an HTTP request, say)
                return
            }
        }
        if !firstByteChecked { firstByteScan = buffer.count }  // all whitespace so far: do not rescan it
        if buffer.count > Client.maxLineBytes {
            // Answer an oversized line once; drop the rest of it up to its newline without further replies.
            let id = Client.requestId(in: buffer.prefix(64 << 10))
            let alreadyAnswered = discarding
            buffer = Data()
            scanFrom = 0
            discarding = true
            if !alreadyAnswered {
                if !sawFirstLine {
                    sawFirstLine = true
                    goLive(replay: 0)
                }
                sendTooLong(id: id)
            }
        }
    }

    /// Best effort: the top-level "id" of a line too long to parse, so the error can be matched to its request. Scans
    /// the first 64 KB as JSON tokens, tracking nesting and whether a string is a key, so neither an "id" inside
    /// "args" nor a string value "id" is mistaken for it; string escapes are decoded as JSON.
    static func requestId(in data: Data) -> Any {
        let bytes = [UInt8](data.prefix(64 << 10))
        var depth = 0
        var i = 0
        var expectKey = false  // at depth 1, the next string is a key
        func stringToken() -> String? {  // at an opening quote; the token decoded as JSON
            let start = i
            i += 1
            while i < bytes.count {
                if bytes[i] == 0x5C { i += 2; continue }
                if bytes[i] == 0x22 {
                    i += 1
                    return (try? JSONSerialization.jsonObject(with: Data(bytes[start..<i]), options: [.fragmentsAllowed])) as? String
                }
                i += 1
            }
            return nil
        }
        func skipSpace() { while i < bytes.count, [0x20, 0x09, 0x0D, 0x0A].contains(bytes[i]) { i += 1 } }
        while i < bytes.count {
            switch bytes[i] {
            case 0x7B: depth += 1; expectKey = depth == 1; i += 1
            case 0x5B: depth += 1; expectKey = false; i += 1
            case 0x7D, 0x5D: depth -= 1; i += 1
            case 0x2C: expectKey = depth == 1; i += 1
            case 0x22:
                let isKey = expectKey && depth == 1
                expectKey = false
                guard let s = stringToken() else { return NSNull() }
                guard isKey, s == "id" else { continue }
                skipSpace()
                guard i < bytes.count, bytes[i] == 0x3A else { continue }
                i += 1
                skipSpace()
                guard i < bytes.count else { return NSNull() }
                if bytes[i] == 0x22 { return stringToken().map { $0 as Any } ?? NSNull() }
                var j = i
                while j < bytes.count, [0x2D, 0x2B, 0x2E, 0x65, 0x45].contains(bytes[j]) || (0x30...0x39).contains(bytes[j]) {
                    j += 1
                }
                return (try? JSONSerialization.jsonObject(with: Data(bytes[i..<j]), options: [.fragmentsAllowed]))
                    as? NSNumber ?? NSNull()
            default: i += 1
            }
        }
        return NSNull()
    }

    private func sendTooLong(id: Any) {
        let err: [String: Any] = ["id": id, "ok": false,
                                  "error": ["code": "bad_request", "message": "line longer than \(Client.maxLineBytes) bytes"]]
        send(JSON.line(err))
    }

    /// Every request is a JSON object, so a client's first line must start with "{" (after spaces). Anything else,
    /// such as any HTTP request line, means the peer does not speak this protocol.
    static func startsLikeJSONObject(_ data: Data) -> Bool {
        data.first(where: { $0 != 0x20 && $0 != 0x09 }) == 0x7B
    }

    static func isLoopback(_ endpoint: NWEndpoint) -> Bool {
        guard case let .hostPort(host, _) = endpoint else { return false }
        switch host {
        case .ipv4(let a):
            return a.isLoopback
        case .ipv6(let a):
            return a.isLoopback || (a.asIPv4?.isLoopback ?? false)
        case .name(let n, _):
            return n == "localhost"
        @unknown default:
            return false
        }
    }

    static func describe(_ endpoint: NWEndpoint) -> String {
        if case let .hostPort(host, port) = endpoint {
            var h = "\(host)"
            if let i = h.firstIndex(of: "%") { h = String(h[..<i]) }
            return "\(h):\(port)"
        }
        return "\(endpoint)"
    }
}
