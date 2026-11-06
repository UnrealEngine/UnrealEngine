import UIKit
import AVFoundation
import WebKit
import os

/// `device.info` and the memory figures used by termination and memory-warning events.
@MainActor
enum DeviceInfo {
    private static var cachedUserAgent: String?
    private static var uaWebView: WKWebView?
    private static var uaWaiters: [(String?) -> Void] = []

    static func register(_ r: Router) {
        r.main("device.info") { ctx in
            info { ctx.reply.ok($0) }
        }
        r.main("device.setOrientation") { ctx in try setOrientation(ctx) }
    }

    nonisolated static var modelIdentifier: String {
        if let sim = ProcessInfo.processInfo.environment["SIMULATOR_MODEL_IDENTIFIER"] { return sim }
        var u = utsname()
        uname(&u)
        return withUnsafeBytes(of: &u.machine) { raw in
            String(decoding: raw.prefix(while: { $0 != 0 }), as: UTF8.self)
        }
    }

    nonisolated static let marketingNames: [String: String] = [
        "iPhone14,2": "iPhone 13 Pro", "iPhone14,3": "iPhone 13 Pro Max", "iPhone14,4": "iPhone 13 mini",
        "iPhone14,5": "iPhone 13", "iPhone14,6": "iPhone SE (3rd generation)", "iPhone14,7": "iPhone 14",
        "iPhone14,8": "iPhone 14 Plus", "iPhone15,2": "iPhone 14 Pro", "iPhone15,3": "iPhone 14 Pro Max",
        "iPhone15,4": "iPhone 15", "iPhone15,5": "iPhone 15 Plus", "iPhone16,1": "iPhone 15 Pro",
        "iPhone16,2": "iPhone 15 Pro Max", "iPhone17,1": "iPhone 16 Pro", "iPhone17,2": "iPhone 16 Pro Max",
        "iPhone17,3": "iPhone 16", "iPhone17,4": "iPhone 16 Plus", "iPhone17,5": "iPhone 16e",
        "iPhone18,1": "iPhone 17 Pro", "iPhone18,2": "iPhone 17 Pro Max", "iPhone18,3": "iPhone 17",
        "iPhone18,4": "iPhone Air",
    ]

    nonisolated static func memory() -> [String: Any] {
        var info = task_vm_info_data_t()
        var count = mach_msg_type_number_t(MemoryLayout<task_vm_info_data_t>.size / MemoryLayout<natural_t>.size)
        let kr = withUnsafeMutablePointer(to: &info) {
            $0.withMemoryRebound(to: integer_t.self, capacity: Int(count)) {
                task_info(mach_task_self_, task_flavor_t(TASK_VM_INFO), $0, &count)
            }
        }
        return ["physical": ProcessInfo.processInfo.physicalMemory,
                "availableToApp": UInt64(os_proc_available_memory()),
                "appFootprint": kr == KERN_SUCCESS ? info.phys_footprint : 0]
    }

    nonisolated static func thermal(_ s: ProcessInfo.ThermalState = ProcessInfo.processInfo.thermalState) -> String {
        switch s {
        case .nominal: return "nominal"
        case .fair: return "fair"
        case .serious: return "serious"
        case .critical: return "critical"
        @unknown default: return "unknown"
        }
    }

    static func orientationName(_ o: UIInterfaceOrientation) -> String {
        switch o {
        case .portrait: return "portrait"
        case .portraitUpsideDown: return "portraitUpsideDown"
        case .landscapeLeft: return "landscapeLeft"
        case .landscapeRight: return "landscapeRight"
        default: return "unknown"
        }
    }

    static var window: UIWindow? { WebHost.shared.viewController?.view.window }

    static func screen() -> [String: Any] {
        let bounds = window?.bounds ?? UIScreen.main.bounds
        let scale = window?.screen.scale ?? UIScreen.main.scale
        return ["width": bounds.width, "height": bounds.height, "scale": scale]
    }

    /// The default WebKit user agent, from a throwaway web view.
    static func userAgent(_ completion: @escaping (String?) -> Void) {
        if let ua = cachedUserAgent {
            completion(ua)
            return
        }
        uaWaiters.append(completion)
        guard uaWebView == nil else { return }
        let wv = WKWebView(frame: .zero, configuration: WKWebViewConfiguration())
        uaWebView = wv
        let deliver = { (ua: String?) in
            guard uaWebView === wv else { return }  // already delivered (answer or timeout)
            if ua != nil { cachedUserAgent = ua }
            uaWebView = nil
            let w = uaWaiters
            uaWaiters = []
            w.forEach { $0(ua) }
        }
        wv.evaluateJavaScript("navigator.userAgent") { result, _ in
            MainActor.assumeIsolated { deliver(result as? String) }
        }
        // WebKit may not answer (no web content process yet): device.info must not wait for ever.
        DispatchQueue.main.asyncAfter(deadline: .now() + 3) { deliver(nil) }
    }

    static func info(_ completion: @escaping ([String: Any]) -> Void) {
        let device = UIDevice.current
        device.isBatteryMonitoringEnabled = true
        let model = modelIdentifier
        let insets = window?.safeAreaInsets ?? .zero
        let batteryState: String
        switch device.batteryState {
        case .unplugged: batteryState = "unplugged"
        case .charging: batteryState = "charging"
        case .full: batteryState = "full"
        default: batteryState = "unknown"
        }
        let orientation = window?.windowScene.map { orientationName($0.interfaceOrientation) } ?? "unknown"
        var d: [String: Any] = [
            "model": model,
            "name": marketingNames[model] ?? device.name,
            "deviceName": device.name,
            "systemName": device.systemName,
            "systemVersion": device.systemVersion,
            "isSimulator": ProcessInfo.processInfo.environment["SIMULATOR_MODEL_IDENTIFIER"] != nil,
            "idiom": device.userInterfaceIdiom == .pad ? "pad" : "phone",
            "screen": screen(),
            "safeArea": ["top": insets.top, "left": insets.left, "bottom": insets.bottom, "right": insets.right],
            "orientation": orientation,
            "app": ["version": Harness.version, "build": Harness.build, "protocol": Harness.protocolVersion,
                    "bundleId": Bundle.main.bundleIdentifier ?? ""],
            "thermalState": thermal(),
            "lowPowerMode": ProcessInfo.processInfo.isLowPowerModeEnabled,
            "keepAwake": UIApplication.shared.isIdleTimerDisabled,
            "audio": ["category": AVAudioSession.sharedInstance().category.rawValue,
                      "ignoresSilentSwitch": AVAudioSession.sharedInstance().category == .playback,
                      "outputVolume": AVAudioSession.sharedInstance().outputVolume],
            "battery": ["level": device.batteryLevel, "state": batteryState],
            "memory": memory(),
            "uptime": ProcessInfo.processInfo.systemUptime,
            "appUptime": Date().timeIntervalSince(Harness.launchTime),
            "processorCount": ProcessInfo.processInfo.activeProcessorCount,
        ]
        userAgent { ua in
            d["userAgent"] = ua ?? NSNull()
            completion(d)
        }
    }

    static func setOrientation(_ ctx: CommandContext) throws {
        let name = try ctx.args.requireString("orientation")
        let target: (UIInterfaceOrientation, UIInterfaceOrientationMask)
        switch name {
        case "portrait": target = (.portrait, .portrait)
        case "portraitUpsideDown": target = (.portraitUpsideDown, .portraitUpsideDown)
        case "landscapeLeft": target = (.landscapeLeft, .landscapeLeft)
        case "landscapeRight": target = (.landscapeRight, .landscapeRight)
        default: throw HarnessError.badRequest("orientation must be portrait, portraitUpsideDown, landscapeLeft or landscapeRight")
        }
        guard let vc = WebHost.shared.viewController, let scene = vc.view.window?.windowScene else {
            throw HarnessError.internal("no window scene")
        }
        // On failure the lock goes back to the last orientation actually reached (not to another request's
        // provisional lock). Each request is numbered; only the newest one may change the lock afterwards.
        orientationRequest += 1
        let request = orientationRequest
        orientationLock = target.1
        vc.setNeedsUpdateOfSupportedInterfaceOrientations()
        if scene.interfaceOrientation == target.0 {
            if ctx.reply.claim() {
                confirmedLock = target.1
                ctx.reply.ok(screen(), claimed: true)
            } else if orientationRequest == request {
                orientationLock = confirmedLock  // the client was already told it timed out: undo the lock
                vc.setNeedsUpdateOfSupportedInterfaceOrientations()
            }
            return
        }
        var finished = false
        var waiter: UUID?
        let finish: (HarnessError?) -> Void = { error in
            if finished { return }
            finished = true
            if let waiter { vc.cancelTransitionWaiter(waiter) }
            let rollBack = {
                // Do not leave the app locked to an orientation it never reached.
                if orientationRequest == request {
                    orientationLock = confirmedLock
                    vc.setNeedsUpdateOfSupportedInterfaceOrientations()
                }
            }
            if let error {
                rollBack()
                ctx.reply.fail(error)
            } else if ctx.reply.claim() {
                if orientationRequest == request { confirmedLock = target.1 }
                ctx.reply.ok(screen(), claimed: true)
            } else {
                rollBack()  // reached, but the client was already told it timed out
            }
        }
        let check = {
            if scene.interfaceOrientation == target.0 {
                finish(nil)
            } else {
                finish(.unsupported("the system did not rotate to \(name) (now \(orientationName(scene.interfaceOrientation)))"))
            }
        }
        // After each size transition: done if the orientation was reached; otherwise (an unrelated resize) keep
        // waiting for the next one, until the timer below decides.
        func waitForTransition() {
            waiter = vc.onNextTransition {
                DispatchQueue.main.async {
                    MainActor.assumeIsolated {
                        if finished { return }
                        if scene.interfaceOrientation == target.0 { finish(nil) } else { waitForTransition() }
                    }
                }
            }
        }
        waitForTransition()
        // Also poll: a 180-degree turn may change no size, so produce no transition callback.
        func poll(_ left: Int) {
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.25) {
                MainActor.assumeIsolated {
                    if finished { return }
                    if scene.interfaceOrientation == target.0 { finish(nil) } else if left > 0 { poll(left - 1) }
                }
            }
        }
        poll(19)
        scene.requestGeometryUpdate(.iOS(interfaceOrientations: target.1)) { error in
            DispatchQueue.main.async {
                MainActor.assumeIsolated {
                    finish(.unsupported("rotation to \(name) refused: \(error.localizedDescription)"))
                }
            }
        }
        DispatchQueue.main.asyncAfter(deadline: .now() + 5) { check() }
        // The command timed out first: that is a failure too, so undo the lock (if still ours).
        ctx.reply.onFinish {
            DispatchQueue.main.async {
                MainActor.assumeIsolated { finish(HarnessError("timeout", "setOrientation timed out")) }
            }
        }
    }

    private static var orientationRequest = 0
    /// The orientations the app currently allows (nil: all), set by device.setOrientation.
    static var orientationLock: UIInterfaceOrientationMask?
    /// The lock of the last orientation a request actually reached (nil: all orientations).
    private static var confirmedLock: UIInterfaceOrientationMask?

    nonisolated static func ipAddresses() -> [String] {
        var out: [String] = []
        var ifaddr: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&ifaddr) == 0, let first = ifaddr else { return out }
        defer { freeifaddrs(ifaddr) }
        var p: UnsafeMutablePointer<ifaddrs>? = first
        while let cur = p {
            defer { p = cur.pointee.ifa_next }
            guard let sa = cur.pointee.ifa_addr else { continue }
            let family = sa.pointee.sa_family
            guard family == UInt8(AF_INET) || family == UInt8(AF_INET6) else { continue }
            let flags = Int32(cur.pointee.ifa_flags)
            guard flags & IFF_UP != 0, flags & IFF_LOOPBACK == 0 else { continue }
            let name = String(cString: cur.pointee.ifa_name)
            guard name.hasPrefix("en") || name.hasPrefix("pdp_ip") || name.hasPrefix("bridge") else { continue }
            var host = [CChar](repeating: 0, count: Int(NI_MAXHOST))
            let len = socklen_t(family == UInt8(AF_INET) ? MemoryLayout<sockaddr_in>.size : MemoryLayout<sockaddr_in6>.size)
            if getnameinfo(sa, len, &host, socklen_t(host.count), nil, 0, NI_NUMERICHOST) == 0 {
                let addr = String(cString: host)
                if addr.hasPrefix("fe80") { continue }
                out.append("\(name) \(addr)")
            }
        }
        return out
    }
}
