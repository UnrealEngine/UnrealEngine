import Foundation

/// `Documents/harness.json` (NativeApp.md, "Lifecycle"). Every field is optional.
struct HarnessConfig {
    var port: UInt16 = 7790
    /// The TLS-PSK port for network clients (bind "any"); default port + 1.
    var tlsPort: UInt16 = 7791
    var bind = "loopback"
    var token = ""
    var staticEnabled = true
    var staticPort: UInt16 = 8080
    var staticRoot = "www"
    var autoloadURL: String?
    var autoloadWebview: [String: Any] = [:]
    var eventLogLimit = 20000
    /// "none", "loaded" or an error message, for the status screen.
    var source = "none"
    var warnings: [String] = []

    var bindAny: Bool { bind == "any" }

    static func load() -> HarnessConfig {
        var c = HarnessConfig()
        let url = Paths.documents.appendingPathComponent("harness.json")
        guard let data = try? Data(contentsOf: url) else { return c }
        guard let obj = (try? JSONSerialization.jsonObject(with: data)) as? [String: Any] else {
            c.source = "harness.json is not a JSON object; using defaults"
            c.warnings.append(c.source)
            return c
        }
        c.source = "loaded"
        // JSON true/false bridge to NSNumber too: only real numbers count, and port 0 is not a port.
        func number(_ v: Any?) -> Double? {
            guard let n = v as? NSNumber, CFGetTypeID(n) != CFBooleanGetTypeID(), n.doubleValue.isFinite else { return nil }
            return n.doubleValue
        }
        func port(_ v: Any?, _ key: String) -> UInt16? {
            guard v != nil else { return nil }
            guard let d = number(v), let p = UInt16(exactly: d), p > 0 else {
                c.warnings.append("\(key) must be a port number 1-65535; using the default")
                return nil
            }
            return p
        }
        if let v = port(obj["port"], "port") { c.port = v }
        c.tlsPort = c.port == UInt16.max ? c.port - 1 : c.port + 1
        if let v = port(obj["tlsPort"], "tlsPort") { c.tlsPort = v }
        if let b = obj["bind"] as? String {
            if b == "any" || b == "loopback" { c.bind = b } else { c.warnings.append("unknown bind '\(b)'; using loopback") }
        }
        if let t = obj["token"] as? String { c.token = t }
        if let s = obj["staticServer"] as? [String: Any] {
            if let e = s["enabled"] as? NSNumber, CFGetTypeID(e) == CFBooleanGetTypeID() { c.staticEnabled = e.boolValue }
            if let v = port(s["port"], "staticServer.port") { c.staticPort = v }
            if let r = s["root"] as? String { c.staticRoot = r }
        }
        if let a = obj["autoload"] as? [String: Any] {
            c.autoloadURL = a["url"] as? String
            c.autoloadWebview = a["webview"] as? [String: Any] ?? [:]
        }
        if let l = number(obj["eventLogLimit"]), l >= 1 {
            // The ring buffer is allocated up front: cap it.
            c.eventLogLimit = Int(min(l, 1_000_000))
        }
        if c.bindAny && c.tlsPort == c.port {
            c.warnings.append("tlsPort must differ from port; network (TLS) access is off")
            c.bind = "loopback"
        }
        if c.bindAny && !c.token.isEmpty && c.token.count < 16 {
            c.warnings.append("bind 'any' needs a token of at least 16 characters; network (TLS) access is off")
            c.bind = "loopback"
        }
        if c.bindAny && c.token.isEmpty {
            c.warnings.append("bind 'any' requires a non-empty token; falling back to loopback")
            c.bind = "loopback"
        }
        return c
    }

    var summary: [String: Any] {
        ["port": Int(port), "tlsPort": bindAny ? Int(tlsPort) : NSNull(), "bind": bind, "tokenSet": !token.isEmpty,
         "staticServer": ["enabled": staticEnabled, "port": Int(staticPort), "root": staticRoot],
         "autoload": autoloadURL as Any, "eventLogLimit": eventLogLimit, "source": source, "warnings": warnings]
    }
}
