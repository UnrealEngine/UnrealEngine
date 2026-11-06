import UIKit
import WebKit
import Darwin

/// Owns the single WKWebView and everything about it: creation, navigation and its waiters, the bridge's
/// messages, termination. Main thread only.
@MainActor
final class WebHost: NSObject {
    static let shared = WebHost()

    weak var viewController: RootViewController?
    private(set) var webView: WKWebView?
    private(set) var options = WebViewOptions()
    private(set) var processAlive = false
    private(set) var terminations = 0
    private var lastNavigation: [String: Any]?
    private var lastFinish: Date?
    private var lastAutoReload: Date?

    private final class NavWaiter {
        let navigation: WKNavigation
        let reply: Reply
        let done: (HarnessError?) -> Void
        init(_ n: WKNavigation, _ r: Reply, _ d: @escaping (HarnessError?) -> Void) { navigation = n; reply = r; done = d }
    }
    private var navStarts: [ObjectIdentifier: Date] = [:]
    private var navWaiters: [ObjectIdentifier: NavWaiter] = [:]

    /// Replies that depend on the page; failed with `content_process_terminated` when it dies.
    private var pageReplies: [Reply] = []

    // Console and page.message history for `waitFor`, and the last 50 console entries for termination reports.
    enum EntryKind { case console, message }
    struct PageEntry {
        let index: Int
        let kind: EntryKind
        let text: String
        let payload: Any?
        /// performance.timeOrigin of the document that produced it (ms since 1970).
        let docOrigin: Double
        let mainFrame: Bool
    }

    /// A console/message waitFor in progress. Matches are collected from the start of the navigation (so none is lost
    /// to history trimming); once the navigation finishes and the new document's timeOrigin is known, only a match
    /// from exactly that main-frame document counts.
    private final class EntryWait {
        let match: (PageEntry) -> Bool
        var candidates: [PageEntry] = []
        var target: Double?
        var onMatch: (() -> Void)?
        init(match: @escaping (PageEntry) -> Bool) { self.match = match }

        func accepts(_ e: PageEntry) -> Bool { target.map { e.docOrigin == $0 } ?? false }
    }
    private var nextEntryIndex = 0
    private var entryWatchers: [UUID: (PageEntry) -> Bool] = [:]
    private var lastConsole: [[String: Any]] = []
    private(set) var lastConsoleLine = ""

    private let bridge = BridgeHandler()
    let downloads = DownloadManager()
    var transfers: [String: PageTransfer] = [:]

    var stateDescription: String {
        guard let wv = webView else { return "none" }
        if !processAlive { return "terminated" }
        if wv.isLoading { return "loading \(Int(wv.estimatedProgress * 100))%" }
        return "loaded"
    }

    // MARK: Lifecycle

    func create(_ o: WebViewOptions) {
        if webView != nil { destroy(reason: "replaced") }
        bridge.host = self
        let config = WebViewConfig.make(o, handler: bridge)
        let frame = viewController?.view.bounds ?? UIScreen.main.bounds
        let wv = WKWebView(frame: frame, configuration: config)
        wv.isInspectable = o.inspectable
        if let ua = o.customUserAgent, !ua.isEmpty { wv.customUserAgent = ua }
        wv.navigationDelegate = self
        wv.uiDelegate = self
        wv.allowsBackForwardNavigationGestures = false
        wv.allowsLinkPreview = false
        wv.scrollView.contentInsetAdjustmentBehavior = .never
        wv.backgroundColor = .black
        options = o
        webView = wv
        processAlive = true
        lastNavigation = nil
        lastFinish = nil
        viewController?.install(webView: wv, fullscreen: o.layout == "fullscreen")
        lastWebContentMemory = nil
        startMemorySampling()
        emit("webview.created", ["options": o.dict])
    }

    func destroy(reason: String = "destroyed") {
        guard let wv = webView else { return }
        failPageReplies(.internal("web view \(reason)"))
        cancelTransfers(.internal("web view \(reason)"))
        wv.stopLoading()
        wv.navigationDelegate = nil
        wv.uiDelegate = nil
        wv.configuration.userContentController.removeAllScriptMessageHandlers()
        viewController?.removeWebView()
        webView = nil
        processAlive = false
        navStarts.removeAll()
        emit("webview.destroyed", ["options": options.dict, "reason": reason])
    }

    func requireWebView() throws -> WKWebView {
        guard let wv = webView else { throw HarnessError.noWebView }
        return wv
    }

    // MARK: Describe and measure

    func describe(_ completion: @escaping ([String: Any]?) -> Void) {
        guard let wv = webView else {
            completion(nil)
            return
        }
        // Read when the measurement is back, from the same web view (if it was replaced, describe the new one).
        measure { [weak self] css, dpr in
            guard let self else { return }
            if self.webView !== wv {
                self.describe(completion)
                return
            }
            let options = self.options.dict
            let processAlive = self.processAlive
            let lastNavigation = self.lastNavigation
            let terminations = self.terminations
            completion([
                "url": wv.url?.absoluteString as Any,
                "title": wv.title as Any,
                "isLoading": wv.isLoading,
                "estimatedProgress": wv.estimatedProgress,
                "canGoBack": wv.canGoBack,
                "canGoForward": wv.canGoForward,
                "cssSize": ["width": css.width, "height": css.height],
                "devicePixelRatio": dpr,
                "options": options,
                "processAlive": processAlive,
                "lastNavigation": lastNavigation as Any,
                "terminations": terminations,
                "processId": WebHost.processId(wv) as Any,
            ])
        }
    }

    /// The page's CSS viewport and devicePixelRatio, falling back to the view's size in points if the page
    /// does not answer within a second (busy main thread, dead process).
    func measure(_ completion: @escaping (CGSize, Double) -> Void) {
        let fallbackSize = webView?.bounds.size ?? .zero
        let fallbackScale = Double(viewController?.view.window?.screen.scale ?? UIScreen.main.scale)
        guard let wv = webView, processAlive else {
            completion(fallbackSize, fallbackScale)
            return
        }
        var finished = false
        wv.evaluateJavaScript("[window.innerWidth, window.innerHeight, window.devicePixelRatio]") { result, _ in
            MainActor.assumeIsolated {
                if finished { return }
                finished = true
                if let a = result as? [NSNumber], a.count == 3 {
                    completion(CGSize(width: a[0].doubleValue, height: a[1].doubleValue), a[2].doubleValue)
                } else {
                    completion(fallbackSize, fallbackScale)
                }
            }
        }
        DispatchQueue.main.asyncAfter(deadline: .now() + 1) {
            if finished { return }
            finished = true
            completion(fallbackSize, fallbackScale)
        }
    }

    // MARK: Web content process memory

    private typealias ProcPidRusage = @convention(c) (Int32, Int32, UnsafeMutableRawPointer) -> Int32
    /// proc_pid_rusage from libsystem (in the iOS runtime, not declared in the iOS SDK headers).
    private static let procPidRusage: ProcPidRusage? = {
        guard let sym = dlsym(UnsafeMutableRawPointer(bitPattern: -2), "proc_pid_rusage") else { return nil }  // RTLD_DEFAULT
        return unsafeBitCast(sym, to: ProcPidRusage.self)
    }()

    /// Memory of a process from proc_pid_rusage: the physical footprint (what iOS's memory limit counts), resident
    /// size and the peak footprint. Values in bytes; `error` if the system does not allow reading that process.
    static func processMemory(pid: Int) -> [String: Any] {
        guard let call = procPidRusage else { return ["pid": pid, "error": "proc_pid_rusage is not available"] }
        var info = rusage_info_v4()
        let r = withUnsafeMutableBytes(of: &info) { call(Int32(pid), RUSAGE_INFO_V4, $0.baseAddress!) }
        guard r == 0 else { return ["pid": pid, "error": String(cString: strerror(errno))] }
        return ["pid": pid, "physFootprint": info.ri_phys_footprint, "residentSize": info.ri_resident_size,
                "lifetimeMaxPhysFootprint": info.ri_lifetime_max_phys_footprint]
    }

    /// The web content process's memory now (nil without a web view or a known process id).
    func webContentMemory() -> [String: Any]? {
        guard let wv = webView, let pid = WebHost.processId(wv) else { return nil }
        return WebHost.processMemory(pid: pid)
    }

    /// Sampled every 2 s while a web view exists, so a termination report can say how large the page was just before.
    private(set) var lastWebContentMemory: [String: Any]?
    private var memoryTimer: Timer?

    func startMemorySampling() {
        memoryTimer?.invalidate()
        memoryTimer = Timer.scheduledTimer(withTimeInterval: 2, repeats: true) { _ in
            MainActor.assumeIsolated {
                let host = WebHost.shared
                guard host.processAlive, var m = host.webContentMemory(), m["error"] == nil else { return }
                m["sampledAt"] = Date().timeIntervalSince1970
                host.lastWebContentMemory = m
            }
        }
    }

    /// The web content process id (WebKit SPI; for diagnostics and tests). nil if WebKit no longer provides it.
    static func processId(_ wv: WKWebView) -> Int? {
        let sel = NSSelectorFromString("_webProcessIdentifier")
        guard wv.responds(to: sel), let n = wv.value(forKey: "_webProcessIdentifier") as? NSNumber, n.intValue > 0 else {
            return nil
        }
        return n.intValue
    }

    func reportResized() {
        guard webView != nil else { return }
        measure { css, dpr in
            emit("webview.resized", ["cssSize": ["width": css.width, "height": css.height], "devicePixelRatio": dpr])
        }
    }

    // MARK: Page-dependent replies

    func track(_ reply: Reply) {
        pageReplies.removeAll { $0.isDone }
        pageReplies.append(reply)
    }

    private func failPageReplies(_ error: HarnessError) {
        let r = pageReplies
        pageReplies = []
        navWaiters.removeAll()
        entryWatchers.removeAll()
        r.forEach { $0.fail(error) }
    }

    // MARK: Navigation

    enum WaitCondition {
        case console(String)
        case message(Any)
        case js(String, Double)

        init(_ d: [String: Any]) throws {
            if let s = d["console"] as? String {
                self = .console(s)
            } else if let m = d["message"], !(m is NSNull) {
                self = .message(m)
            } else if let js = d["js"] as? String {
                let poll = (d["pollMs"] as? NSNumber).flatMap { CFGetTypeID($0) == CFBooleanGetTypeID() ? nil : $0.doubleValue } ?? 250
                guard poll.isFinite else { throw HarnessError.badRequest("pollMs must be a number") }
                self = .js(js, min(60_000, max(10, poll)))
            } else {
                throw HarnessError.badRequest("waitFor needs 'console', 'message' or 'js'")
            }
        }
    }

    /// Starts a navigation with `start` and replies when it finishes (and `waitFor` is met), fails, or times out.
    func navigate(reply: Reply, waitFor: WaitCondition?, success: (([String: Any]) -> Void)? = nil,
                  start: (WKWebView) -> WKNavigation?) throws {
        let succeed = success ?? { reply.ok($0) }
        let wv = try requireWebView()
        let t0 = Date()
        // Entries from the document being navigated away from can still arrive during the navigation; the new
        // document's timeOrigin is after this moment, the old one's before it.
        let minOrigin = t0.timeIntervalSince1970 * 1000
        guard let nav = start(wv) else {
            throw HarnessError.badRequest("nothing to navigate to")
        }
        track(reply)
        let entryWait = waitFor.flatMap { startEntryWait($0, minOrigin: minOrigin, reply: reply) }
        navWaiters = navWaiters.filter { !$0.value.reply.isDone }
        navWaiters[ObjectIdentifier(nav)] = NavWaiter(nav, reply) { [weak self] error in
            guard let self else { return }
            if let error {
                reply.fail(error)
                return
            }
            let loadMs = Int(Date().timeIntervalSince(t0) * 1000)
            let tw = Date()
            let done = { succeed(self.navResult(ms: loadMs, waited: Int(Date().timeIntervalSince(tw) * 1000))) }
            if let entryWait {
                self.resolveEntryWait(entryWait, reply: reply, done: done)
            } else if case .js(let expr, let pollMs)? = waitFor {
                // Poll only the document this navigation loaded: learn its timeOrigin first.
                wv.evaluateJavaScript("performance.timeOrigin") { result, _ in
                    MainActor.assumeIsolated {
                        let origin = (result as? NSNumber)?.doubleValue
                        self.poll(expr, pollMs: pollMs, origin: origin, reply: reply, done: done)
                    }
                }
            } else {
                done()
            }
        }
    }

    /// Starts collecting console/message matches for a navigation's waitFor (nil for a js condition).
    private func startEntryWait(_ condition: WaitCondition, minOrigin: Double, reply: Reply) -> EntryWait? {
        let match: (PageEntry) -> Bool
        switch condition {
        case .console(let sub): match = { $0.kind == .console && $0.text.contains(sub) }
        case .message(let pattern): match = { $0.kind == .message && WebHost.subsetMatches(pattern, $0.payload) }
        case .js: return nil
        }
        let w = EntryWait { e in e.mainFrame && e.docOrigin >= minOrigin && match(e) }
        let id = UUID()
        entryWatchers[id] = { e in
            if reply.isDone { return true }
            guard w.match(e) else { return false }
            if let onMatch = w.onMatch, w.accepts(e) {
                onMatch()
                return true
            }
            if w.candidates.count < 1000 { w.candidates.append(e) }
            return false
        }
        // Remove the watcher when the command ends any other way (timeout, termination), not only on the next entry.
        reply.onFinish { [weak self] in
            DispatchQueue.main.async { MainActor.assumeIsolated { _ = self?.entryWatchers.removeValue(forKey: id) } }
        }
        return w
    }

    /// The navigation finished: learn the new document's timeOrigin, then finish on a match from it.
    private func resolveEntryWait(_ w: EntryWait, reply: Reply, done: @escaping () -> Void) {
        guard let wv = webView else { return }
        wv.evaluateJavaScript("performance.timeOrigin") { result, _ in
            MainActor.assumeIsolated {
                if reply.isDone { return }
                guard let n = result as? NSNumber else {
                    // Cannot tell which document loaded, so cannot tell whose events count.
                    reply.fail(.internal("waitFor: could not identify the loaded page (performance.timeOrigin)"))
                    return
                }
                w.target = n.doubleValue
                if w.candidates.contains(where: { w.accepts($0) }) {
                    done()
                } else {
                    w.onMatch = done
                }
            }
        }
    }

    private func navResult(ms: Int, waited: Int) -> [String: Any] {
        ["url": webView?.url?.absoluteString as Any, "title": webView?.title as Any, "ms": ms, "waited": waited]
    }

    typealias Loader = (WKWebView) -> WKNavigation?

    /// Validates a webview.load URL and returns what starts the navigation. Separate from `load` so webview.create
    /// can reject a bad URL before it replaces the current web view.
    func loader(for urlString: String, cachePolicy: String?) throws -> Loader {
        if urlString.hasPrefix("documents:") {
            let rel = String(urlString.dropFirst("documents:".count))
            let file = try Paths.resolve(rel)
            guard FileManager.default.fileExists(atPath: file.path) else { throw HarnessError.notFound("Documents/\(rel) does not exist") }
            return { wv in wv.loadFileURL(file, allowingReadAccessTo: file.deletingLastPathComponent()) }
        }
        guard let url = URL(string: urlString), let scheme = url.scheme?.lowercased(),
              ["http", "https", "about", "data", "file", "blob"].contains(scheme) else {
            throw HarnessError.badRequest("'\(urlString)' is not an http(s)://, about: or documents: URL")
        }
        var request = URLRequest(url: url)
        switch cachePolicy ?? "default" {
        case "default": request.cachePolicy = .useProtocolCachePolicy
        case "reloadIgnoringCache": request.cachePolicy = .reloadIgnoringLocalAndRemoteCacheData
        case "returnCacheElseLoad": request.cachePolicy = .returnCacheDataElseLoad
        default: throw HarnessError.badRequest("cachePolicy must be default, reloadIgnoringCache or returnCacheElseLoad")
        }
        return { wv in wv.load(request) }
    }

    func load(_ urlString: String, cachePolicy: String?, waitFor: WaitCondition?, reply: Reply,
              success: (([String: Any]) -> Void)? = nil) throws {
        let start = try loader(for: urlString, cachePolicy: cachePolicy)
        try navigate(reply: reply, waitFor: waitFor, success: success, start: start)
    }

    /// Reload, whether or not the content process is alive.
    func reload(ignoreCache: Bool, reply: Reply) throws {
        try navigate(reply: reply, waitFor: nil) { wv in
            if let n = ignoreCache ? wv.reloadFromOrigin() : wv.reload() { return n }
            if let url = wv.url ?? lastNavigationURL { return wv.load(URLRequest(url: url)) }
            return nil
        }
    }

    private var lastNavigationURL: URL? {
        (lastNavigation?["url"] as? String).flatMap { URL(string: $0) }
    }

    // MARK: waitFor

    private func poll(_ expr: String, pollMs: Double, origin: Double?, reply: Reply, done: @escaping () -> Void) {
        guard !reply.isDone, let wv = webView else { return }
        let js = "let v; try { v = !!(\(expr)\n); } catch (e) { v = false; } return [performance.timeOrigin, v];"
        wv.callAsyncJavaScript(js, arguments: [:], in: nil, in: .page) { [weak self] result in
            MainActor.assumeIsolated {
                if reply.isDone { return }
                switch result {
                case .success(let v):
                    if let a = v as? [Any], a.count == 2 {
                        if let origin, let now = (a[0] as? NSNumber)?.doubleValue, now != origin {
                            // Another document has replaced the one this navigation loaded.
                            reply.fail("navigation_failed", "the page navigated away while waiting for the condition")
                            return
                        }
                        if (a[1] as? NSNumber)?.boolValue == true {
                            done()
                            return
                        }
                    }
                case .failure(let e):
                    // Runtime errors are caught inside the script, so an exception here means the expression does
                    // not parse: report it instead of polling until the timeout. Other failures (page navigating,
                    // process restarting) are retried.
                    let mapped = WebHost.mapJSError(e)
                    if mapped.code == "js_exception" {
                        reply.fail(HarnessError("js_exception", "waitFor js: \(mapped.message)", details: mapped.details))
                        return
                    }
                }
                DispatchQueue.main.asyncAfter(deadline: .now() + pollMs / 1000) {
                    self?.poll(expr, pollMs: pollMs, origin: origin, reply: reply, done: done)
                }
            }
        }
    }


    static func subsetMatches(_ pattern: Any, _ value: Any?) -> Bool {
        if let pd = pattern as? [String: Any] {
            guard let vd = value as? [String: Any] else { return false }
            return pd.allSatisfy { k, pv in subsetMatches(pv, vd[k]) }
        }
        if let pa = pattern as? [Any] {
            guard let va = value as? [Any], va.count == pa.count else { return false }
            return zip(pa, va).allSatisfy { subsetMatches($0, $1) }
        }
        // A null in the pattern matches an explicit null only, not a missing key.
        if pattern is NSNull { return value is NSNull }
        guard let value else { return false }
        // JSON true/false and numbers are all NSNumber: 1 must not match true.
        if let pn = pattern as? NSNumber, let vn = value as? NSNumber,
           (CFGetTypeID(pn) == CFBooleanGetTypeID()) != (CFGetTypeID(vn) == CFBooleanGetTypeID()) {
            return false
        }
        return (pattern as AnyObject).isEqual(value)
    }

    private func record(_ kind: EntryKind, text: String, payload: Any?, docOrigin: Double, mainFrame: Bool) {
        // Not kept: waitFor collects what it needs from the start of its navigation (EntryWait).
        let e = PageEntry(index: nextEntryIndex, kind: kind, text: text, payload: payload, docOrigin: docOrigin,
                          mainFrame: mainFrame)
        nextEntryIndex += 1
        if !entryWatchers.isEmpty {
            for (id, w) in entryWatchers where w(e) { entryWatchers.removeValue(forKey: id) }
        }
    }

    private func remember(_ consoleData: [String: Any]) {
        lastConsole.append(consoleData)
        if lastConsole.count > 50 { lastConsole.removeFirst(lastConsole.count - 50) }
    }

    // MARK: JavaScript

    /// Runs `body` (an async function body) in the page world and calls `completion` with its value.
    func callAsync(_ body: String, arguments: [String: Any] = [:], world: WKContentWorld? = nil, reply: Reply,
                   completion: @escaping (Any?) -> Void) throws {
        let wv = try requireWebView()
        track(reply)
        wv.callAsyncJavaScript(body, arguments: arguments, in: nil, in: world ?? .page) { result in
            MainActor.assumeIsolated {
                if reply.isDone { return }
                switch result {
                case .success(let v): completion(v)
                case .failure(let e): reply.fail(WebHost.mapJSError(e))
                }
            }
        }
    }

    /// Calls `window.__harnessBridge.<call>` with `arguments` as locals; the bridge returns `{ok:false, code, message}`
    /// on failure.
    func callBridge(_ call: String, arguments: [String: Any], reply: Reply,
                    completion: @escaping ([String: Any]) -> Void) throws {
        let body = """
        const b = window.__harnessBridge;
        if (!b) return { ok: false, code: 'unsupported', message: 'the harness bridge is not present in this page (is it loaded?)' };
        return await b.\(call);
        """
        try callAsync(body, arguments: arguments, reply: reply) { value in
            guard let d = value as? [String: Any] else {
                reply.fail(.internal("unexpected bridge result"))
                return
            }
            if let ok = d["ok"] as? Bool, !ok {
                reply.fail(HarnessError(d["code"] as? String ?? "internal", d["message"] as? String ?? "bridge call failed"))
                return
            }
            completion(d)
        }
    }

    static func mapJSError(_ error: Error) -> HarnessError {
        let ns = error as NSError
        if ns.domain == WKError.errorDomain {
            switch WKError.Code(rawValue: ns.code) {
            case .javaScriptExceptionOccurred:
                var details: [String: Any] = [:]
                let message = ns.userInfo["WKJavaScriptExceptionMessage"] as? String ?? ns.localizedDescription
                details["message"] = message
                if let l = ns.userInfo["WKJavaScriptExceptionLineNumber"] { details["line"] = l }
                if let c = ns.userInfo["WKJavaScriptExceptionColumnNumber"] { details["column"] = c }
                if let u = ns.userInfo["WKJavaScriptExceptionSourceURL"] { details["sourceURL"] = "\(u)" }
                return HarnessError("js_exception", message, details: details)
            case .javaScriptResultTypeIsUnsupported:
                return HarnessError("not_serializable", "the script's result cannot be converted to JSON")
            case .webContentProcessTerminated:
                return .processTerminated
            case .javaScriptAppBoundDomain:
                return .unsupported("JavaScript cannot run in this page: it is not an app-bound domain (\(ns.localizedDescription))")
            default:
                break
            }
        }
        return .internal("\(ns.domain) \(ns.code): \(ns.localizedDescription)")
    }

    // MARK: Bridge messages

    func handleBridge(_ message: WKScriptMessage, replyHandler: @escaping (Any?, String?) -> Void) {
        guard message.webView === webView else {
            replyHandler(nil, "stale web view")
            return
        }
        guard let body = message.body as? [String: Any], let type = body["type"] as? String else {
            replyHandler(nil, "bad message")
            return
        }
        let frame = message.frameInfo.isMainFrame ? "main" : (message.frameInfo.request.url?.absoluteString ?? "subframe")
        switch type {
        case "batch":
            let origin = (body["origin"] as? NSNumber)?.doubleValue ?? 0
            // The bridge bounds its batches, but a page can post to the handler directly: bound them here too.
            let all = body["entries"] as? [[String: Any]] ?? []
            for e in all.prefix(WebHost.maxBatchEntries) { handleEntry(WebHost.bounded(e), frame: frame, docOrigin: origin) }
            if all.count > WebHost.maxBatchEntries {
                // Count what is dropped here, plus the bridge's own dropped markers among those entries.
                let rest = all.dropFirst(WebHost.maxBatchEntries)
                // Page-supplied numbers: clamp each and the sum (Int overflow would trap).
                let bridgeDropped = rest.filter { $0["kind"] as? String == "dropped" }.reduce(0) { sum, e in
                    let n = (e["count"] as? NSNumber)?.doubleValue ?? 0
                    return min(1_000_000_000, sum + Int(max(0, min(n.isFinite ? n : 0, 1_000_000_000))))
                }
                emit("console.dropped", ["count": rest.count + bridgeDropped, "frame": frame])
            }
            replyHandler(nil, nil)
        case "file.chunk":
            handleChunk(body, replyHandler: replyHandler)
        default:
            replyHandler(nil, "unknown message type \(type)")
        }
    }

    static let maxBatchEntries = 2000
    static let maxEntryText = 16 << 10
    static let maxEntryPayload = 256 << 10

    /// The longest prefix of `s` within `maxBytes` UTF-8 bytes, cut by Unicode scalar (so even a single huge grapheme
    /// cluster is cut).
    static func truncateUTF8(_ s: String, _ maxBytes: Int) -> String {
        var used = 0
        var scalars = String.UnicodeScalarView()
        for u in s.unicodeScalars {
            let n = String(u).utf8.count
            if used + n > maxBytes { break }
            used += n
            scalars.append(u)
        }
        return String(scalars)
    }

    /// Text fields truncated, an oversized payload replaced by a note of its size.
    static func bounded(_ e: [String: Any]) -> [String: Any] {
        var out = e
        for k in ["text", "message", "reason", "stack", "source"] {
            if let s = e[k] as? String, s.utf8.count > maxEntryText { out[k] = truncateUTF8(s, maxEntryText) + "…[truncated]" }
        }
        // The level is page-supplied too: only the known ones.
        if let level = e["level"] as? String, !["log", "info", "warn", "error", "debug"].contains(level) { out["level"] = "log" }
        if let p = e["payload"], !(p is NSNull) {
            let size = JSON.encode(p).count
            if size > maxEntryPayload { out["payload"] = ["truncated": true, "size": size] }
        }
        return out
    }

    private func handleEntry(_ e: [String: Any], frame: String, docOrigin: Double) {
        let pageTime = e["t"] ?? NSNull()
        let pageSeq = e["seq"] ?? NSNull()
        switch e["kind"] as? String ?? "" {
        case "console":
            let level = e["level"] as? String ?? "log"
            let text = e["text"] as? String ?? ""
            var d: [String: Any] = ["level": level, "text": text, "pageTime": pageTime, "frame": frame, "pageSeq": pageSeq]
            if let s = e["stack"] as? String { d["stack"] = s }
            emit("console", d)
            remember(d)
            lastConsoleLine = "[\(level)] \(text)"
            record(.console, text: text, payload: nil, docOrigin: docOrigin, mainFrame: frame == "main")
        case "error":
            let message = e["message"] as? String ?? ""
            let d: [String: Any] = ["message": message, "source": e["source"] ?? "", "line": e["line"] ?? 0,
                                    "column": e["column"] ?? 0, "stack": e["stack"] ?? NSNull(), "pageTime": pageTime,
                                    "frame": frame]
            emit("page.error", d)
            remember(["level": "error", "text": "[page.error] \(message)", "pageTime": pageTime, "frame": frame])
            lastConsoleLine = "[page.error] \(message)"
        case "rejection":
            let reason = e["reason"] as? String ?? ""
            emit("page.rejection", ["reason": reason, "stack": e["stack"] ?? NSNull(), "pageTime": pageTime, "frame": frame])
            remember(["level": "error", "text": "[page.rejection] \(reason)", "pageTime": pageTime, "frame": frame])
            lastConsoleLine = "[page.rejection] \(reason)"
        case "message":
            let payload = e["payload"] ?? NSNull()
            emit("page.message", ["payload": payload, "pageTime": pageTime, "frame": frame])
            record(.message, text: "", payload: payload, docOrigin: docOrigin, mainFrame: frame == "main")
        case "dropped":
            let n = (e["count"] as? NSNumber)?.doubleValue ?? 0
            emit("console.dropped", ["count": Int(max(0, min(n.isFinite ? n : 0, 1_000_000_000))), "frame": frame])
        default:
            break
        }
    }
}

// MARK: - WKNavigationDelegate

extension WebHost: WKNavigationDelegate {
    func webView(_ webView: WKWebView, didStartProvisionalNavigation navigation: WKNavigation!) {
        guard webView === self.webView else { return }
        if let navigation { navStarts[ObjectIdentifier(navigation)] = Date() }
        emit("nav.started", ["url": webView.url?.absoluteString as Any])
    }

    func webView(_ webView: WKWebView, didCommit navigation: WKNavigation!) {
        guard webView === self.webView else { return }
        processAlive = true
        cancelTransfers(.internal("the page navigated during the transfer"))
        emit("nav.committed", ["url": webView.url?.absoluteString as Any])
    }

    func webView(_ webView: WKWebView, didFinish navigation: WKNavigation!) {
        guard webView === self.webView else { return }
        let key = navigation.map { ObjectIdentifier($0) }
        let started = key.flatMap { navStarts.removeValue(forKey: $0) }
        let ms = started.map { Int(Date().timeIntervalSince($0) * 1000) } ?? 0
        let url = webView.url?.absoluteString ?? ""
        processAlive = true
        lastFinish = Date()
        lastNavigation = ["url": url, "finishedAt": Date().timeIntervalSince1970, "ms": ms]
        emit("nav.finished", ["url": url, "ms": ms])
        if let key, let w = navWaiters.removeValue(forKey: key) { w.done(nil) }
    }

    func webView(_ webView: WKWebView, didFail navigation: WKNavigation!, withError error: Error) {
        navigationFailed(webView, navigation, error, provisional: false)
    }

    func webView(_ webView: WKWebView, didFailProvisionalNavigation navigation: WKNavigation!, withError error: Error) {
        navigationFailed(webView, navigation, error, provisional: true)
    }

    private func navigationFailed(_ webView: WKWebView, _ navigation: WKNavigation?, _ error: Error, provisional: Bool) {
        guard webView === self.webView else { return }
        let ns = error as NSError
        let key = navigation.map { ObjectIdentifier($0) }
        if let key { navStarts.removeValue(forKey: key) }
        let url = (ns.userInfo[NSURLErrorFailingURLStringErrorKey] as? String)
            ?? (ns.userInfo[NSURLErrorFailingURLErrorKey] as? URL)?.absoluteString
            ?? webView.url?.absoluteString ?? ""
        let d: [String: Any] = ["url": url, "domain": ns.domain, "code": ns.code, "description": ns.localizedDescription,
                                "provisional": provisional]
        emit("nav.failed", d)
        if let key, let w = navWaiters.removeValue(forKey: key) {
            w.done(HarnessError("navigation_failed", ns.localizedDescription, details: d))
        }
    }

    func webView(_ webView: WKWebView, decidePolicyFor navigationAction: WKNavigationAction,
                 decisionHandler: @escaping (WKNavigationActionPolicy) -> Void) {
        decisionHandler(navigationAction.shouldPerformDownload ? .download : .allow)
    }

    func webView(_ webView: WKWebView, decidePolicyFor navigationResponse: WKNavigationResponse,
                 decisionHandler: @escaping (WKNavigationResponsePolicy) -> Void) {
        var attachment = false
        if let http = navigationResponse.response as? HTTPURLResponse,
           let cd = http.value(forHTTPHeaderField: "Content-Disposition") {
            attachment = cd.trimmingCharacters(in: .whitespaces).lowercased().hasPrefix("attachment")
        }
        decisionHandler(attachment || !navigationResponse.canShowMIMEType ? .download : .allow)
    }

    func webView(_ webView: WKWebView, navigationAction: WKNavigationAction, didBecome download: WKDownload) {
        downloads.adopt(download)
    }

    func webView(_ webView: WKWebView, navigationResponse: WKNavigationResponse, didBecome download: WKDownload) {
        downloads.adopt(download)
        // A main-frame load that turned into a download will not finish as a navigation: end its waiter.
        if navigationResponse.isForMainFrame {
            let waiters = navWaiters
            navWaiters.removeAll()
            let url = navigationResponse.response.url?.absoluteString ?? ""
            for w in waiters.values {
                w.done(HarnessError("navigation_failed", "the response became a download (see download.* events)",
                                    details: ["url": url, "download": true]))
            }
        }
    }

    func webView(_ webView: WKWebView, didReceive challenge: URLAuthenticationChallenge,
                 completionHandler: @escaping (URLSession.AuthChallengeDisposition, URLCredential?) -> Void) {
        if options.trustAllCertificates,
           challenge.protectionSpace.authenticationMethod == NSURLAuthenticationMethodServerTrust,
           let trust = challenge.protectionSpace.serverTrust {
            completionHandler(.useCredential, URLCredential(trust: trust))
            return
        }
        completionHandler(.performDefaultHandling, nil)
    }

    func webViewWebContentProcessDidTerminate(_ webView: WKWebView) {
        guard webView === self.webView else { return }
        terminations += 1
        processAlive = false
        let now = Date()
        let reload = options.autoReload && (lastAutoReload.map { now.timeIntervalSince($0) >= 60 } ?? true)
        emit("webview.terminated", [
            "time": now.timeIntervalSince1970,
            "url": webView.url?.absoluteString ?? (lastNavigation?["url"] ?? NSNull()),
            "secondsSinceLoad": lastFinish.map { now.timeIntervalSince($0) } as Any,
            "lastConsole": lastConsole,
            "memory": DeviceInfo.memory(),
            // The page's own process, as last sampled (it is gone now): usually the reason it was killed.
            "webContentMemory": lastWebContentMemory as Any,
            "terminations": terminations,
            "autoReload": reload,
        ], flushNow: true)
        failPageReplies(.processTerminated)
        cancelTransfers(.processTerminated)
        navStarts.removeAll()
        lastConsoleLine = "[terminated] web content process killed"
        if reload {
            lastAutoReload = now
            if webView.reload() == nil, let url = webView.url ?? lastNavigationURL {
                webView.load(URLRequest(url: url))
            }
        }
    }
}

// MARK: - WKUIDelegate

extension WebHost: WKUIDelegate {
    func webView(_ webView: WKWebView, createWebViewWith configuration: WKWebViewConfiguration,
                 for navigationAction: WKNavigationAction, windowFeatures: WKWindowFeatures) -> WKWebView? {
        // One web view only: open target=_blank / window.open in place.
        if navigationAction.targetFrame == nil { webView.load(navigationAction.request) }
        return nil
    }

    func webView(_ webView: WKWebView, runJavaScriptAlertPanelWithMessage message: String,
                 initiatedByFrame frame: WKFrameInfo, completionHandler: @escaping () -> Void) {
        emit("page.dialog", ["kind": "alert", "message": message])
        completionHandler()
    }

    func webView(_ webView: WKWebView, runJavaScriptConfirmPanelWithMessage message: String,
                 initiatedByFrame frame: WKFrameInfo, completionHandler: @escaping (Bool) -> Void) {
        emit("page.dialog", ["kind": "confirm", "message": message, "answer": true])
        completionHandler(true)
    }

    func webView(_ webView: WKWebView, runJavaScriptTextInputPanelWithPrompt prompt: String, defaultText: String?,
                 initiatedByFrame frame: WKFrameInfo, completionHandler: @escaping (String?) -> Void) {
        emit("page.dialog", ["kind": "prompt", "message": prompt, "answer": defaultText as Any])
        completionHandler(defaultText)
    }

    func webView(_ webView: WKWebView, requestDeviceOrientationAndMotionPermissionFor origin: WKSecurityOrigin,
                 initiatedByFrame frame: WKFrameInfo, decisionHandler: @escaping (WKPermissionDecision) -> Void) {
        decisionHandler(.grant)
    }
}

/// The `harness` script message handler. Holds the host weakly (the user content controller retains its handlers).
final class BridgeHandler: NSObject, WKScriptMessageHandlerWithReply {
    weak var host: WebHost?

    func userContentController(_ userContentController: WKUserContentController, didReceive message: WKScriptMessage,
                               replyHandler: @escaping (Any?, String?) -> Void) {
        MainActor.assumeIsolated {
            guard let host else {
                replyHandler(nil, "no host")
                return
            }
            host.handleBridge(message, replyHandler: replyHandler)
        }
    }
}
