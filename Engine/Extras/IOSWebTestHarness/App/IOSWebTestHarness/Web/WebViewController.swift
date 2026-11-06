import UIKit
import WebKit

/// The only view controller: the status screen when there is no web view, the web view when there is,
/// and the optional status overlay on top.
@MainActor
final class RootViewController: UIViewController {
    private let statusView = UITextView()
    private let overlay = PaddedLabel()
    private(set) var webView: WKWebView?
    private var fullscreen = false
    /// `webview.setFrame`; nil components fill the available area.
    /// App-wide (not per controller): a controller created on a scene reconnect keeps the frame and the overlay.
    private static var sharedWidth: CGFloat?
    private static var sharedHeight: CGFloat?
    private static var overlayOn = false
    var customWidth: CGFloat? {
        get { Self.sharedWidth }
        set { Self.sharedWidth = newValue }
    }
    var customHeight: CGFloat? {
        get { Self.sharedHeight }
        set { Self.sharedHeight = newValue }
    }
    private var lastReportedSize: CGSize = .zero
    private var timer: Timer?
    private var transitionWaiters: [UUID: () -> Void] = [:]
    /// Set by `device.setOrientation` so the device's sensor does not rotate the page back.


    override var prefersStatusBarHidden: Bool { true }
    override var prefersHomeIndicatorAutoHidden: Bool { true }
    /// The lock lives in DeviceInfo (app-wide), so a controller created on a scene reconnect keeps it.
    override var supportedInterfaceOrientations: UIInterfaceOrientationMask { DeviceInfo.orientationLock ?? .all }
    override var preferredScreenEdgesDeferringSystemGestures: UIRectEdge { .all }

    override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = .black

        statusView.isEditable = false
        statusView.isSelectable = false
        statusView.backgroundColor = UIColor(white: 0.08, alpha: 1)
        statusView.textColor = UIColor(white: 0.92, alpha: 1)
        statusView.font = UIFont.monospacedSystemFont(ofSize: traitCollection.horizontalSizeClass == .regular ? 15 : 11,
                                                      weight: .regular)
        statusView.textContainerInset = UIEdgeInsets(top: 12, left: 10, bottom: 12, right: 10)
        view.addSubview(statusView)

        overlay.font = UIFont.monospacedSystemFont(ofSize: 10, weight: .regular)
        overlay.textColor = .white
        overlay.backgroundColor = UIColor(white: 0, alpha: 0.55)
        overlay.numberOfLines = 0
        overlay.layer.cornerRadius = 6
        overlay.layer.masksToBounds = true
        overlay.isUserInteractionEnabled = false
        overlay.isHidden = !Self.overlayOn
        view.addSubview(overlay)

        refresh()
        timer = Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { [weak self] t in
            MainActor.assumeIsolated {
                guard let self else {
                    t.invalidate()  // the controller is gone (scene replaced): stop the timer too
                    return
                }
                if UIApplication.shared.applicationState == .active { Harness.keepAwake() }
                self.refresh()
            }
        }
    }

    // MARK: Web view

    /// `resetFrame`: a new web view fills the area again; one moved to a new controller (scene reconnect) keeps its
    /// webview.setFrame size.
    func install(webView wv: WKWebView, fullscreen: Bool, resetFrame: Bool = true) {
        removeWebView()
        self.fullscreen = fullscreen
        webView = wv
        if resetFrame {
            customWidth = nil
            customHeight = nil
        }
        view.insertSubview(wv, belowSubview: overlay)
        statusView.isHidden = true
        lastReportedSize = .zero
        view.setNeedsLayout()
        view.layoutIfNeeded()
    }

    func removeWebView() {
        webView?.removeFromSuperview()
        webView = nil
        statusView.isHidden = false
        refresh()
    }

    var webArea: CGRect {
        fullscreen ? view.bounds : view.bounds.inset(by: view.safeAreaInsets)
    }

    override func viewDidLayoutSubviews() {
        super.viewDidLayoutSubviews()
        statusView.frame = view.bounds.inset(by: view.safeAreaInsets).offsetBy(dx: drift.x, dy: drift.y)
        if let wv = webView {
            let area = webArea
            let w = min(customWidth ?? area.width, area.width)
            let h = min(customHeight ?? area.height, area.height)
            let frame = CGRect(x: area.minX, y: area.minY, width: w, height: h).integral
            if wv.frame != frame { wv.frame = frame }
            if frame.size != lastReportedSize {
                lastReportedSize = frame.size
                // Let WebKit apply the new viewport before measuring it.
                DispatchQueue.main.asyncAfter(deadline: .now() + 0.1) { WebHost.shared.reportResized() }
            }
        }
        layoutOverlay()
    }

    override func viewWillTransition(to size: CGSize, with coordinator: UIViewControllerTransitionCoordinator) {
        super.viewWillTransition(to: size, with: coordinator)
        coordinator.animate(alongsideTransition: nil) { [weak self] _ in
            guard let self else { return }
            let w = self.transitionWaiters
            self.transitionWaiters = [:]
            w.values.forEach { $0() }
        }
    }

    /// Runs `f` once the next size transition (rotation) has completed. Returns an id for `cancelTransitionWaiter`.
    @discardableResult
    func onNextTransition(_ f: @escaping () -> Void) -> UUID {
        let id = UUID()
        transitionWaiters[id] = f
        return id
    }

    func cancelTransitionWaiter(_ id: UUID) {
        transitionWaiters.removeValue(forKey: id)
    }

    // MARK: Overlay and status

    var overlayVisible: Bool {
        get { !overlay.isHidden }
        set {
            Self.overlayOn = newValue
            overlay.isHidden = !newValue
            refresh()
        }
    }

    private func layoutOverlay() {
        guard !overlay.isHidden else { return }
        let maxWidth = min(view.bounds.width * 0.6, 360)
        let size = overlay.sizeThatFits(CGSize(width: maxWidth, height: .greatestFiniteMagnitude))
        let safe = view.bounds.inset(by: view.safeAreaInsets)
        overlay.frame = CGRect(x: safe.maxX - size.width - 6, y: safe.minY + 6, width: size.width, height: size.height)
    }

    func refresh() {
        let server = HarnessServer.shared
        let host = WebHost.shared
        if !overlay.isHidden {
            var last = host.lastConsoleLine.replacingOccurrences(of: "\n", with: " ")
            if last.count > 90 { last = String(last.prefix(90)) + "…" }
            overlay.text = "port \(server.port) · \(server.clientCount) client(s)\nweb view: \(host.stateDescription)\n\(last)"
            layoutOverlay()
        }
        guard webView == nil, !statusView.isHidden else { return }
        statusView.text = statusText()
        updateIdleLook()
    }

    // MARK: Idle (screen saving)

    /// After this long without a command, the status screen goes black with dark gray text and drifts slowly, so an
    /// always-on OLED screen does not burn in. The next command brings the normal look back.
    static let idleAfter: TimeInterval = 30
    private var idle = false
    private var drift = CGPoint.zero
    private var lastDrift = Date.distantPast

    private func updateIdleLook() {
        let nowIdle = Router.shared.secondsSinceLastCommand >= Self.idleAfter
        if nowIdle != idle {
            idle = nowIdle
            UIView.animate(withDuration: 0.4) {
                self.statusView.backgroundColor = nowIdle ? .black : UIColor(white: 0.08, alpha: 1)
                self.statusView.textColor = nowIdle ? UIColor(white: 0.28, alpha: 1) : UIColor(white: 0.92, alpha: 1)
                self.view.backgroundColor = .black
            }
            if !nowIdle { drift = .zero }
            view.setNeedsLayout()
        }
        // While idle, move the text a few points once a minute so no pixel stays lit in the same place.
        if idle && Date().timeIntervalSince(lastDrift) >= 60 {
            lastDrift = Date()
            drift = CGPoint(x: CGFloat(Int.random(in: -6...6)), y: CGFloat(Int.random(in: -6...6)))
            view.setNeedsLayout()
        }
    }

    private func statusText() -> String {
        let server = HarnessServer.shared
        let st = StaticServer.shared
        let cfg = Harness.shared.config
        var lines: [String] = []
        lines.append("IOSWebTestHarness \(Harness.version) (\(Harness.build))   protocol \(Harness.protocolVersion)")
        lines.append("")
        var listen = "Command port: \(server.port) (loopback)"
        if let tls = server.tlsPort { listen += "  network: TLS-PSK port \(tls)" }
        if let e = server.lastError { listen += "  ERROR: \(e)" } else if !server.listening { listen += "  (starting)" }
        lines.append(listen)
        let names = server.clientNames
        lines.append("Clients: \(names.count)" + (names.isEmpty ? "" : "  " + names.joined(separator: ", ")))
        let s = st.status()
        if s["enabled"] as? Bool == true {
            lines.append("Static server: http://localhost:\(s["port"] ?? "")/  root Documents/\(s["root"] ?? "")  requests \(s["requests"] ?? 0)")
        } else {
            lines.append("Static server: off")
        }
        let addrs = DeviceInfo.ipAddresses()
        lines.append("Addresses: " + (addrs.isEmpty ? "none" : addrs.joined(separator: "  ")))
        lines.append("Session log: Documents/\(EventLog.shared.sessionRelativePath)")
        lines.append("harness.json: \(cfg.source)")
        for w in cfg.warnings { lines.append("  warning: \(w)") }
        lines.append("Web view: none (send webview.create)")
        lines.append("")
        lines.append("USB: iproxy \(server.port) \(server.port), then connect to 127.0.0.1:\(server.port)")
        lines.append("")
        lines.append("Last events:")
        lines.append(contentsOf: EventLog.shared.recentSummaries(20))
        return lines.joined(separator: "\n")
    }
}

final class PaddedLabel: UILabel {
    var insets = UIEdgeInsets(top: 4, left: 6, bottom: 4, right: 6)

    override func drawText(in rect: CGRect) {
        super.drawText(in: rect.inset(by: insets))
    }

    override func sizeThatFits(_ size: CGSize) -> CGSize {
        let inner = CGSize(width: size.width - insets.left - insets.right, height: size.height)
        let s = super.sizeThatFits(inner)
        return CGSize(width: s.width + insets.left + insets.right, height: s.height + insets.top + insets.bottom)
    }
}
