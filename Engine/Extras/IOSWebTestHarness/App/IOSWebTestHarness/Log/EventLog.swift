import Foundation

/// Every event: numbered, kept in a ring buffer, broadcast to clients and appended to
/// `Documents/Logs/session-<UTC start>.jsonl` (NativeApp.md, "Event log"). Thread-safe; emit from anywhere.
final class EventLog: @unchecked Sendable {
    static let shared = EventLog()

    /// Only the serialized line is kept (its byte count is then what the ring really holds); `object` decodes it.
    struct Entry {
        let seq: Int
        let name: String
        let line: Data
        var object: [String: Any] {
            (try? JSONSerialization.jsonObject(with: line)) as? [String: Any] ?? ["event": name, "seq": seq]
        }
    }

    /// Events that are flushed to disk immediately.
    private static let flushNowEvents: Set<String> = [
        "webview.terminated", "page.error", "page.rejection", "nav.failed", "download.failed", "app.memoryWarning",
        "app.state",
    ]

    private let lock = NSLock()
    private var ring: [Entry?] = []
    private var ringStart = 0
    private var ringCount = 0
    private var capacity = 20000
    /// Bytes held by the ring; the oldest entries go first once over `maxRingBytes`, whatever the entry count.
    private var ringBytes = 0
    static let maxRingBytes = 64 << 20
    static let maxEventBytes = 1 << 20
    /// Bytes waiting for the file queue; past `maxQueuedBytes` lines are dropped (and counted) instead of queued.
    private var queuedBytes = 0
    private var droppedLines = 0
    static let maxQueuedBytes = 32 << 20
    private var seq = 0
    private var summaries: [String] = []

    private let fileQueue = DispatchQueue(label: "harness.eventlog.file", qos: .utility)
    private var pending = Data()
    private var handle: FileHandle?
    private var timer: DispatchSourceTimer?

    private(set) var sessionRelativePath = ""

    /// Set by the command server; called under the log lock so every client sees events in `seq` order.
    var broadcaster: ((Entry) -> Void)?

    private static let timeFormatter: DateFormatter = {
        let f = DateFormatter()
        f.dateFormat = "HH:mm:ss"
        return f
    }()

    func start(limit: Int) {
        lock.withLock {
            capacity = max(1, limit)
            ring = Array(repeating: nil, count: capacity)
        }
        let logs = Paths.documents.appendingPathComponent("Logs", isDirectory: true)
        try? FileManager.default.createDirectory(at: logs, withIntermediateDirectories: true)
        pruneSessions(in: logs, keep: 19)

        let f = DateFormatter()
        f.locale = Locale(identifier: "en_US_POSIX")
        f.timeZone = TimeZone(identifier: "UTC")
        f.dateFormat = "yyyyMMdd'T'HHmmss'Z'"
        let name = "session-\(f.string(from: Date())).jsonl"
        let url = Paths.unique(in: logs, name: name)
        FileManager.default.createFile(atPath: url.path, contents: nil)
        handle = try? FileHandle(forWritingTo: url)
        // Only advertise a session file that exists and is open for writing.
        sessionRelativePath = handle == nil ? "" : "Logs/" + url.lastPathComponent

        let t = DispatchSource.makeTimerSource(queue: fileQueue)
        t.schedule(deadline: .now() + 1, repeating: 1)
        t.setEventHandler { [weak self] in
            guard let self else { return }
            self.recordDropped()
            self.writePending()
        }
        t.resume()
        timer = t
    }

    private func pruneSessions(in dir: URL, keep: Int) {
        let fm = FileManager.default
        guard let names = try? fm.contentsOfDirectory(atPath: dir.path) else { return }
        // Oldest first by modification time (names can share a timestamp, with a -1 suffix).
        let modified = { (n: String) -> Date in
            ((try? fm.attributesOfItem(atPath: dir.appendingPathComponent(n).path))?[.modificationDate] as? Date) ?? .distantPast
        }
        let sessions = names.filter { $0.hasPrefix("session-") && $0.hasSuffix(".jsonl") }
            .map { ($0, modified($0)) }.sorted { $0.1 < $1.1 }.map { $0.0 }
        if sessions.count > keep {
            for n in sessions.prefix(sessions.count - keep) {
                try? fm.removeItem(at: dir.appendingPathComponent(n))
            }
        }
    }

    @discardableResult
    func emit(_ name: String, _ data: [String: Any] = [:], flushNow: Bool = false) -> Int {
        let now = Date().timeIntervalSince1970
        var clean = JSON.sanitize(data)
        // One event never takes more than 1 MB (in the ring, on disk, to clients).
        let size = JSON.encode(clean).count
        if size > Self.maxEventBytes { clean = ["truncated": true, "size": size] }
        lock.lock()
        seq += 1
        let s = seq
        let obj: [String: Any] = ["event": name, "seq": s, "t": now, "data": clean]
        let line = JSON.line(obj)
        let entry = Entry(seq: s, name: name, line: line)
        if capacity > 0 {
            if ring.isEmpty { ring = Array(repeating: nil, count: capacity) }
            if ringCount == capacity { dropOldestLocked() }
            ring[(ringStart + ringCount) % capacity] = entry
            ringCount += 1
            ringBytes += line.count
            while ringBytes > Self.maxRingBytes && ringCount > 1 { dropOldestLocked() }
        }
        summaries.append(Self.summary(name, clean as? [String: Any] ?? [:]))
        if summaries.count > 40 { summaries.removeFirst(summaries.count - 40) }
        broadcaster?(entry)
        let immediate = flushNow || Self.flushNowEvents.contains(name)
            || (name == "console" && (data["level"] as? String) == "error")
        if queuedBytes + line.count > Self.maxQueuedBytes {
            droppedLines += 1  // storage is not keeping up; recorded by recordDropped() once it catches up
        } else {
            queuedBytes += line.count
            fileQueue.async { [weak self] in
                guard let self else { return }
                self.pending.append(line)
                if immediate { self.writePending() }
            }
        }
        lock.unlock()
        return s
    }

    /// On the file queue: if lines were dropped and there is room again, note how many in the file.
    private func recordDropped() {
        let record: Data? = lock.withLock {
            guard droppedLines > 0 else { return nil }
            let r = JSON.line(["event": "log.dropped", "seq": NSNull(), "t": Date().timeIntervalSince1970,
                               "data": ["count": droppedLines, "reason": "session log writer fell behind"]])
            guard queuedBytes + r.count <= Self.maxQueuedBytes else { return nil }
            droppedLines = 0
            queuedBytes += r.count
            return r
        }
        if let record { pending.append(record) }
    }

    private func dropOldestLocked() {
        if let old = ring[ringStart] { ringBytes -= old.line.count }
        ring[ringStart] = nil
        ringStart = (ringStart + 1) % capacity
        ringCount -= 1
    }

    private func writePending() {
        guard !pending.isEmpty else { return }
        let count = pending.count
        let release = {
            self.pending.removeAll(keepingCapacity: true)
            self.lock.withLock { self.queuedBytes = max(0, self.queuedBytes - count) }
        }
        // The session file could not be opened: drop rather than grow without bound.
        guard let handle else { return release() }
        // In pieces of whole lines, so a nearly full disk still takes what fits. On an error the partly written piece
        // is cut off (the file stays valid JSONL) and the unwritten lines are kept for the next tick; new lines are
        // dropped (and counted) meanwhile, since the kept bytes still count against the queue limit.
        var written = 0
        while written < pending.count {
            var end = min(pending.count, written + (64 << 10))
            if end < pending.count, let nl = pending[written..<pending.count].firstIndex(of: 0x0A), nl >= end {
                end = nl + 1
            } else if end < pending.count, let nl = pending[written..<end].lastIndex(of: 0x0A) {
                end = nl + 1
            }
            var offset: UInt64?
            do {
                offset = try handle.seekToEnd()
                try handle.write(contentsOf: pending[written..<end])
                written = end
            } catch {
                if let offset { try? handle.truncate(atOffset: offset) }
                break
            }
        }
        if written == pending.count { return release() }
        if written > 0 {
            pending = Data(pending[written...])  // a copy starting at index 0 (a slice would keep its offsets)
            lock.withLock { queuedBytes = max(0, queuedBytes - written) }
        }
    }

    /// Writes everything buffered before returning (app going to the background).
    func flushSync() {
        // Taking the log lock waits for any emit() in progress; emit() queues its write before releasing it, so every
        // event emitted (and broadcast) before this point is then on the file queue. Not held across the sync:
        // writePending() takes the lock to update its byte count.
        lock.lock()
        lock.unlock()
        fileQueue.sync {
            recordDropped()
            writePending()
            recordDropped()  // room may have appeared only now
            writePending()
        }
    }

    var lastSeq: Int { lock.withLock { seq } }

    /// Runs `f` with the last assigned seq while holding the log lock, so no event is emitted or broadcast meanwhile.
    func atomically(_ f: (Int) -> Void) {
        lock.lock()
        f(seq)
        lock.unlock()
    }

    private func snapshot() -> [Entry] {
        lock.withLock { snapshotLocked() }
    }

    private func snapshotLocked() -> [Entry] {
        var out: [Entry] = []
        out.reserveCapacity(ringCount)
        for i in 0..<ringCount {
            if let e = ring[(ringStart + i) % capacity] { out.append(e) }
        }
        return out
    }

    /// The last `n` entries; the caller holds the lock (inside `atomically`).
    func lastLocked(_ n: Int) -> [Entry] {
        Array(snapshotLocked().suffix(max(0, n)))
    }

    /// Events after `since`, and the cursor to pass next time: the seq of the last event examined, taken from the
    /// same snapshot, so polling with it never skips an event.
    func events(since: Int, limit: Int, types: [String]?) -> (events: [[String: Any]], lastSeq: Int) {
        let (entries, last) = lock.withLock { (snapshotLocked(), seq) }
        var out: [[String: Any]] = []
        var cursor = since
        for e in entries where e.seq > since {
            cursor = e.seq
            if let types, !types.isEmpty, !types.contains(where: { Self.matches(e.name, $0) }) { continue }
            out.append(e.object)
            if out.count >= limit { return (out, cursor) }
        }
        return (out, max(cursor, last))
    }

    /// The last `n` entries, oldest first.
    func last(_ n: Int) -> [Entry] {
        let all = snapshot()
        return Array(all.suffix(max(0, n)))
    }

    func clear() {
        lock.withLock {
            ring = Array(repeating: nil, count: capacity)
            ringStart = 0
            ringCount = 0
            ringBytes = 0
        }
    }

    func recentSummaries(_ n: Int) -> [String] {
        lock.withLock { Array(summaries.suffix(n)) }
    }

    /// Prefix match, as Protocol.md specifies: "nav." matches every navigation event.
    static func matches(_ name: String, _ filter: String) -> Bool {
        name.hasPrefix(filter.hasSuffix("*") ? String(filter.dropLast()) : filter)
    }

    private static func summary(_ name: String, _ data: [String: Any]) -> String {
        let time = timeFormatter.string(from: Date())
        var text: String
        switch name {
        case "console":
            text = "[\(data["level"] as? String ?? "log")] \(data["text"] as? String ?? "")"
        case "nav.started", "nav.committed", "nav.finished":
            text = "\(name) \(data["url"] as? String ?? "")"
        case "nav.failed":
            text = "nav.failed \(data["description"] as? String ?? "") \(data["url"] as? String ?? "")"
        case "page.error":
            text = "page.error \(data["message"] as? String ?? "")"
        case "app.marker":
            text = "marker: \(data["text"] as? String ?? "")"
        case "static.request":
            text = "GET \(data["path"] as? String ?? "") \(data["status"] ?? "")"
        default:
            text = name + " " + JSON.string(data)
        }
        text = text.replacingOccurrences(of: "\n", with: " ")
        if text.count > 160 { text = String(text.prefix(160)) + "…" }
        return "\(time) \(text)"
    }
}

/// Shorthand.
func emit(_ name: String, _ data: [String: Any] = [:], flushNow: Bool = false) {
    EventLog.shared.emit(name, data, flushNow: flushNow)
}
