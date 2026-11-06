import Foundation
import WebKit

/// One extra user script (`userScripts` entry or `js.addUserScript`).
struct UserScriptSpec {
    var source: String
    var atStart: Bool
    var mainFrameOnly: Bool

    init(_ d: [String: Any]) throws {
        let a = Args(d)
        source = try a.requireString("source")
        let when = try a.string("injectionTime") ?? "start"
        guard when == "start" || when == "end" else { throw HarnessError.badRequest("injectionTime must be 'start' or 'end'") }
        atStart = when == "start"
        mainFrameOnly = try a.bool("mainFrameOnly") ?? true
    }

    @MainActor var script: WKUserScript {
        WKUserScript(source: source, injectionTime: atStart ? .atDocumentStart : .atDocumentEnd,
                     forMainFrameOnly: mainFrameOnly, in: .page)
    }

    var dict: [String: Any] {
        ["source": source.count > 200 ? String(source.prefix(200)) + "…" : source,
         "injectionTime": atStart ? "start" : "end", "mainFrameOnly": mainFrameOnly]
    }
}

/// `webview.create` options (Protocol.md lists them and their defaults).
struct WebViewOptions {
    var persistent = true
    var appBound = false
    var inspectable = true
    var contentMode = "mobile"
    var customUserAgent: String?
    var applicationNameForUserAgent: String?
    var layout = "safeArea"
    var trustAllCertificates = false
    var autoReload = false
    var userScripts: [UserScriptSpec] = []

    init() {}

    init(_ a: Args) throws {
        persistent = try a.bool("persistent") ?? true
        appBound = try a.bool("appBound") ?? false
        inspectable = try a.bool("inspectable") ?? true
        contentMode = try a.string("contentMode") ?? "mobile"
        guard contentMode == "mobile" || contentMode == "desktop" else {
            throw HarnessError.badRequest("contentMode must be 'mobile' or 'desktop'")
        }
        customUserAgent = try a.string("customUserAgent")
        applicationNameForUserAgent = try a.string("applicationNameForUserAgent")
        layout = try a.string("layout") ?? "safeArea"
        guard layout == "safeArea" || layout == "fullscreen" else {
            throw HarnessError.badRequest("layout must be 'safeArea' or 'fullscreen'")
        }
        trustAllCertificates = try a.bool("trustAllCertificates") ?? false
        autoReload = try a.bool("autoReload") ?? false
        userScripts = try (a.array("userScripts") ?? []).map { item in
            guard let d = item as? [String: Any] else { throw HarnessError.badRequest("userScripts entries must be objects") }
            return try UserScriptSpec(d)
        }
    }

    var dict: [String: Any] {
        ["persistent": persistent, "appBound": appBound, "inspectable": inspectable, "contentMode": contentMode,
         "customUserAgent": customUserAgent as Any, "applicationNameForUserAgent": applicationNameForUserAgent as Any,
         "layout": layout, "trustAllCertificates": trustAllCertificates, "autoReload": autoReload,
         "userScripts": userScripts.map { $0.dict }]
    }
}

@MainActor
enum WebViewConfig {
    static let bridgeSource: String = {
        guard let url = Bundle.main.url(forResource: "Bridge", withExtension: "js"),
              let s = try? String(contentsOf: url, encoding: .utf8) else {
            return "console.error('IOSWebTestHarness: Bridge.js missing from the app bundle');"
        }
        return s
    }()

    static var bridgeScript: WKUserScript {
        WKUserScript(source: bridgeSource, injectionTime: .atDocumentStart, forMainFrameOnly: false, in: .page)
    }

    static let isolatedWorld = WKContentWorld.world(name: "harness")

    static func make(_ o: WebViewOptions, handler: WKScriptMessageHandlerWithReply) -> WKWebViewConfiguration {
        let c = WKWebViewConfiguration()
        c.websiteDataStore = o.persistent ? .default() : .nonPersistent()
        c.mediaTypesRequiringUserActionForPlayback = []
        c.allowsInlineMediaPlayback = true
        c.limitsNavigationsToAppBoundDomains = o.appBound
        c.preferences.isElementFullscreenEnabled = true
        c.preferences.javaScriptCanOpenWindowsAutomatically = true
        c.defaultWebpagePreferences.preferredContentMode = o.contentMode == "desktop" ? .desktop : .mobile
        if let name = o.applicationNameForUserAgent, !name.isEmpty {
            let base = c.applicationNameForUserAgent ?? ""
            c.applicationNameForUserAgent = base.isEmpty ? name : base + " " + name
        }
        let uc = WKUserContentController()
        uc.addUserScript(bridgeScript)
        for s in o.userScripts { uc.addUserScript(s.script) }
        uc.addScriptMessageHandler(handler, contentWorld: .page, name: "harness")
        c.userContentController = uc
        return c
    }
}
