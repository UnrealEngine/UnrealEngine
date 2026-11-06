import UIKit
import WebKit

/// Session, app, web view, JavaScript and static-server commands. Feature files register the rest.
@MainActor
enum Commands {
    static func registerAll() {
        let r = Router.shared
        registerSession(r)
        registerWebView(r)
        registerJS(r)
        registerStatic(r)
        DeviceInfo.register(r)
        Screenshot.register(r)
        Files.register(r)
        PageFiles.register(r)
        Input.register(r)
    }

    static var setFrameRequest = 0

    /// An array argument whose every element must be a string.
    static func strings(_ a: [Any], _ key: String) throws -> [String] {
        try a.map { v in
            guard let s = v as? String else { throw HarnessError.badRequest("'\(key)' must contain only strings") }
            return s
        }
    }

    // MARK: Session and app

    private static func registerSession(_ r: Router) {
        r.main("hello") { ctx in
            let client = ctx.client
            if let name = try ctx.args.string("client"), !name.isEmpty { client.name = name }
            // Authentication is the TLS handshake (network clients) or being on loopback; a "token" argument is
            // ignored. replayEvents is handled when the client's event stream starts (HarnessServer.handleLine).
            if let r = try ctx.args.int("replayEvents"), r < 0 { throw HarnessError.badRequest("replayEvents must be >= 0") }
            emit("client.hello", ["client": client.name, "address": client.address])
            WebHost.shared.describe { desc in
                let log = EventLog.shared.sessionRelativePath
                ctx.reply.ok([
                    "app": ["version": Harness.version, "build": Harness.build, "protocol": Harness.protocolVersion,
                            "bundleId": Bundle.main.bundleIdentifier ?? ""],
                    "port": Int(HarnessServer.shared.port),
                    "tlsPort": HarnessServer.shared.tlsPort.map { Int($0) } as Any,
                    "webview": desc as Any,
                    "lastSeq": EventLog.shared.lastSeq,
                    "sessionLog": log.isEmpty ? NSNull() as Any : log as Any,
                ])
            }
        }

        r.background("ping") { ctx in ctx.reply.ok(["t": Date().timeIntervalSince1970]) }

        r.background("events.get") { ctx in
            let since = try ctx.args.int("since") ?? 0
            let limit = max(1, try ctx.args.int("limit") ?? 1000)
            let types = try ctx.args.array("types").map { try Commands.strings($0, "types") }
            if let types, types.count > 100 { throw HarnessError.badRequest("at most 100 types") }
            let result = EventLog.shared.events(since: since, limit: limit, types: types)
            ctx.reply.ok(["events": result.events, "lastSeq": result.lastSeq])
        }

        r.background("events.clear") { ctx in
            guard ctx.reply.claim() else { return }  // timed out while queued: do not clear afterwards
            EventLog.shared.clear()
            ctx.reply.ok([String: Any](), claimed: true)
        }

        r.main("ui.overlay") { ctx in
            let visible = try ctx.args.bool("visible") ?? true
            guard let vc = WebHost.shared.viewController else { throw HarnessError.internal("no window to show the overlay in yet") }
            vc.overlayVisible = visible
            ctx.reply.ok(["visible": visible])
        }

        r.background("app.log") { ctx in
            let text = try ctx.args.requireString("text")
            let seq = EventLog.shared.emit("app.marker", ["text": text, "client": ctx.client.name])
            ctx.reply.ok(["seq": seq])
        }

        r.background("commands.list") { ctx in ctx.reply.ok(["commands": Router.shared.commandNames]) }
    }

    // MARK: Web view

    private static func registerWebView(_ r: Router) {
        r.main("webview.create") { ctx in
            let host = WebHost.shared
            let replace = try ctx.args.bool("replace") ?? true
            if host.webView != nil && !replace { throw HarnessError("webview_exists", "a web view exists and replace is false") }
            let options = try WebViewOptions(ctx.args)
            let url = try ctx.args.string("url")
            let wait = try ctx.args.dict("waitFor").map { try WebHost.WaitCondition($0) }
            // Validate everything before replacing the current web view, so a bad request changes nothing.
            let start = try url.map { try host.loader(for: $0, cachePolicy: try ctx.args.string("cachePolicy")) }
            host.create(options)
            guard let start else {
                let created = host.webView
                host.describe { desc in
                    // Describe the web view this request made, not a later replacement.
                    guard host.webView === created else {
                        ctx.reply.fail(.internal("superseded by a later webview.create"))
                        return
                    }
                    ctx.reply.ok(desc as Any)
                }
                return
            }
            // Reply with the description once the initial load is done (or failed).
            try host.navigate(reply: ctx.reply, waitFor: wait, success: { _ in
                host.describe { ctx.reply.ok($0 as Any) }
            }, start: start)
        }

        r.main("webview.memory") { ctx in
            let host = WebHost.shared
            _ = try host.requireWebView()
            var result: [String: Any] = [
                "app": DeviceInfo.memory(),  // this app's process (not the page)
                "webContent": host.webContentMemory() as Any,  // the page's process; may carry "error"
            ]
            guard host.processAlive else {
                result["page"] = NSNull()
                ctx.reply.ok(result)
                return
            }
            // What the page itself can see: its WebAssembly memories (tracked by the bridge).
            try host.callBridge("memory()", arguments: [:], reply: ctx.reply) { d in
                result["page"] = ["wasm": d["wasm"] ?? NSNull()]
                ctx.reply.ok(result)
            }
        }

        r.main("webview.describe") { ctx in
            _ = try WebHost.shared.requireWebView()
            WebHost.shared.describe { ctx.reply.ok($0 as Any) }
        }

        r.main("webview.destroy") { ctx in
            WebHost.shared.destroy()
            ctx.reply.ok()
        }

        r.main("webview.load") { ctx in
            let url = try ctx.args.requireString("url")
            let wait = try ctx.args.dict("waitFor").map { try WebHost.WaitCondition($0) }
            try WebHost.shared.load(url, cachePolicy: try ctx.args.string("cachePolicy"), waitFor: wait, reply: ctx.reply)
        }

        r.main("webview.reload") { ctx in
            try WebHost.shared.reload(ignoreCache: try ctx.args.bool("ignoreCache") ?? false, reply: ctx.reply)
        }

        r.main("webview.stop") { ctx in
            let wv = try WebHost.shared.requireWebView()
            wv.stopLoading()
            ctx.reply.ok(["url": wv.url?.absoluteString as Any, "title": wv.title as Any, "ms": 0, "waited": 0])
        }

        r.main("webview.back") { ctx in
            let wv = try WebHost.shared.requireWebView()
            guard wv.canGoBack else { throw HarnessError.badRequest("there is no page to go back to") }
            try WebHost.shared.navigate(reply: ctx.reply, waitFor: nil) { $0.goBack() }
        }

        r.main("webview.forward") { ctx in
            let wv = try WebHost.shared.requireWebView()
            guard wv.canGoForward else { throw HarnessError.badRequest("there is no page to go forward to") }
            try WebHost.shared.navigate(reply: ctx.reply, waitFor: nil) { $0.goForward() }
        }

        r.main("webview.setFrame") { ctx in
            _ = try WebHost.shared.requireWebView()
            guard let vc = WebHost.shared.viewController else { throw HarnessError.internal("no view controller") }
            let w = try ctx.args.double("width")
            let h = try ctx.args.double("height")
            if let w, w <= 0 { throw HarnessError.badRequest("width must be positive") }
            if let h, h <= 0 { throw HarnessError.badRequest("height must be positive") }
            vc.customWidth = w.map { CGFloat($0) }
            vc.customHeight = h.map { CGFloat($0) }
            vc.view.setNeedsLayout()
            vc.view.layoutIfNeeded()
            Commands.setFrameRequest += 1
            let request = Commands.setFrameRequest
            let wv = WebHost.shared.webView
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.15) {
                // A later setFrame (or another web view) has changed the layout since: these numbers are not ours.
                guard request == Commands.setFrameRequest, WebHost.shared.webView === wv else {
                    ctx.reply.fail(.internal("superseded by a later webview.setFrame or webview.create"))
                    return
                }
                WebHost.shared.measure { css, dpr in
                    guard request == Commands.setFrameRequest, WebHost.shared.webView === wv else {
                        ctx.reply.fail(.internal("superseded by a later webview.setFrame or webview.create"))
                        return
                    }
                    ctx.reply.ok(["cssSize": ["width": css.width, "height": css.height], "devicePixelRatio": dpr,
                                  "frame": WebHost.shared.webView?.frame ?? .zero])
                }
            }
        }

        r.main("webview.focus") { ctx in
            let wv = try WebHost.shared.requireWebView()
            let ok = wv.becomeFirstResponder()
            ctx.reply.ok(["focused": ok || wv.isFirstResponder])
        }

        r.main("webview.clearData") { ctx in
            let wv = try WebHost.shared.requireWebView()
            let names = try ctx.args.array("types").map { try Commands.strings($0, "types") } ?? ["all"]
            guard !names.isEmpty else { throw HarnessError.badRequest("types must not be empty") }
            var types = Set<String>()
            for n in names {
                switch n {
                case "all": types.formUnion(WKWebsiteDataStore.allWebsiteDataTypes())
                case "cache": types.formUnion([WKWebsiteDataTypeDiskCache, WKWebsiteDataTypeMemoryCache,
                                               WKWebsiteDataTypeFetchCache])
                case "cookies": types.insert(WKWebsiteDataTypeCookies)
                case "localStorage": types.formUnion([WKWebsiteDataTypeLocalStorage, WKWebsiteDataTypeSessionStorage])
                case "indexedDB": types.insert(WKWebsiteDataTypeIndexedDBDatabases)
                case "serviceWorkers": types.insert(WKWebsiteDataTypeServiceWorkerRegistrations)
                case "fileSystem": types.insert(WKWebsiteDataTypeFileSystem)
                default: throw HarnessError.badRequest("unknown data type '\(n)'")
                }
            }
            // Clearing cannot be stopped once started: start it only while holding the reply, so it never runs after
            // the client was told the command timed out.
            guard ctx.reply.claim() else { return }
            wv.configuration.websiteDataStore.removeData(ofTypes: types, modifiedSince: .distantPast) {
                ctx.reply.ok(["types": Array(types).sorted()], claimed: true)
            }
        }
    }

    // MARK: JavaScript

    private static func registerJS(_ r: Router) {
        r.main("js.eval") { ctx in
            let host = WebHost.shared
            let wv = try host.requireWebView()
            let script = try ctx.args.requireString("script")
            let useAwait = try ctx.args.bool("await") ?? true
            let jsArgs = try ctx.args.dict("args") ?? [:]
            let worldName = try ctx.args.string("world") ?? "page"
            guard worldName == "page" || worldName == "isolated" else { throw HarnessError.badRequest("world must be 'page' or 'isolated'") }
            let world: WKContentWorld = worldName == "page" ? .page : WebViewConfig.isolatedWorld

            func finish(_ value: Any?) {
                var lossy = false
                let v = JSON.sanitize(value, lossy: &lossy)
                ctx.reply.ok(["value": v, "lossy": lossy])
            }

            if useAwait {
                // The catch keeps the stack, which WebKit's own error does not carry. The marker key is random per
                // call, so a script's own result can never be mistaken for it.
                let marker = "__harnessJsError_" + UUID().uuidString.replacingOccurrences(of: "-", with: "")
                // The script is the body of its own async function, so a leading "use strict" applies and a
                // returned promise that rejects is caught here too (await), keeping its stack.
                let body = """
                try {
                return await (async function () {
                \(script)
                }).call(this);
                } catch (__harnessError) {
                  const e = __harnessError;
                  return { \(marker): {
                    message: e && e.message !== undefined ? String(e.message) : String(e),
                    name: e && e.name ? String(e.name) : null,
                    stack: e && e.stack ? String(e.stack) : null,
                    line: e && typeof e.line === 'number' ? e.line : null,
                    column: e && typeof e.column === 'number' ? e.column : null } };
                }
                """
                try host.callAsync(body, arguments: jsArgs, world: world, reply: ctx.reply) { value in
                    if let d = value as? [String: Any], d.count == 1, let e = d[marker] as? [String: Any] {
                        var details = e.filter { !($0.value is NSNull) }
                        let name = e["name"] as? String
                        let msg = e["message"] as? String ?? "exception"
                        details["message"] = msg
                        ctx.reply.fail(HarnessError("js_exception", name.map { "\($0): \(msg)" } ?? msg, details: details))
                        return
                    }
                    finish(value)
                }
            } else {
                host.track(ctx.reply)
                wv.evaluateJavaScript(script, in: nil, in: world) { result in
                    MainActor.assumeIsolated {
                        if ctx.reply.isDone { return }
                        switch result {
                        case .success(let v):
                            finish(v)
                        case .failure(let e):
                            let ns = e as NSError
                            if ns.domain == WKError.errorDomain && ns.code == WKError.Code.javaScriptResultTypeIsUnsupported.rawValue {
                                // undefined, functions, DOM nodes...
                                ctx.reply.ok(["value": NSNull(), "lossy": true])
                            } else {
                                ctx.reply.fail(WebHost.mapJSError(e))
                            }
                        }
                    }
                }
            }
        }

        r.main("js.addUserScript") { ctx in
            let wv = try WebHost.shared.requireWebView()
            let spec = try UserScriptSpec(ctx.args.raw)
            wv.configuration.userContentController.addUserScript(spec.script)
            ctx.reply.ok(["count": wv.configuration.userContentController.userScripts.count - 1])
        }

        r.main("js.clearUserScripts") { ctx in
            let wv = try WebHost.shared.requireWebView()
            let uc = wv.configuration.userContentController
            uc.removeAllUserScripts()
            uc.addUserScript(WebViewConfig.bridgeScript)
            ctx.reply.ok()
        }
    }

    // MARK: Static server

    private static func registerStatic(_ r: Router) {
        r.background("static.status") { ctx in ctx.reply.ok(StaticServer.shared.status()) }

        r.background("static.start") { ctx in
            let portValue = try ctx.args.int("port") ?? 8080
            guard let port = UInt16(exactly: portValue), port > 0 else { throw HarnessError.badRequest("bad port") }
            let root = try ctx.args.string("root") ?? "www"
            _ = try Paths.resolve(root)
            // Change anything (the root folder, the server) only while holding the reply: never after a timeout was
            // reported. StaticServer.start creates the root.
            guard ctx.reply.claim() else { return }
            StaticServer.shared.start(port: port, root: root) { error in
                if let error {
                    ctx.reply.fail(.internal("static server: \(error.localizedDescription)"), claimed: true)
                } else {
                    ctx.reply.ok(["port": Int(port), "root": root, "url": "http://localhost:\(port)/"], claimed: true)
                }
            }
        }

        r.background("static.stop") { ctx in
            guard ctx.reply.claim() else { return }  // timed out while queued: leave the server running
            StaticServer.shared.stop { ctx.reply.ok([String: Any](), claimed: true) }
        }
    }
}
