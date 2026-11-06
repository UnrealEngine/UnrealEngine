import Foundation
import WebKit

/// Every WKDownload goes to `Documents/Downloads/<suggested name>` (NativeApp.md, "Downloads").
@MainActor
final class DownloadManager: NSObject, WKDownloadDelegate {
    private final class State {
        let url: String
        var suggestedName = ""
        var destination: URL?
        var lastProgress = Date.distantPast
        var observation: NSKeyValueObservation?
        init(url: String) { self.url = url }
    }

    private var states: [ObjectIdentifier: State] = [:]

    func adopt(_ download: WKDownload) {
        download.delegate = self
        states[ObjectIdentifier(download)] = State(url: download.originalRequest?.url?.absoluteString ?? "")
    }

    func download(_ download: WKDownload, decideDestinationUsing response: URLResponse, suggestedFilename: String,
                  completionHandler: @escaping (URL?) -> Void) {
        let state = states[ObjectIdentifier(download)] ?? State(url: response.url?.absoluteString ?? "")
        states[ObjectIdentifier(download)] = state
        let dir = Paths.documents.appendingPathComponent("Downloads", isDirectory: true)
        // Like every other Documents path: never write through a symbolic link.
        if Paths.containsSymlink(dir, under: Paths.documents) {
            emit("download.failed", ["url": state.url, "path": NSNull(), "error": "Documents/Downloads is a symbolic link"])
            states.removeValue(forKey: ObjectIdentifier(download))
            completionHandler(nil)
            return
        }
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        let name = Paths.safeFileName(suggestedFilename, fallback: "download")
        // Destinations chosen by other in-flight downloads count as taken: WKDownload fails if its file exists.
        let reserved = Set(states.values.compactMap { $0.destination?.path })
        let dest = Paths.unique(in: dir, name: name, reserved: reserved)
        state.suggestedName = suggestedFilename
        state.destination = dest
        let total = response.expectedContentLength
        emit("download.started", ["url": state.url, "suggestedName": suggestedFilename, "path": Paths.relative(dest),
                                  "bytes": 0, "total": total >= 0 ? total : NSNull()])
        state.observation = download.progress.observe(\.completedUnitCount) { [weak self] progress, _ in
            let done = progress.completedUnitCount
            let all = progress.totalUnitCount
            DispatchQueue.main.async {
                MainActor.assumeIsolated { self?.progress(download, bytes: done, total: all) }
            }
        }
        completionHandler(dest)
    }

    private func progress(_ download: WKDownload, bytes: Int64, total: Int64) {
        guard let s = states[ObjectIdentifier(download)], let dest = s.destination else { return }
        let now = Date()
        guard now.timeIntervalSince(s.lastProgress) >= 0.5 else { return }
        s.lastProgress = now
        emit("download.progress", ["url": s.url, "suggestedName": s.suggestedName, "path": Paths.relative(dest),
                                   "bytes": bytes, "total": total >= 0 ? total : NSNull()])
    }

    /// The same certificate policy as the web view's own loads (webview.create trustAllCertificates).
    func download(_ download: WKDownload, didReceive challenge: URLAuthenticationChallenge,
                  completionHandler: @escaping (URLSession.AuthChallengeDisposition, URLCredential?) -> Void) {
        if WebHost.shared.options.trustAllCertificates,
           challenge.protectionSpace.authenticationMethod == NSURLAuthenticationMethodServerTrust,
           let trust = challenge.protectionSpace.serverTrust {
            completionHandler(.useCredential, URLCredential(trust: trust))
            return
        }
        completionHandler(.performDefaultHandling, nil)
    }

    func downloadDidFinish(_ download: WKDownload) {
        guard let s = states.removeValue(forKey: ObjectIdentifier(download)) else { return }
        s.observation?.invalidate()
        let path = s.destination.map { Paths.relative($0) } ?? ""
        let size = s.destination.flatMap { try? FileManager.default.attributesOfItem(atPath: $0.path)[.size] as? Int } ?? 0
        emit("download.finished", ["url": s.url, "path": path, "bytes": size])
    }

    func download(_ download: WKDownload, didFailWithError error: Error, resumeData: Data?) {
        let s = states.removeValue(forKey: ObjectIdentifier(download))
        s?.observation?.invalidate()
        // The destination is not touched here: WebKit removes its own partial file, and anything else at that path
        // (another command could have created it) is not ours to delete.
        emit("download.failed", ["url": s?.url ?? "", "path": s?.destination.map { Paths.relative($0) } ?? NSNull(),
                                 "error": error.localizedDescription])
    }
}
