import Foundation
import Network
import CommonCrypto

/// The command server (NativeApp.md, "Command server"). Network I/O on a serial background queue; commands are
/// dispatched by `Router`.
///
/// - `port` (7790): plain TCP, loopback connections only. usbmuxd delivers USB (iproxy/itcpconnect) connections here,
///   and the simulator's host connects here.
/// - `tlsPort` (7791), only with `bind: "any"` and a token: TLS 1.2 with a pre-shared key derived from the token, for
///   clients on the network. The handshake authenticates the client and encrypts everything; the token itself never
///   crosses the network.
final class HarnessServer: @unchecked Sendable {
    static let shared = HarnessServer()

    let queue = DispatchQueue(label: "harness.server", qos: .userInitiated)
    private var listeners: [String: NWListener] = [:]
    private let lock = NSLock()
    private var clients: [ObjectIdentifier: Client] = [:]
    private(set) var port: UInt16 = 7790
    private(set) var tlsPort: UInt16?
    private var token = ""
    private var listenerState: [String: (ready: Bool, error: String?)] = [:]
    /// Bumped by `reopen()`; a retry scheduled by a listener from an older generation does nothing. Server queue only.
    private var generation = 0
    /// Old listeners still letting go of their ports, and the work waiting for them. Server queue only.
    private var pendingCloses = 0
    private var afterClose: [() -> Void] = []

    /// Most connections kept at once per listener (each holds buffers and a socket). Separate counts, so network
    /// connections, even ones still in their TLS handshake, can never take the slots USB and simulator clients need.
    static let maxLoopbackClients = 32
    static let maxTLSClients = 16
    static let pskIterations: UInt32 = 200_000
    static let pskIdentity = "IOSWebTestHarness"

    /// Read by the status screen on the main thread; written on the server queue.
    var listening: Bool { lock.withLock { listenerState["plain"]?.ready ?? false } }
    var lastError: String? { lock.withLock { listenerState.values.compactMap { $0.error }.first } }
    var bindAny: Bool { tlsPort != nil }

    var clientCount: Int { lock.withLock { clients.count } }
    var clientNames: [String] { lock.withLock { clients.values.map { $0.name } } }

    func start(config: HarnessConfig) {
        port = config.port
        token = config.token
        tlsPort = config.bindAny ? config.tlsPort : nil
        EventLog.shared.broadcaster = { [weak self] entry in self?.broadcast(entry) }
        queue.async {
            self.listen(kind: "plain", generation: self.generation)
            if self.tlsPort != nil { self.listen(kind: "tls", generation: self.generation) }
        }
    }

    /// Replaces the listeners with new ones. While the app is suspended (device locked, app in the background) iOS
    /// defuncts its listening sockets (TN2277), and NWListener often still reports `.ready` afterwards but accepts
    /// nothing, so the app calls this whenever it returns to the foreground. Connected clients are left alone: theirs
    /// are defunct too and close themselves when their next read or write fails.
    func reopen() {
        queue.async {
            self.generation += 1
            let gen = self.generation
            let old = Array(self.listeners.values)
            for kind in self.listeners.keys { self.setState(kind, ready: false, error: nil) }
            self.listeners.removeAll()
            // Start the new listeners only once every old one has let go of its port (including any still closing
            // from an earlier reopen), or the bind fails with "address in use".
            if !old.isEmpty {
                self.pendingCloses += 1
                closeListeners(old, queue: self.queue) {
                    self.pendingCloses -= 1
                    guard self.pendingCloses == 0 else { return }
                    let waiting = self.afterClose
                    self.afterClose = []
                    waiting.forEach { $0() }
                }
            }
            let start = {
                guard gen == self.generation else { return }  // a later reopen has taken over
                self.listen(kind: "plain", generation: gen)
                if self.tlsPort != nil { self.listen(kind: "tls", generation: gen) }
                emit("server.reopened", ["port": Int(self.port), "tlsPort": self.tlsPort.map { Int($0) } ?? NSNull()])
            }
            if self.pendingCloses == 0 { start() } else { self.afterClose.append(start) }
        }
    }

    /// The pre-shared key both sides derive from the token: PBKDF2-HMAC-SHA256(password: token, salt:
    /// "IOSWebTestHarness", 200000 iterations, 32 bytes). The iterations make guessing a token from a captured
    /// handshake slow; the token must also be at least 16 characters (HarnessConfig).
    static func psk(token: String) -> Data {
        var key = [UInt8](repeating: 0, count: 32)
        let salt = [UInt8](pskIdentity.utf8)
        let password = [CChar](token.utf8CString.dropLast())
        _ = CCKeyDerivationPBKDF(CCPBKDFAlgorithm(kCCPBKDF2), password, password.count, salt, salt.count,
                                 CCPseudoRandomAlgorithm(kCCPRFHmacAlgSHA256), pskIterations, &key, key.count)
        return Data(key)
    }

    private func parameters(kind: String) -> NWParameters {
        let tcp = NWProtocolTCP.Options()
        tcp.noDelay = true
        let params: NWParameters
        if kind == "tls" {
            let tls = NWProtocolTLS.Options()
            let sec = tls.securityProtocolOptions
            let key = HarnessServer.psk(token: token)
            let keyData = key.withUnsafeBytes { DispatchData(bytes: $0) }
            let identity = Data(HarnessServer.pskIdentity.utf8).withUnsafeBytes { DispatchData(bytes: $0) }
            sec_protocol_options_add_pre_shared_key(sec, keyData as __DispatchData, identity as __DispatchData)
            sec_protocol_options_append_tls_ciphersuite(sec, tls_ciphersuite_t(rawValue: UInt16(TLS_PSK_WITH_AES_128_GCM_SHA256))!)
            sec_protocol_options_set_min_tls_protocol_version(sec, .TLSv12)
            sec_protocol_options_set_max_tls_protocol_version(sec, .TLSv12)
            params = NWParameters(tls: tls, tcp: tcp)
        } else {
            params = NWParameters(tls: nil, tcp: tcp)
        }
        params.allowLocalEndpointReuse = true
        return params
    }

    private func setState(_ kind: String, ready: Bool, error: String?) {
        lock.withLock { listenerState[kind] = (ready, error) }
    }

    private func listen(kind: String, generation gen: Int) {
        guard gen == generation else { return }  // superseded by reopen()
        let p = kind == "tls" ? (tlsPort ?? 0) : port
        guard p != 0, let nwPort = NWEndpoint.Port(rawValue: p) else { return }
        let l: NWListener
        do {
            l = try NWListener(using: parameters(kind: kind), on: nwPort)
        } catch {
            setState(kind, ready: false, error: "\(kind) port \(p): \(error.localizedDescription)")
            emit("server.error", ["message": error.localizedDescription, "port": Int(p)])
            queue.asyncAfter(deadline: .now() + 2) { self.listen(kind: kind, generation: gen) }
            return
        }
        l.newConnectionHandler = { [weak self] conn in self?.accept(conn, tls: kind == "tls") }
        l.stateUpdateHandler = { [weak self, weak l] state in
            guard let self else { return }
            switch state {
            case .ready:
                self.setState(kind, ready: true, error: nil)
            case .failed(let error):
                self.setState(kind, ready: false, error: "\(kind) port \(p): \(error.localizedDescription)")
                emit("server.error", ["message": error.localizedDescription, "port": Int(p)])
                // Drop the handlers so the failed listener is released, then retry with a new one.
                l?.stateUpdateHandler = nil
                l?.newConnectionHandler = nil
                l?.cancel()
                self.queue.asyncAfter(deadline: .now() + 2) { self.listen(kind: kind, generation: gen) }
            case .cancelled:
                self.setState(kind, ready: false, error: nil)
            default:
                break
            }
        }
        listeners[kind] = l
        l.start(queue: queue)
    }

    private func accept(_ conn: NWConnection, tls: Bool) {
        // The plain port serves loopback only: usbmuxd delivers USB connections there. Network clients must use TLS.
        if !tls && !Client.isLoopback(conn.endpoint) {
            conn.cancel()
            return
        }
        let admitted: Bool = lock.withLock {
            clients.values.filter { $0.isTLS == tls }.count < (tls ? HarnessServer.maxTLSClients : HarnessServer.maxLoopbackClients)
        }
        guard admitted else {
            conn.cancel()
            return
        }
        let client = Client(connection: conn, server: self, queue: queue, isTLS: tls)
        lock.withLock { clients[client.id] = client }
        client.start()
    }

    func clientReady(_ client: Client) {
        emit("client.connected", ["client": client.name, "address": client.address, "tls": client.isTLS,
                                  "count": clientCount])
    }

    func clientClosed(_ client: Client) {
        let removed: Bool = lock.withLock { clients.removeValue(forKey: client.id) != nil }
        Router.shared.cancelRequests(of: client)
        if removed {
            emit("client.disconnected", ["client": client.name, "address": client.address, "count": clientCount])
        }
    }

    private func broadcast(_ entry: EventLog.Entry) {
        let targets = lock.withLock { Array(clients.values) }
        for c in targets where c.receivesEvents { c.send(entry.line) }
    }

    /// One complete request line from a client (called on the server queue). `first`: the client's first line, at
    /// which its live event stream begins (after hello's replay, if it asks for one).
    func handleLine(_ line: Data, from client: Client, first: Bool) {
        let parsed = try? JSONSerialization.jsonObject(with: line, options: [.fragmentsAllowed])
        let obj = parsed as? [String: Any]
        if first {
            var replay = 0
            if obj?["cmd"] as? String == "hello", let args = obj?["args"] as? [String: Any],
               let n = args["replayEvents"] as? NSNumber, CFGetTypeID(n) != CFBooleanGetTypeID(), n.doubleValue.isFinite {
                replay = Int(max(0, min(n.doubleValue, 10_000)))  // sent under the event lock: keep it short
            }
            client.goLive(replay: replay)
        }
        guard let obj else {
            client.send(errorLine(id: NSNull(), "bad_request", "line is not a JSON object"))
            return
        }
        let id = obj["id"] ?? NSNull()
        guard let cmd = obj["cmd"] as? String, !cmd.isEmpty else {
            client.send(errorLine(id: id, "bad_request", "missing 'cmd'"))
            return
        }
        var argsDict: [String: Any] = [:]
        if let a = obj["args"], !(a is NSNull) {
            guard let d = a as? [String: Any] else {
                client.send(errorLine(id: id, "bad_request", "'args' must be an object"))
                return
            }
            argsDict = d
        }
        let reply = Reply(id: id, cmd: cmd) { [weak client] data in client?.send(data) }
        Router.shared.dispatch(cmd: cmd, args: Args(argsDict), reply: reply, client: client, bytes: line.count)
    }

    private func errorLine(id: Any, _ code: String, _ message: String) -> Data {
        JSON.line(["id": id, "ok": false, "error": ["code": code, "message": message]])
    }
}

/// Cancels `listeners` and calls `then` on `queue` once all have reached `.cancelled` (so their ports are free), or
/// after a second if one never reports it. Their own handlers are replaced, so they report nothing else.
func closeListeners(_ listeners: [NWListener], queue: DispatchQueue, then: @escaping () -> Void) {
    var remaining = listeners.count
    var finished = false
    let finish = {
        guard !finished else { return }
        finished = true
        then()
    }
    guard remaining > 0 else { return finish() }
    for l in listeners {
        l.newConnectionHandler = nil
        l.stateUpdateHandler = { state in
            guard case .cancelled = state else { return }
            remaining -= 1
            if remaining == 0 { finish() }
        }
        l.cancel()
    }
    queue.asyncAfter(deadline: .now() + 1, execute: finish)
}
