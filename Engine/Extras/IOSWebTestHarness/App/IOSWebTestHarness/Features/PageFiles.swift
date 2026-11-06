import Foundation
import WebKit

/// One `page.pullFile` in progress: the bridge streams 1 MB base64 chunks, appended to a temporary file
/// that is renamed into place when the last chunk arrives.
@MainActor
final class PageTransfer {
    let id: String
    let path: String
    let reply: Reply
    let temp: URL
    let destination: URL
    var handle: FileHandle?
    var bytes = 0
    var total = 0
    /// All chunks are in the temporary file.
    var received = false
    /// The temporary file has been moved to the destination.
    var complete = false
    var cancelled = false

    init(id: String, path: String, reply: Reply, destination: URL) throws {
        self.id = id
        self.path = path
        self.reply = reply
        self.destination = destination
        // Assembled outside Documents (the app's caches, same volume) and moved into place when complete.
        temp = Paths.transferTemp.appendingPathComponent("\(id).part")
        try FileManager.default.createDirectory(at: Paths.transferTemp, withIntermediateDirectories: true)
        FileManager.default.createFile(atPath: temp.path, contents: nil)
        do {
            handle = try FileHandle(forWritingTo: temp)
        } catch {
            try? FileManager.default.removeItem(at: temp)  // no transfer exists to clean it up later
            throw error
        }
    }

    func cleanUp() {
        try? handle?.close()
        handle = nil
        if !complete { try? FileManager.default.removeItem(at: temp) }
    }
}

extension WebHost {
    func cancelTransfers(_ error: HarnessError) {
        let all = transfers.values
        transfers.removeAll()
        for t in all {
            t.cancelled = true
            t.cleanUp()
            t.reply.fail(error)
        }
    }

    func handleChunk(_ body: [String: Any], replyHandler: @escaping (Any?, String?) -> Void) {
        guard let id = body["xfer"] as? String, let t = transfers[id], !t.cancelled, !t.reply.isDone else {
            replyHandler(nil, "cancelled")
            return
        }
        // Chunks are at most 1 MB (1.4 MB of base64): refuse anything larger before decoding it.
        guard let b64 = body["base64"] as? String, b64.utf8.count <= (3 << 20) / 2, let data = Data(base64Encoded: b64) else {
            replyHandler(nil, "bad chunk")
            return
        }
        // Chunks must arrive in order and add up to the advertised total; anything else is a broken transfer.
        let offset = (body["offset"] as? NSNumber)?.intValue ?? -1
        let total = (body["total"] as? NSNumber)?.intValue ?? -1
        let isLast = (body["last"] as? Bool) == true
        // total is -1 (unknown) while a streamed body is still arriving; the last chunk always gives it.
        let totalKnown = total >= 0
        if offset != t.bytes || (!totalKnown && (isLast || total != -1)) || (isLast && t.bytes + data.count != total)
            || (totalKnown && t.bytes + data.count > total) {
            transfers.removeValue(forKey: id)
            t.cleanUp()
            t.reply.fail(.internal("page sent an inconsistent chunk (offset \(offset), \(data.count) bytes, total \(total), have \(t.bytes))"))
            replyHandler(nil, "inconsistent chunk")
            return
        }
        do {
            try t.handle?.write(contentsOf: data)
        } catch {
            transfers.removeValue(forKey: id)
            t.cleanUp()
            t.reply.fail(.internal("writing \(Paths.relative(t.temp)): \(error.localizedDescription)"))
            replyHandler(nil, "write failed")
            return
        }
        t.bytes += data.count
        if totalKnown { t.total = total }
        emit("page.file.progress", ["path": t.path, "dest": Paths.relative(t.destination), "bytes": t.bytes,
                                    "total": totalKnown ? t.total : NSNull()])
        if isLast {
            // Everything has arrived. The file is moved into place when the page's pullFile call completes, and
            // only if the command has not timed out by then (see page.pullFile).
            do {
                try t.handle?.close()
                t.handle = nil
                t.received = true
            } catch {
                transfers.removeValue(forKey: id)
                t.cleanUp()
                t.reply.fail(.internal("writing \(Paths.relative(t.temp)): \(error.localizedDescription)"))
                replyHandler(nil, "write failed")
                return
            }
        }
        replyHandler(["ok": true], nil)
    }
}

@MainActor
enum PageFiles {
    static func register(_ r: Router) {
        r.main("page.listFiles") { ctx in
            let path = try ctx.args.string("path") ?? "/"
            let source = try ctx.args.string("source") ?? "auto"
            try WebHost.shared.callBridge("listFiles(path, source)", arguments: ["path": path, "source": source],
                                          reply: ctx.reply) { d in
                ctx.reply.ok(["source": d["source"] ?? NSNull(), "entries": d["entries"] ?? []])
            }
        }

        r.main("page.readFile") { ctx in
            let path = try ctx.args.requireString("path")
            let source = try ctx.args.string("source") ?? "auto"
            let maxBytes = try ctx.args.int("maxBytes") ?? (8 << 20)
            try WebHost.shared.callBridge("readFile(path, source, maxBytes)",
                                          arguments: ["path": path, "source": source, "maxBytes": maxBytes],
                                          reply: ctx.reply) { d in
                ctx.reply.ok(["source": d["source"] ?? NSNull(), "size": d["size"] ?? 0, "base64": d["base64"] ?? ""])
            }
        }

        r.main("page.pullFile") { ctx in
            let host = WebHost.shared
            _ = try host.requireWebView()
            let path = try ctx.args.requireString("path")
            let source = try ctx.args.string("source") ?? "auto"
            let base = Paths.safeFileName((path as NSString).lastPathComponent, fallback: "pagefile")
            let dest = try Paths.resolve(try ctx.args.string("dest") ?? "PageFiles/\(base)")
            var destIsDir: ObjCBool = false
            if FileManager.default.fileExists(atPath: dest.path, isDirectory: &destIsDir), destIsDir.boolValue {
                throw HarnessError.badRequest("dest \(Paths.relative(dest)) is a directory; give a file path")
            }
            let id = UUID().uuidString
            let t = try PageTransfer(id: id, path: path, reply: ctx.reply, destination: dest)
            host.transfers[id] = t
            do {
                let deadline = ctx.reply.started.timeIntervalSince1970 * 1000 + Router.timeoutMs(ctx.args)
                try host.callBridge("pullFile(xfer, path, source, deadline)",
                                    arguments: ["xfer": id, "path": path, "source": source, "deadline": deadline],
                                    reply: ctx.reply) { d in
                    host.transfers.removeValue(forKey: id)
                    guard t.received else {
                        t.cleanUp()
                        ctx.reply.fail(.internal("the page finished without sending the whole file"))
                        return
                    }
                    // Replace the destination only while holding the reply: never after a timeout was reported.
                    guard ctx.reply.claim() else {
                        t.cleanUp()
                        return
                    }
                    do {
                        let fm = FileManager.default
                        // Folders for the destination are made only now, when there is a complete file to put there.
                        try fm.createDirectory(at: dest.deletingLastPathComponent(), withIntermediateDirectories: true)
                        var isDir: ObjCBool = false
                        if fm.fileExists(atPath: dest.path, isDirectory: &isDir) {
                            guard !isDir.boolValue else { throw HarnessError.badRequest("\(Paths.relative(dest)) is a directory") }
                            // Atomic replace: the old file is never gone unless the new one is in place.
                            _ = try fm.replaceItemAt(dest, withItemAt: t.temp)
                        } else {
                            try fm.moveItem(at: t.temp, to: dest)
                        }
                        t.complete = true
                        ctx.reply.ok(["source": d["source"] ?? NSNull(), "path": Paths.relative(dest), "size": t.bytes],
                                     claimed: true)
                    } catch {
                        t.cleanUp()
                        ctx.reply.fail(.internal("saving \(Paths.relative(dest)): \(error.localizedDescription)"), claimed: true)
                    }
                }
            } catch {
                host.transfers.removeValue(forKey: id)
                t.cleanUp()
                throw error
            }
            ctx.reply.onFinish {
                DispatchQueue.main.async {
                    MainActor.assumeIsolated {
                        if let t = host.transfers.removeValue(forKey: id) { t.cleanUp() }
                    }
                }
            }
        }
    }
}
