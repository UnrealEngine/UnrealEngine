import Foundation
import Network

/// A minimal HTTP/1.1 server for `Documents/<root>` on localhost (NativeApp.md, "Static server"). GET and HEAD,
/// single `Range`, precompressed `.br`/`.gz` siblings, and cross-origin-isolation headers on every response.
final class StaticServer: @unchecked Sendable {
    static let shared = StaticServer()

    let queue = DispatchQueue(label: "harness.static", qos: .userInitiated)
    private let lock = NSLock()
    private var listener: NWListener?
    private var _port: UInt16 = 8080
    private var _root = "www"
    private var _enabled = false
    private var _requests = 0
    private var connections: [ObjectIdentifier: HTTPConnection] = [:]

    var rootURL: URL? {
        lock.withLock { try? Paths.resolve(_root) }
    }

    func status() -> [String: Any] {
        lock.withLock { ["enabled": _enabled, "port": Int(_port), "root": _root, "requests": _requests] }
    }

    /// Starts (or restarts on a different port/root). `completion` runs once the listener is ready or failed.
    func start(port: UInt16, root: String, completion: @escaping (Error?) -> Void) {
        queue.async {
            let same = self.lock.withLock { self._enabled && self._port == port && self._root == root }
            if same {
                completion(nil)
                return
            }
            self.stopLocked()
            let params = NWParameters.tcp
            params.allowLocalEndpointReuse = true
            guard port > 0, let nwPort = NWEndpoint.Port(rawValue: port) else {
                completion(HarnessError.badRequest("bad port"))
                return
            }
            // The root must be a valid Documents path (harness.json may name anything).
            do {
                let url = try Paths.resolve(root)
                try FileManager.default.createDirectory(at: url, withIntermediateDirectories: true)
            } catch {
                completion(HarnessError.badPath("static root '\(root)': \(HarnessError.from(error).message)"))
                return
            }
            let l: NWListener
            do {
                l = try NWListener(using: params, on: nwPort)
            } catch {
                completion(error)
                return
            }
            var called = false
            l.newConnectionHandler = { [weak self] conn in self?.accept(conn) }
            l.stateUpdateHandler = { [weak self, weak l] state in
                guard let self else { return }
                switch state {
                case .ready:
                    self.lock.withLock {
                        self._enabled = true
                        self._port = port
                        self._root = root
                    }
                    if !called { called = true; completion(nil) }
                case .failed(let e):
                    self.lock.withLock { self._enabled = false }
                    l?.stateUpdateHandler = nil
                    l?.newConnectionHandler = nil
                    l?.cancel()
                    emit("static.error", ["message": e.localizedDescription, "port": Int(port)])
                    if !called { called = true; completion(e) }
                case .cancelled:
                    // static.stop or a restart cancelled this listener before it became ready.
                    if !called { called = true; completion(HarnessError.internal("static server start was cancelled")) }
                default:
                    break
                }
            }
            self.lock.withLock {
                self.listener = l
                self._port = port
                self._root = root
            }
            l.start(queue: self.queue)
        }
    }

    func stop(completion: @escaping () -> Void = {}) {
        queue.async {
            self.stopLocked()
            completion()
        }
    }

    private func stopLocked() {
        let (l, conns) = lock.withLock { () -> (NWListener?, [HTTPConnection]) in
            let l = listener
            listener = nil
            _enabled = false
            let c = Array(connections.values)
            connections.removeAll()
            return (l, c)
        }
        l?.cancel()
        conns.forEach { $0.close() }
    }

    private func accept(_ conn: NWConnection) {
        guard Client.isLoopback(conn.endpoint) else {
            conn.cancel()
            return
        }
        let admitted: Bool = lock.withLock { connections.count < StaticServer.maxConnections }
        guard admitted else {
            conn.cancel()
            return
        }
        let c = HTTPConnection(connection: conn, server: self)
        lock.withLock { connections[ObjectIdentifier(c)] = c }
        c.start(queue: queue)
    }

    fileprivate func closed(_ c: HTTPConnection) {
        lock.withLock { _ = connections.removeValue(forKey: ObjectIdentifier(c)) }
    }

    fileprivate func countRequest() {
        lock.withLock { _requests += 1 }
    }

    /// Connections kept at once; an idle one (no request in progress) is closed after `idleTimeout` seconds.
    static let maxConnections = 64
    static let idleTimeout = 30.0

    static let mimeTypes: [String: String] = [
        "html": "text/html; charset=utf-8", "htm": "text/html; charset=utf-8", "js": "text/javascript; charset=utf-8",
        "mjs": "text/javascript; charset=utf-8", "css": "text/css; charset=utf-8", "json": "application/json",
        "wasm": "application/wasm", "png": "image/png", "jpg": "image/jpeg", "jpeg": "image/jpeg", "gif": "image/gif",
        "webp": "image/webp", "svg": "image/svg+xml", "ico": "image/x-icon", "txt": "text/plain; charset=utf-8",
        "xml": "application/xml", "map": "application/json", "mp3": "audio/mpeg", "ogg": "audio/ogg", "wav": "audio/wav",
        "mp4": "video/mp4", "webm": "video/webm", "woff": "font/woff", "woff2": "font/woff2", "ttf": "font/ttf",
        "otf": "font/otf", "webmanifest": "application/manifest+json", "ktx2": "image/ktx2",
    ]

    static func mimeType(for name: String) -> String {
        mimeTypes[(name as NSString).pathExtension.lowercased()] ?? "application/octet-stream"
    }
}

private final class HTTPConnection: @unchecked Sendable {
    let connection: NWConnection
    weak var server: StaticServer?
    private var buffer = Data()
    private var isClosed = false
    private var currentMethod = ""
    private var idleGeneration = 0
    private var sendGeneration = 0
    private var queue = DispatchQueue.main
    private static let chunkSize = 1 << 20
    private static let headerTerminator = Data("\r\n\r\n".utf8)

    init(connection: NWConnection, server: StaticServer) {
        self.connection = connection
        self.server = server
    }

    func start(queue: DispatchQueue) {
        self.queue = queue
        connection.stateUpdateHandler = { [weak self] state in
            switch state {
            case .ready: self?.readRequest()
            case .failed, .cancelled: self?.close()
            default: break
            }
        }
        connection.start(queue: queue)
    }

    func close() {
        if isClosed { return }
        isClosed = true
        connection.cancel()
        server?.closed(self)
    }

    private func readRequest() {
        if let range = buffer.range(of: HTTPConnection.headerTerminator) {
            let head = buffer.subdata(in: buffer.startIndex..<range.lowerBound)
            buffer = buffer.subdata(in: range.upperBound..<buffer.endIndex)
            handle(head)
            return
        }
        if buffer.count > 64 << 10 {
            currentMethod = ""  // not the previous request's: this one never parsed
            respondError(431, "Request Header Fields Too Large", keepAlive: false, start: Date(), path: "", range: nil)
            return
        }
        // Waiting for a request: an idle connection is closed after a while.
        idleGeneration += 1
        let generation = idleGeneration
        queue.asyncAfter(deadline: .now() + StaticServer.idleTimeout) { [weak self] in
            guard let self, self.idleGeneration == generation, !self.isClosed else { return }
            self.close()
        }
        connection.receive(minimumIncompleteLength: 1, maximumLength: 64 << 10) { [weak self] data, _, complete, error in
            guard let self else { return }
            self.idleGeneration += 1  // data arrived (or the connection ended): not idle
            if let data, !data.isEmpty { self.buffer.append(data) }
            if error != nil || (complete && (data?.isEmpty ?? true)) {
                self.close()
                return
            }
            self.readRequest()
        }
    }

    private struct Request {
        var method = ""
        var target = ""
        var version = ""
        var headers: [String: String] = [:]
    }

    private func parse(_ head: Data) -> Request? {
        guard let text = String(data: head, encoding: .utf8) ?? String(data: head, encoding: .isoLatin1) else { return nil }
        var lines = text.components(separatedBy: "\r\n")
        guard !lines.isEmpty else { return nil }
        let first = lines.removeFirst().split(separator: " ", omittingEmptySubsequences: true)
        guard first.count >= 2 else { return nil }
        var r = Request()
        r.method = String(first[0])
        r.target = String(first[1])
        r.version = first.count > 2 ? String(first[2]) : "HTTP/1.0"
        for l in lines {
            guard let c = l.firstIndex(of: ":") else { continue }
            r.headers[l[..<c].trimmingCharacters(in: .whitespaces).lowercased()] = l[l.index(after: c)...].trimmingCharacters(in: .whitespaces)
        }
        return r
    }

    private func handle(_ head: Data) {
        let start = Date()
        currentMethod = ""
        guard let req = parse(head) else {
            respondError(400, "Bad Request", keepAlive: false, start: start, path: "", range: nil)
            return
        }
        server?.countRequest()
        let connHeader = req.headers["connection"]?.lowercased() ?? ""
        let keepAlive = req.version == "HTTP/1.1" ? !connHeader.contains("close") : connHeader.contains("keep-alive")
        currentMethod = req.method
        var rawPath = req.target
        var query = ""
        if let q = rawPath.firstIndex(where: { $0 == "?" || $0 == "#" }) {
            if rawPath[q] == "?" {
                let rest = rawPath[q...]
                query = String(rest.prefix(while: { $0 != "#" }))
            }
            rawPath = String(rawPath[..<q])
        }
        if rawPath.hasPrefix("http://") || rawPath.hasPrefix("https://"), let u = URL(string: rawPath) { rawPath = u.path }
        let path = rawPath.removingPercentEncoding ?? rawPath
        // Range applies to GET only; HEAD describes the full representation.
        let rangeHeader = req.method == "GET" ? req.headers["range"] : nil

        // DNS rebinding: a page on an attacker's hostname that resolves to 127.0.0.1 would otherwise be same-origin
        // with these files. Only serve requests addressed to localhost.
        if !Self.isLocalHost(req.headers["host"], http10: req.version == "HTTP/1.0") {
            respondError(403, "Forbidden", keepAlive: false, start: start, path: path, range: rangeHeader)
            return
        }
        // GET and HEAD carry no body here; one we did not read would be parsed as the next request.
        if (Int(req.headers["content-length"] ?? "0") ?? 1) != 0 || req.headers["transfer-encoding"] != nil {
            respondError(400, "Bad Request", keepAlive: false, start: start, path: path, range: rangeHeader)
            return
        }
        guard req.method == "GET" || req.method == "HEAD" else {
            respondError(405, "Method Not Allowed", keepAlive: false, start: start, path: path, range: rangeHeader,
                         extra: ["Allow": "GET, HEAD"])
            return
        }
        let parts = path.split(separator: "/", omittingEmptySubsequences: true)
        if parts.contains("..") || path.contains("\0") {
            respondError(403, "Forbidden", keepAlive: keepAlive, start: start, path: path, range: rangeHeader)
            return
        }
        guard let root = server?.rootURL else {
            respondError(500, "Internal Server Error", keepAlive: false, start: start, path: path, range: rangeHeader)
            return
        }
        var file = root
        for p in parts { file.appendPathComponent(String(p)) }
        if Paths.containsSymlink(file, under: root) {
            respondError(403, "Forbidden", keepAlive: keepAlive, start: start, path: path, range: rangeHeader)
            return
        }
        let fm = FileManager.default
        var isDir: ObjCBool = false
        if fm.fileExists(atPath: file.path, isDirectory: &isDir), isDir.boolValue {
            if !path.hasSuffix("/") {
                // Collapse leading slashes: "//host/x" in Location would redirect to another host.
                var location = rawPath
                while location.hasPrefix("//") { location.removeFirst() }
                respond(status: 301, reason: "Moved Permanently", headers: ["Location": location + "/" + query, "Content-Length": "0"],
                        keepAlive: keepAlive, start: start, path: path, range: rangeHeader)
                return
            }
            file.appendPathComponent("index.html")
        }

        // Precompressed siblings: prefer what the client accepts; fall back to them when the plain file is missing.
        let accepted = Self.acceptedEncodings(req.headers["accept-encoding"])
        let acceptsBr = accepted.allowed.contains("br")
        let acceptsGzip = accepted.allowed.contains("gzip")
        let br = URL(fileURLWithPath: file.path + ".br")
        let gz = URL(fileURLWithPath: file.path + ".gz")
        var served = file
        var encoding: String?
        let plainExists = fm.fileExists(atPath: file.path)
        if acceptsBr && fm.fileExists(atPath: br.path) {
            served = br; encoding = "br"
        } else if acceptsGzip && fm.fileExists(atPath: gz.path) {
            served = gz; encoding = "gzip"
        } else if !plainExists && !accepted.rejected.contains("br") && fm.fileExists(atPath: br.path) {
            // Only copy is compressed: serve it unless the client explicitly refused it (q=0). WebKit may not list br
            // for plain-http localhost, but decodes it.
            served = br; encoding = "br"
        } else if !plainExists && !accepted.rejected.contains("gzip") && fm.fileExists(atPath: gz.path) {
            served = gz; encoding = "gzip"
        }
        if encoding == nil && accepted.rejected.contains("identity") && fm.fileExists(atPath: served.path) {
            respondError(406, "Not Acceptable", keepAlive: keepAlive, start: start, path: path, range: rangeHeader)
            return
        }
        // The served path may differ from the checked one (index.html, a .br/.gz sibling): check it too.
        if Paths.containsSymlink(served, under: root) {
            respondError(403, "Forbidden", keepAlive: keepAlive, start: start, path: path, range: rangeHeader)
            return
        }
        // Open the file now and take its size from the open file: the response length must describe exactly what
        // will be read, even if the path is replaced or rewritten meanwhile.
        guard let attrs = try? fm.attributesOfItem(atPath: served.path),
              (attrs[.type] as? FileAttributeType) == .typeRegular,
              let opened = try? FileHandle(forReadingFrom: served),
              let end = try? opened.seekToEnd() else {
            respondError(404, "Not Found", keepAlive: keepAlive, start: start, path: path, range: rangeHeader)
            return
        }
        let size = Int(end)

        var status = 200
        var reason = "OK"
        var lower = 0
        var upper = size - 1
        var headers: [String: String] = [
            "Content-Type": StaticServer.mimeType(for: file.lastPathComponent),
            "Accept-Ranges": "bytes",
            "Cache-Control": "no-cache",
            "Vary": "Accept-Encoding",
        ]
        if let encoding { headers["Content-Encoding"] = encoding }
        if let modified = attrs[.modificationDate] as? Date { headers["Last-Modified"] = Self.httpDate(modified) }

        // If-Range: resume only if the file is still the version the client has; otherwise send it whole.
        let rangeApplies = req.headers["if-range"].map { $0 == headers["Last-Modified"] } ?? true
        if let rh = rangeHeader, rangeApplies {
            switch Self.parseRange(rh, size: size) {
            case .some(.some(let r)):
                status = 206
                reason = "Partial Content"
                lower = r.lowerBound
                upper = r.upperBound
                headers["Content-Range"] = "bytes \(lower)-\(upper)/\(size)"
            case .some(.none):
                respond(status: 416, reason: "Range Not Satisfiable",
                        headers: ["Content-Range": "bytes */\(size)", "Content-Length": "0"],
                        keepAlive: keepAlive, start: start, path: path, range: rh)
                return
            case .none:
                break  // unparseable or multi-range: serve the whole file
            }
        }
        let length = size == 0 ? 0 : upper - lower + 1
        headers["Content-Length"] = "\(length)"
        var fh: FileHandle?
        if req.method != "HEAD" && length > 0 {
            guard (try? opened.seek(toOffset: UInt64(lower))) != nil else {
                try? opened.close()
                respondError(404, "Not Found", keepAlive: keepAlive, start: start, path: path, range: rangeHeader)
                return
            }
            fh = opened
        } else {
            try? opened.close()
        }
        sendHead(status: status, reason: reason, headers: headers, keepAlive: keepAlive)
        guard let fh else {
            finished(status: status, bytes: 0, keepAlive: keepAlive, start: start, path: path, range: rangeHeader)
            return
        }
        sendBody(fh, remaining: length, sent: 0, status: status, keepAlive: keepAlive, start: start, path: path, range: rangeHeader)
    }

    private func sendBody(_ fh: FileHandle, remaining: Int, sent: Int, status: Int, keepAlive: Bool, start: Date,
                          path: String, range: String?) {
        let n = min(remaining, HTTPConnection.chunkSize)
        guard let data = try? fh.read(upToCount: n), !data.isEmpty else {
            try? fh.close()
            finished(status: status, bytes: sent, keepAlive: false, start: start, path: path, range: range)
            return
        }
        // A peer that stops reading must not hold the connection for ever: give each chunk a deadline.
        sendGeneration += 1
        let generation = sendGeneration
        queue.asyncAfter(deadline: .now() + StaticServer.idleTimeout) { [weak self] in
            guard let self, self.sendGeneration == generation, !self.isClosed else { return }
            try? fh.close()
            self.close()
        }
        connection.send(content: data, completion: .contentProcessed { [weak self] error in
            guard let self else { return }
            self.sendGeneration += 1  // this chunk went out
            if error != nil {
                try? fh.close()
                self.finished(status: status, bytes: sent, keepAlive: false, start: start, path: path, range: range)
                return
            }
            let left = remaining - data.count
            if left <= 0 {
                try? fh.close()
                self.finished(status: status, bytes: sent + data.count, keepAlive: keepAlive, start: start, path: path, range: range)
            } else {
                self.sendBody(fh, remaining: left, sent: sent + data.count, status: status, keepAlive: keepAlive,
                              start: start, path: path, range: range)
            }
        })
    }

    private func finished(status: Int, bytes: Int, keepAlive: Bool, start: Date, path: String, range: String?) {
        emit("static.request", ["path": path, "range": range as Any, "status": status, "bytes": bytes,
                                "ms": Int(Date().timeIntervalSince(start) * 1000)])
        if keepAlive {
            // Read the next (pipelined) request only once this response has been sent, so responses cannot pile up;
            // asynchronously, so buffered requests do not recurse on this stack.
            sendGeneration += 1
            let generation = sendGeneration
            queue.asyncAfter(deadline: .now() + StaticServer.idleTimeout) { [weak self] in
                // Still not sent: the peer stopped reading. Do not hold the slot.
                guard let self, self.sendGeneration == generation, !self.isClosed else { return }
                self.close()
            }
            connection.send(content: Data(), completion: .contentProcessed { [weak self] _ in
                guard let self else { return }
                self.sendGeneration += 1
                self.queue.async { self.readRequest() }
            })
        } else {
            connection.send(content: nil, contentContext: .finalMessage, isComplete: true, completion: .contentProcessed { [weak self] _ in
                self?.close()
            })
        }
    }

    private func sendHead(status: Int, reason: String, headers: [String: String], keepAlive: Bool) {
        var h = headers
        h["Cross-Origin-Opener-Policy"] = "same-origin"
        h["Cross-Origin-Embedder-Policy"] = "require-corp"
        h["Cross-Origin-Resource-Policy"] = "same-origin"
        h["Connection"] = keepAlive ? "keep-alive" : "close"
        h["Server"] = "IOSWebTestHarness"
        var s = "HTTP/1.1 \(status) \(reason)\r\n"
        for (k, v) in h.sorted(by: { $0.key < $1.key }) { s += "\(k): \(v)\r\n" }
        s += "\r\n"
        connection.send(content: Data(s.utf8), completion: .idempotent)
    }

    private func respond(status: Int, reason: String, headers: [String: String], body: Data? = nil, keepAlive: Bool,
                         start: Date, path: String, range: String?) {
        sendHead(status: status, reason: reason, headers: headers, keepAlive: keepAlive)
        // HEAD responses never carry a body (it would be read as the start of the next response).
        let sendBody = currentMethod != "HEAD" && !(body?.isEmpty ?? true)
        if sendBody, let body { connection.send(content: body, completion: .idempotent) }
        finished(status: status, bytes: sendBody ? (body?.count ?? 0) : 0, keepAlive: keepAlive, start: start, path: path, range: range)
    }

    private func respondError(_ status: Int, _ reason: String, keepAlive: Bool, start: Date, path: String, range: String?,
                              extra: [String: String] = [:]) {
        let body = Data("\(status) \(reason)\n".utf8)
        var headers = extra
        headers["Content-Type"] = "text/plain; charset=utf-8"
        headers["Content-Length"] = "\(body.count)"
        respond(status: status, reason: reason, headers: headers, body: body, keepAlive: keepAlive, start: start,
                path: path, range: range)
    }

    /// Host header names this machine's loopback (any port). HTTP/1.0 requests may omit it.
    static func isLocalHost(_ host: String?, http10: Bool) -> Bool {
        guard var h = host?.trimmingCharacters(in: .whitespaces).lowercased(), !h.isEmpty else { return http10 }
        if h.hasPrefix("[") {
            guard let end = h.firstIndex(of: "]") else { return false }
            h = String(h[h.index(after: h.startIndex)..<end])
        } else if let colon = h.lastIndex(of: ":") {
            h = String(h[..<colon])
        }
        return h == "localhost" || h == "127.0.0.1" || h == "::1"
    }

    /// Parses Accept-Encoding with q-values. `allowed`: listed with q > 0 (or covered by "*"); `rejected`: q = 0.
    static func acceptedEncodings(_ header: String?) -> (allowed: Set<String>, rejected: Set<String>) {
        var allowed = Set<String>()
        var rejected = Set<String>()
        var star: Bool?
        for item in (header ?? "").lowercased().split(separator: ",") {
            let parts = item.split(separator: ";").map { $0.trimmingCharacters(in: .whitespaces) }
            guard let name = parts.first, !name.isEmpty else { continue }
            var q = 1.0
            for p in parts.dropFirst() where p.hasPrefix("q=") { q = Double(p.dropFirst(2)) ?? 1 }
            if name == "*" { star = q > 0; continue }
            if q > 0 { allowed.insert(name) } else { rejected.insert(name) }
        }
        if let star {
            for e in ["br", "gzip", "identity"] where !allowed.contains(e) && !rejected.contains(e) {
                if star { allowed.insert(e) } else { rejected.insert(e) }
            }
        }
        return (allowed, rejected)
    }

    /// nil: ignore the header. .some(nil): unsatisfiable. .some(range): closed byte range.
    static func parseRange(_ header: String, size: Int) -> ClosedRange<Int>?? {
        let h = header.trimmingCharacters(in: .whitespaces)
        guard h.lowercased().hasPrefix("bytes=") else { return nil }
        let spec = h.dropFirst(6)
        guard !spec.contains(",") else { return nil }
        let parts = spec.split(separator: "-", maxSplits: 1, omittingEmptySubsequences: false)
        guard parts.count == 2 else { return nil }
        let a = parts[0].trimmingCharacters(in: .whitespaces)
        let b = parts[1].trimmingCharacters(in: .whitespaces)
        if a.isEmpty {
            guard let suffix = Int(b), suffix > 0 else { return .some(nil) }
            if size == 0 { return .some(nil) }
            return .some(max(0, size - suffix)...(size - 1))
        }
        guard let lo = Int(a), lo >= 0 else { return nil }
        if lo >= size { return .some(nil) }
        var hi = size - 1
        if !b.isEmpty {
            guard let v = Int(b), v >= lo else { return nil }
            hi = min(v, size - 1)
        }
        return .some(lo...hi)
    }

    private static let dateFormatter: DateFormatter = {
        let f = DateFormatter()
        f.locale = Locale(identifier: "en_US_POSIX")
        f.timeZone = TimeZone(identifier: "GMT")
        f.dateFormat = "EEE, dd MMM yyyy HH:mm:ss 'GMT'"
        return f
    }()

    static func httpDate(_ d: Date) -> String { dateFormatter.string(from: d) }
}
