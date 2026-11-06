import Foundation
import CryptoKit

/// `fs.*`: the Documents directory over the protocol, for when house_arrest (idevicefs) is unavailable.
/// Runs on the file queue, not the main thread.
enum Files {
    static let maxChunk = 16 << 20

    static func register(_ r: Router) {
        r.background("fs.list") { ctx in ctx.reply.ok(try list(ctx.args, cancelled: { ctx.reply.isDone })) }
        r.background("fs.read") { ctx in ctx.reply.ok(try read(ctx.args)) }
        // Changes are made only after claiming the reply: never once the client has been told the command timed out.
        r.background("fs.write") { ctx in try mutate(ctx) { commit in try write(ctx.args, commit: commit) } }
        r.background("fs.delete") { ctx in try mutate(ctx) { commit in try delete(ctx.args, commit: commit) } }
        r.background("fs.mkdir") { ctx in
            let url = try Paths.resolve(try ctx.args.requireString("path"))
            try mutate(ctx) { commit in
                try commit()
                try FileManager.default.createDirectory(at: url, withIntermediateDirectories: true)
                return [:]
            }
        }
        r.background("fs.stat") { ctx in ctx.reply.ok(try stat(ctx.args, cancelled: { ctx.reply.isDone })) }
    }

    /// Runs a changing command. `body` validates everything first and calls `commit()` right before it touches the
    /// disk: commit claims the reply, so nothing changes once the client has been told the command timed out (and
    /// validation time still counts against the timeout). A throw is delivered by the router (failFromHandler).
    private static func mutate(_ ctx: CommandContext, _ body: (_ commit: () throws -> Void) throws -> [String: Any]) throws {
        var claimed = false
        let commit = {
            guard ctx.reply.claim() else { throw HarnessError("timeout", "timed out before making the change") }
            claimed = true
        }
        let result = try body(commit)
        if claimed || ctx.reply.claim() { ctx.reply.ok(result, claimed: true) }
    }

    /// Attributes of the item itself; a symbolic link is reported as a link, never followed.
    private static func attributes(_ url: URL) throws -> (isDir: Bool, size: Int, modified: Double, isLink: Bool) {
        guard let attrs = try? FileManager.default.attributesOfItem(atPath: url.path) else {
            throw HarnessError.notFound("\(Paths.relative(url)) does not exist")
        }
        let type = attrs[.type] as? FileAttributeType
        let isDir = type == .typeDirectory
        let size = (attrs[.size] as? NSNumber)?.intValue ?? 0
        let modified = (attrs[.modificationDate] as? Date)?.timeIntervalSince1970 ?? 0
        return (isDir, isDir ? 0 : size, modified, type == .typeSymbolicLink)
    }

    static func list(_ a: Args, cancelled: () -> Bool = { false }) throws -> [String: Any] {
        let url = try Paths.resolve(try a.string("path") ?? "", allowRoot: true)
        let recursive = try a.bool("recursive") ?? false
        let info = try attributes(url)
        guard info.isDir else { throw HarnessError.badRequest("\(Paths.relative(url)) is not a directory") }
        let fm = FileManager.default
        var urls: [URL] = []
        if recursive {
            var failure: Error?
            guard let e = fm.enumerator(at: url, includingPropertiesForKeys: nil, options: [], errorHandler: { u, error in
                failure = HarnessError.internal("listing \(Paths.relative(u)): \(error.localizedDescription)")
                return false
            }) else {
                throw HarnessError.internal("cannot list \(Paths.relative(url))")
            }
            for case let u as URL in e {
                if cancelled() { throw HarnessError("timeout", "cancelled after timeout") }
                urls.append(u)
            }
            if let failure { throw failure }
        } else {
            urls = try fm.contentsOfDirectory(at: url, includingPropertiesForKeys: nil)
        }
        var entries: [[String: Any]] = []
        for u in urls {
            if cancelled() { throw HarnessError("timeout", "cancelled after timeout") }
            guard let i = try? attributes(u) else { continue }
            var entry: [String: Any] = ["path": Paths.relative(u), "size": i.size, "isDir": i.isDir, "modified": i.modified]
            if i.isLink { entry["isSymlink"] = true }
            entries.append(entry)
        }
        entries.sort { ($0["path"] as? String ?? "") < ($1["path"] as? String ?? "") }
        return ["entries": entries]
    }

    static func read(_ a: Args) throws -> [String: Any] {
        let url = try Paths.resolve(try a.requireString("path"))
        let info = try attributes(url)
        guard !info.isDir else { throw HarnessError.badRequest("\(Paths.relative(url)) is a directory") }
        let offset = max(0, try a.int("offset") ?? 0)
        let requested = try a.int("length") ?? maxChunk
        let handle = try FileHandle(forReadingFrom: url)
        defer { try? handle.close() }
        // The size of the file actually opened (it may have been replaced since the path was looked at).
        let size = Int(try handle.seekToEnd())
        let length = max(0, min(requested, maxChunk, max(0, size - offset)))
        try handle.seek(toOffset: UInt64(min(offset, size)))
        let data = length > 0 ? (try handle.read(upToCount: length) ?? Data()) : Data()
        return ["base64": data.base64EncodedString(), "offset": offset, "length": data.count, "size": size,
                "eof": offset + data.count >= size]
    }

    static func write(_ a: Args, commit: () throws -> Void) throws -> [String: Any] {
        let url = try Paths.resolve(try a.requireString("path"))
        let b64 = try a.requireString("base64")
        guard let data = Data(base64Encoded: b64) else {
            throw HarnessError.badRequest("'base64' is not valid base64")
        }
        guard data.count <= maxChunk else { throw HarnessError.tooLarge("at most 16 MB per fs.write; chunk with 'offset'") }
        let offset = max(0, try a.int("offset") ?? 0)
        let truncate = try a.bool("truncate") ?? (offset == 0)
        let fm = FileManager.default
        var isDir: ObjCBool = false
        if fm.fileExists(atPath: url.path, isDirectory: &isDir), isDir.boolValue {
            throw HarnessError.badRequest("\(Paths.relative(url)) is a directory")
        }
        try commit()
        try fm.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
        // Create if missing, never truncate here (createFile would empty a file another command made meanwhile).
        let fd = open(url.path, O_WRONLY | O_CREAT, 0o644)
        guard fd >= 0 else { throw HarnessError.internal("opening \(Paths.relative(url)): \(String(cString: strerror(errno)))") }
        let handle = FileHandle(fileDescriptor: fd, closeOnDealloc: true)
        defer { try? handle.close() }
        if truncate { try handle.truncate(atOffset: UInt64(offset)) }
        try handle.seek(toOffset: UInt64(offset))
        try handle.write(contentsOf: data)
        let size = try handle.seekToEnd()
        return ["size": Int(size)]
    }

    static func delete(_ a: Args, commit: () throws -> Void) throws -> [String: Any] {
        let url = try Paths.resolve(try a.requireString("path"))
        let recursive = try a.bool("recursive") ?? false
        let info = try attributes(url)
        try commit()
        if info.isDir && !recursive {
            // rmdir() refuses a non-empty directory atomically, so a file written meanwhile is never removed with it.
            if rmdir(url.path) != 0 {
                let e = errno
                if e == ENOTEMPTY || e == EEXIST {
                    throw HarnessError.badRequest("\(Paths.relative(url)) is not empty; pass recursive: true")
                }
                throw HarnessError.internal("rmdir \(Paths.relative(url)): \(String(cString: strerror(e)))")
            }
            return [:]
        }
        try FileManager.default.removeItem(at: url)
        return [:]
    }

    static func stat(_ a: Args, cancelled: () -> Bool = { false }) throws -> [String: Any] {
        let url = try Paths.resolve(try a.requireString("path"), allowRoot: true)
        let info = try attributes(url)
        var out: [String: Any] = ["path": Paths.relative(url), "size": info.size, "isDir": info.isDir, "modified": info.modified]
        if try a.bool("sha256") ?? false, !info.isDir {
            let handle = try FileHandle(forReadingFrom: url)
            defer { try? handle.close() }
            // Size, time and digest all from the file actually opened (the path may have been replaced meanwhile).
            var st = Darwin.stat()
            if fstat(handle.fileDescriptor, &st) == 0 {
                out["size"] = Int(st.st_size)
                out["modified"] = Double(st.st_mtimespec.tv_sec) + Double(st.st_mtimespec.tv_nsec) / 1e9
            }
            var hasher = SHA256()
            var hashed = 0
            while let chunk = try handle.read(upToCount: 1 << 20), !chunk.isEmpty {
                // Stop once the command has timed out, so it does not keep the file queue busy.
                if cancelled() { throw HarnessError("timeout", "cancelled after timeout") }
                hasher.update(data: chunk)
                hashed += chunk.count
            }
            out["sha256"] = hasher.finalize().map { String(format: "%02x", $0) }.joined()
            out["size"] = hashed  // exactly the bytes the digest covers, even if the file grew meanwhile
        }
        return out
    }
}
