import UIKit
import WebKit

/// `screenshot` (NativeApp.md, "Screenshots"): `snapshot` uses WKWebView.takeSnapshot, `window` renders the key
/// window's hierarchy (catches GPU canvases and the overlay).
@MainActor
enum Screenshot {
    nonisolated static let maxInline = 8 << 20

    static func register(_ r: Router) {
        r.main("screenshot") { ctx in try take(ctx) }
    }

    private static var counter = 0

    /// Timestamp plus a per-session counter, so two unnamed screenshots in the same millisecond cannot collide.
    private static func timestampName() -> String {
        let f = DateFormatter()
        f.locale = Locale(identifier: "en_US_POSIX")
        f.dateFormat = "yyyyMMdd-HHmmss-SSS"
        counter += 1
        return "\(f.string(from: Date()))-\(counter)"
    }

    /// Largest output accepted: 16384 pixels on a side and 64 megapixels in total.
    static let maxSide = 16384.0
    static let maxPixels = 64.0 * 1024 * 1024

    private static func checkOutputSize(_ size: CGSize, scale: Double) throws {
        let w = Double(size.width) * scale
        let h = Double(size.height) * scale
        guard w <= maxSide, h <= maxSide, w * h <= maxPixels else {
            throw HarnessError.tooLarge("output would be \(Int(w))x\(Int(h)) pixels; the limit is \(Int(maxSide)) per side and 64 megapixels")
        }
    }

    /// Screenshots being captured or encoded. Each can hold a large bitmap, so only a few at a time.
    private static var inProgress = 0
    static let maxInProgress = 2

    /// One in-progress slot, released exactly once when the screenshot's work has really ended (not when its reply
    /// times out: capture and encoding cannot be stopped).
    private final class Slot: @unchecked Sendable {
        private var released = false
        /// The capture delivered an image (encoding may be running): only the pipeline itself releases the slot then.
        var captured = false
        func release() {
            DispatchQueue.main.async { MainActor.assumeIsolated { self.releaseNow() } }
        }
        @MainActor func releaseNow() {
            if released { return }
            released = true
            Screenshot.inProgress -= 1
        }
    }

    static func take(_ ctx: CommandContext) throws {
        guard inProgress < maxInProgress else {
            throw HarnessError.internal("\(maxInProgress) screenshots are already in progress; try again when one finishes")
        }
        inProgress += 1
        let slot = Slot()
        // If WebKit never delivers the snapshot, do not hold the slot for ever: give it back a while after the
        // reply has ended (timed out).
        ctx.reply.onFinish {
            DispatchQueue.main.asyncAfter(deadline: .now() + 30) {
                MainActor.assumeIsolated { if !slot.captured { slot.releaseNow() } }
            }
        }
        do {
            try capture(ctx, slot: slot)
        } catch {
            slot.releaseNow()  // synchronously: a request right behind this one must find the slot free
            throw error
        }
    }

    private static func capture(_ ctx: CommandContext, slot: Slot) throws {
        let a = ctx.args
        let method = try a.string("method") ?? "snapshot"
        let format = try a.string("format") ?? "png"
        guard format == "png" || format == "jpeg" || format == "jpg" else { throw HarnessError.badRequest("format must be png or jpeg") }
        let isPNG = format == "png"
        let quality = min(1, max(0, try a.double("quality") ?? 0.85))
        let scale = try a.double("scale") ?? 1
        guard scale > 0, scale <= 8 else { throw HarnessError.badRequest("scale must be in (0, 8]") }
        let inline = try a.bool("inline") ?? false
        let name = try a.string("name") ?? timestampName()
        let dest = try Paths.resolve("Screenshots/\(name).\(isPNG ? "png" : "jpg")")
        var rect: CGRect?
        if let r = try a.dict("rect") {
            let ra = Args(r)
            rect = CGRect(x: try ra.double("x") ?? 0, y: try ra.double("y") ?? 0,
                          width: try ra.requireDouble("width"), height: try ra.requireDouble("height"))
            guard rect!.width > 0, rect!.height > 0 else { throw HarnessError.badRequest("rect must have a positive size") }
        }

        let finish: (UIImage, Bool) -> Void = { image, complete in
            slot.captured = true
            DispatchQueue.global(qos: .userInitiated).async {
                defer { slot.release() }
                guard let data = isPNG ? image.pngData() : image.jpegData(compressionQuality: quality) else {
                    ctx.reply.fail(.internal("image encoding failed"))
                    return
                }
                // Save only if the command has not already timed out.
                guard ctx.reply.claim() else { return }
                do {
                    try FileManager.default.createDirectory(at: dest.deletingLastPathComponent(), withIntermediateDirectories: true)
                    try data.write(to: dest, options: .atomic)
                } catch {
                    ctx.reply.fail(.internal("saving \(Paths.relative(dest)): \(error.localizedDescription)"), claimed: true)
                    return
                }
                let px = CGSize(width: image.size.width * image.scale, height: image.size.height * image.scale)
                var result: [String: Any] = ["path": Paths.relative(dest), "width": Int(px.width.rounded()),
                                             "height": Int(px.height.rounded()), "bytes": data.count, "method": method,
                                             "complete": complete]
                if inline {
                    if data.count <= maxInline {
                        result["base64"] = data.base64EncodedString()
                    } else {
                        result["inlineError"] = ["code": "too_large", "message": "\(data.count) bytes is over the 8 MB inline limit; pull the saved file"]
                    }
                }
                ctx.reply.ok(result, claimed: true)
            }
        }

        switch method {
        case "snapshot":
            let wv = try WebHost.shared.requireWebView()
            let config = WKSnapshotConfiguration()
            let area = (rect ?? wv.bounds).intersection(wv.bounds)
            guard !area.isNull, area.width > 0, area.height > 0 else {
                throw HarnessError.badRequest("rect is outside the web view (\(Int(wv.bounds.width))x\(Int(wv.bounds.height)))")
            }
            try checkOutputSize(area.size, scale: scale)
            config.rect = area
            config.afterScreenUpdates = true
            WebHost.shared.track(ctx.reply)
            wv.takeSnapshot(with: config) { image, error in
                MainActor.assumeIsolated {
                    if ctx.reply.isDone {  // timed out meanwhile: do not spend time and memory resampling
                        slot.releaseNow()
                        return
                    }
                    guard let image else {
                        slot.release()
                        ctx.reply.fail(.internal("snapshot failed: \(error?.localizedDescription ?? "no image")"))
                        return
                    }
                    finish(resample(image, pointSize: area.size, scale: scale), true)
                }
            }
        case "window":
            guard let vc = WebHost.shared.viewController, let window = vc.view.window else {
                throw HarnessError.internal("no window")
            }
            var area = window.bounds
            if let rect {
                if let wv = WebHost.shared.webView { area = wv.convert(rect, to: window) } else { area = rect }
            }
            let fmt = UIGraphicsImageRendererFormat()
            fmt.scale = scale
            fmt.opaque = true
            area = area.intersection(window.bounds)
            guard !area.isNull, area.width > 0, area.height > 0 else {
                throw HarnessError.badRequest("rect is outside the screen")
            }
            try checkOutputSize(area.size, scale: scale)
            let renderer = UIGraphicsImageRenderer(size: area.size, format: fmt)
            var complete = true
            let image = renderer.image { c in
                c.cgContext.translateBy(x: -area.minX, y: -area.minY)
                complete = window.drawHierarchy(in: window.bounds, afterScreenUpdates: true)
            }
            finish(image, complete)
        default:
            throw HarnessError.badRequest("method must be 'snapshot' or 'window'")
        }
    }

    /// Redraws `image` at `pointSize` × `scale` pixels.
    private static func resample(_ image: UIImage, pointSize: CGSize, scale: Double) -> UIImage {
        let fmt = UIGraphicsImageRendererFormat()
        fmt.scale = scale
        fmt.opaque = true
        return UIGraphicsImageRenderer(size: pointSize, format: fmt).image { _ in
            image.draw(in: CGRect(origin: .zero, size: pointSize))
        }
    }
}
