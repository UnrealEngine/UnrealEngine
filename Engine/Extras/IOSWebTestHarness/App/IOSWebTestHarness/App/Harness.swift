import UIKit
import AVFoundation

/// App-wide startup (NativeApp.md, "Lifecycle").
@MainActor
final class Harness {
    static let shared = Harness()
    static let protocolVersion = 1
    nonisolated static let version = Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "0"
    nonisolated static let build = Bundle.main.object(forInfoDictionaryKey: "CFBundleVersion") as? String ?? "0"
    nonisolated static let launchTime = Date()

    private(set) var config = HarnessConfig()
    private var launched = false
    private var autoloaded = false
    /// The static server's initial start has finished (or it is disabled); autoload waits for it so an autoload URL
    /// on localhost does not race the listener.
    private var staticStarted = false
    private var afterStaticStart: [() -> Void] = []

    private var staticFailed = false
    /// The app has been in the background since it last came to the foreground. Kept here, for the whole process,
    /// rather than in the scene delegate: UIKit can disconnect a background scene and connect a new one (with a new
    /// delegate) while the servers live on.
    private var wasInBackground = false

    private func staticStartFinished(failed: Bool) {
        staticFailed = failed
        staticStarted = true
        let w = afterStaticStart
        afterStaticStart = []
        w.forEach { $0() }
    }

    func launch() {
        guard !launched else { return }
        launched = true
        _ = Harness.launchTime  // static lets are lazy; pin the launch time now
        Paths.ensureDirectories()
        Paths.removeAbandonedTransfers()
        config = HarnessConfig.load()
        EventLog.shared.start(limit: config.eventLogLimit)
        Commands.registerAll()
        HarnessServer.shared.start(config: config)
        emit("app.launched", ["version": Harness.version, "build": Harness.build, "protocol": Harness.protocolVersion,
                              "config": config.summary, "documents": Paths.documents.path])
        for w in config.warnings { emit("app.warning", ["message": w]) }
        if config.staticEnabled {
            StaticServer.shared.start(port: config.staticPort, root: config.staticRoot) { error in
                if let error { emit("static.error", ["message": error.localizedDescription]) }
                let failed = error != nil
                DispatchQueue.main.async { MainActor.assumeIsolated { Harness.shared.staticStartFinished(failed: failed) } }
            }
        } else {
            staticStarted = true
        }

        Harness.keepAwake()
        Harness.configureAudio()
        UIDevice.current.isBatteryMonitoringEnabled = true

        let nc = NotificationCenter.default
        // Listening sockets do not survive suspension (device locked, app in the background): make new ones when the
        // app returns. Not at launch, when they are new.
        nc.addObserver(forName: UIApplication.didEnterBackgroundNotification, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated { Harness.shared.wasInBackground = true }
        }
        nc.addObserver(forName: UIApplication.willEnterForegroundNotification, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated {
                guard Harness.shared.wasInBackground else { return }
                Harness.shared.wasInBackground = false
                HarnessServer.shared.reopen()
                StaticServer.shared.reopen()
            }
        }
        nc.addObserver(forName: UIApplication.didReceiveMemoryWarningNotification, object: nil, queue: .main) { _ in
            emit("app.memoryWarning", ["memory": DeviceInfo.memory()])
        }
        nc.addObserver(forName: ProcessInfo.thermalStateDidChangeNotification, object: nil, queue: .main) { _ in
            emit("device.thermal", ["thermalState": DeviceInfo.thermal()])
        }
        nc.addObserver(forName: Notification.Name.NSProcessInfoPowerStateDidChange, object: nil, queue: .main) { _ in
            emit("device.lowPowerMode", ["lowPowerMode": ProcessInfo.processInfo.isLowPowerModeEnabled])
        }

        // Warm the user-agent cache so device.info is quick.
        DeviceInfo.userAgent { _ in }
    }

    /// Keeps the screen from dimming and locking while the app is in the foreground (a run must not be interrupted by
    /// auto-lock). iOS resets the flag when the app goes to the background, so this is called on every activation and
    /// re-checked each second by the status timer.
    static func keepAwake() {
        if !UIApplication.shared.isIdleTimerDisabled { UIApplication.shared.isIdleTimerDisabled = true }
    }

    /// Pages play audio through the app's audio session. The default category is silenced by the Ring/Silent switch;
    /// `playback` is not, so audio tests work whatever the switch says. Re-applied on every activation (another app
    /// or an interruption may have changed or deactivated it).
    static func configureAudio() {
        let session = AVAudioSession.sharedInstance()
        do {
            if session.category != .playback { try session.setCategory(.playback, mode: .default) }
            try session.setActive(true)
        } catch {
            emit("app.warning", ["message": "audio session: \(error.localizedDescription)"])
        }
    }

    /// Called once the window and root view controller exist.
    func sceneReady(_ vc: RootViewController) {
        let host = WebHost.shared
        host.viewController = vc
        // A web view may already exist: created by a client before the scene connected, or kept across a scene
        // disconnect and reconnect. Show it in the new controller.
        if let wv = host.webView {
            vc.loadViewIfNeeded()
            vc.install(webView: wv, fullscreen: host.options.layout == "fullscreen", resetFrame: false)
        }
        guard !autoloaded, config.autoloadURL != nil else { return }
        autoloaded = true
        if staticStarted { autoload() } else { afterStaticStart.append { [weak self] in self?.autoload() } }
    }

    private func autoload() {
        guard let url = config.autoloadURL else { return }
        // If our static server could not start, something else may own its port: do not load that instead.
        if staticFailed, let u = URL(string: url), let host = u.host?.lowercased(),
           ["localhost", "127.0.0.1", "::1", "[::1]"].contains(host),
           UInt16(exactly: u.port ?? (u.scheme?.lowercased() == "https" ? 443 : 80)) == config.staticPort {
            emit("app.warning", ["message": "autoload skipped: the static server did not start on port \(config.staticPort)"])
            return
        }
        // A client may already have created a web view while the static server was starting: leave it alone.
        if WebHost.shared.webView != nil {
            emit("app.warning", ["message": "autoload skipped: a client already created a web view"])
            return
        }
        do {
            let options = try WebViewOptions(Args(config.autoloadWebview))
            _ = try WebHost.shared.loader(for: url, cachePolicy: nil)  // a bad URL must not leave an empty web view
            WebHost.shared.create(options)
            let reply = Reply(id: "autoload", cmd: "autoload") { data in
                emit("app.autoload", ["result": (try? JSONSerialization.jsonObject(with: data)) ?? NSNull()])
            }
            try WebHost.shared.load(url, cachePolicy: nil, waitFor: nil, reply: reply)
        } catch {
            emit("app.warning", ["message": "autoload failed: \(HarnessError.from(error).message)"])
        }
    }
}
