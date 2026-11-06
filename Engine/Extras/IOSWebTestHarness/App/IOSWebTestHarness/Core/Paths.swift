import Foundation

/// The app's `Documents` directory and the relative-path rules of the `fs.*` commands.
enum Paths {
    static let documents: URL = {
        let url = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]
        return url.resolvingSymlinksInPath().standardizedFileURL
    }()

    static let subdirectories = ["Logs", "Screenshots", "Downloads", "PageFiles", "www"]

    static func ensureDirectories() {
        for d in subdirectories {
            try? FileManager.default.createDirectory(at: documents.appendingPathComponent(d, isDirectory: true),
                                                     withIntermediateDirectories: true)
        }
    }

    /// Where page.pullFile assembles files before moving them into Documents: the app's own cache folder, outside
    /// Documents, so nothing there is ever a user's file.
    static let transferTemp: URL = {
        let caches = FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask)[0]
        return caches.appendingPathComponent("HarnessTransfers", isDirectory: true)
    }()

    /// Removes temporary files of transfers the app did not live to finish.
    static func removeAbandonedTransfers() {
        try? FileManager.default.removeItem(at: transferTemp)
        try? FileManager.default.createDirectory(at: transferTemp, withIntermediateDirectories: true)
    }

    /// Resolves a path relative to `Documents`. Absolute paths and `..` are rejected with `bad_path`.
    /// An empty path is `Documents` itself, allowed only when `allowRoot` is true.
    static func resolve(_ relative: String, allowRoot: Bool = false) throws -> URL {
        if relative.hasPrefix("/") || relative.hasPrefix("~") || relative.hasPrefix("\\") {
            throw HarnessError.badPath("'\(relative)' is absolute; paths are relative to Documents")
        }
        if relative.contains("\0") { throw HarnessError.badPath("path contains NUL") }
        var url = documents
        var parts = 0
        for comp in relative.split(separator: "/", omittingEmptySubsequences: true) {
            if comp == "." { continue }
            if comp == ".." { throw HarnessError.badPath("'..' is not allowed in paths") }
            url.appendPathComponent(String(comp))
            parts += 1
        }
        if parts == 0 && !allowRoot { throw HarnessError.badPath("path must name something inside Documents") }
        if containsSymlink(url, under: documents) {
            throw HarnessError.badPath("'\(relative)' goes through a symbolic link; links are not followed")
        }
        return url
    }

    /// True if any existing component of `url` below `base` is a symbolic link (which could lead outside `base`).
    static func containsSymlink(_ url: URL, under base: URL) -> Bool {
        let baseCount = base.standardizedFileURL.pathComponents.count
        let comps = url.standardizedFileURL.pathComponents
        guard comps.count > baseCount else { return false }
        var cur = base.standardizedFileURL
        for comp in comps[baseCount...] {
            cur.appendPathComponent(comp)
            // attributesOfItem does not follow a final symlink (lstat), so it reports the link itself.
            guard let attrs = try? FileManager.default.attributesOfItem(atPath: cur.path) else { return false }
            if (attrs[.type] as? FileAttributeType) == .typeSymbolicLink { return true }
        }
        return false
    }

    /// The path of `url` relative to `Documents` (for results).
    /// Does not follow a symbolic link in the last component, so a link is reported by its own path in Documents
    /// rather than by its target's.
    static func relative(_ url: URL) -> String {
        let base = documents.path
        func strip(_ full: String) -> String? {
            if full == base { return "" }
            if full.hasPrefix(base + "/") { return String(full.dropFirst(base.count + 1)) }
            return nil
        }
        if let r = strip(url.standardizedFileURL.path) { return r }
        // The same location spelled differently (/var vs /private/var): resolve the parent directory only.
        let parent = url.deletingLastPathComponent().resolvingSymlinksInPath().standardizedFileURL
        if let r = strip(parent.appendingPathComponent(url.lastPathComponent).path) { return r }
        return url.lastPathComponent
    }

    /// `dir/name.ext`, or `dir/name-1.ext`, `name-2.ext`... if that exists.
    /// `reserved` holds paths already chosen by operations that have not created their file yet (in-flight downloads).
    static func unique(in dir: URL, name: String, reserved: Set<String> = []) -> URL {
        let fm = FileManager.default
        // Reserved names compare without case: two names differing only in case can be one file.
        let reservedLower = Set(reserved.map { $0.lowercased() })
        // attributesOfItem (lstat) sees a dangling symbolic link too, which fileExists does not.
        let taken = { (u: URL) in
            (try? fm.attributesOfItem(atPath: u.path)) != nil || reservedLower.contains(u.path.lowercased())
        }
        var candidate = dir.appendingPathComponent(name)
        if !taken(candidate) { return candidate }
        let ext = (name as NSString).pathExtension
        let stem = (name as NSString).deletingPathExtension
        var i = 1
        repeat {
            let n = fitted(stem: stem, suffix: "-\(i)", ext: ext)
            candidate = dir.appendingPathComponent(n)
            i += 1
        } while taken(candidate)
        return candidate
    }

    /// File system limit for one path component, in UTF-8 bytes.
    static let maxComponentBytes = 255

    /// stem + suffix + "." + ext, shortening the stem (by Unicode scalar, so even one huge grapheme cluster can be cut)
    /// to fit one path component. An extension too long to keep is dropped; the result is never empty.
    static func fitted(stem: String, suffix: String = "", ext: String) -> String {
        var tail = suffix + (ext.isEmpty ? "" : "." + ext)
        if tail.utf8.count >= maxComponentBytes { tail = suffix }  // only when the extension cannot fit at all
        var scalars = Array(stem.unicodeScalars)
        var used = scalars.reduce(0) { $0 + String($1).utf8.count }
        while !scalars.isEmpty && used + tail.utf8.count > maxComponentBytes {
            used -= String(scalars.removeLast()).utf8.count
        }
        var s = String(String.UnicodeScalarView(scalars))
        if s.isEmpty {
            s = "f"
            if s.utf8.count + tail.utf8.count > maxComponentBytes { tail = suffix }  // keep within the limit
        }
        return s + tail
    }

    /// Makes a string safe to use as a single file name.
    static func safeFileName(_ name: String, fallback: String = "file") -> String {
        var s = name.replacingOccurrences(of: "/", with: "_").replacingOccurrences(of: "\\", with: "_")
            .replacingOccurrences(of: ":", with: "_").trimmingCharacters(in: .whitespacesAndNewlines)
        while s.hasPrefix(".") { s.removeFirst() }
        if s.isEmpty { return fallback }
        if s.utf8.count > maxComponentBytes {
            let ext = (s as NSString).pathExtension
            s = fitted(stem: (s as NSString).deletingPathExtension, ext: ext)
        }
        return s
    }
}
