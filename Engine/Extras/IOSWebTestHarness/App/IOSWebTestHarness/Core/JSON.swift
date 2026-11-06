import Foundation
import CoreGraphics

/// JSON helpers. Everything that goes on the wire or into the session log passes through `sanitize`, so
/// `JSONSerialization` never sees a value it would raise an Objective-C exception for.
enum JSON {
    private static let isoFormatter: ISO8601DateFormatter = {
        let f = ISO8601DateFormatter()
        f.formatOptions = [.withInternetDateTime, .withFractionalSeconds]
        return f
    }()

    static func iso(_ date: Date) -> String { isoFormatter.string(from: date) }

    /// Converts any value to something `JSONSerialization` accepts. `lossy` is set when information was lost
    /// (NaN, unknown types, excessive depth).
    /// `maxDepth`: js.eval converts results with the default (64); serialising a whole reply allows more, so a result
    /// already converted is never cut further (the reply wraps it a couple of levels deeper).
    static func sanitize(_ value: Any?, lossy: inout Bool, depth: Int = 0, maxDepth: Int = 64) -> Any {
        guard let value else { return NSNull() }
        let mirror = Mirror(reflecting: value)
        if mirror.displayStyle == .optional {
            if let child = mirror.children.first { return sanitize(child.value, lossy: &lossy, depth: depth, maxDepth: maxDepth) }
            return NSNull()
        }
        if depth > maxDepth {
            lossy = true
            return String(describing: value)
        }
        switch value {
        case is NSNull:
            return value
        case let s as String:
            return s
        case let n as NSNumber:
            if CFGetTypeID(n) == CFBooleanGetTypeID() { return n }
            let d = n.doubleValue
            if d.isNaN || d.isInfinite {
                lossy = true
                return NSNull()
            }
            return n
        case let d as Date:
            return iso(d)
        case let data as Data:
            return data.base64EncodedString()
        case let url as URL:
            return url.absoluteString
        case let p as CGPoint:
            return ["x": p.x, "y": p.y]
        case let s as CGSize:
            return ["width": s.width, "height": s.height]
        case let r as CGRect:
            return ["x": r.origin.x, "y": r.origin.y, "width": r.width, "height": r.height]
        case let a as [Any]:
            return a.map { sanitize($0, lossy: &lossy, depth: depth + 1, maxDepth: maxDepth) }
        case let d as [String: Any]:
            var out = [String: Any](minimumCapacity: d.count)
            for (k, v) in d { out[k] = sanitize(v, lossy: &lossy, depth: depth + 1, maxDepth: maxDepth) }
            return out
        case let d as NSDictionary:
            var out = [String: Any](minimumCapacity: d.count)
            for (k, v) in d { out[String(describing: k)] = sanitize(v, lossy: &lossy, depth: depth + 1, maxDepth: maxDepth) }
            return out
        case let a as NSArray:
            return a.map { sanitize($0, lossy: &lossy, depth: depth + 1, maxDepth: maxDepth) }
        default:
            lossy = true
            return String(describing: value)
        }
    }

    static func sanitize(_ value: Any?) -> Any {
        var lossy = false
        return sanitize(value, lossy: &lossy)
    }

    /// Serialises to one compact line terminated by `\n`.
    static func line(_ object: Any) -> Data {
        var data = encode(object)
        data.append(0x0A)
        return data
    }

    static func encode(_ object: Any) -> Data {
        var lossy = false
        let clean = sanitize(object, lossy: &lossy, maxDepth: 80)
        let options: JSONSerialization.WritingOptions = [.fragmentsAllowed, .withoutEscapingSlashes]
        if (clean is [Any] || clean is [String: Any]) && !JSONSerialization.isValidJSONObject(clean) {
            return Data("{\"error\":\"unserialisable\"}".utf8)
        }
        return (try? JSONSerialization.data(withJSONObject: clean, options: options)) ?? Data("null".utf8)
    }

    static func string(_ object: Any) -> String {
        String(decoding: encode(object), as: UTF8.self)
    }
}

/// Typed access to a command's `args`. Absent and `null` read as nil; a present value of the wrong type
/// throws `bad_request`.
struct Args {
    let raw: [String: Any]

    init(_ raw: [String: Any]) { self.raw = raw }

    private func value(_ key: String) -> Any? {
        guard let v = raw[key], !(v is NSNull) else { return nil }
        return v
    }

    func has(_ key: String) -> Bool { value(key) != nil }

    func string(_ key: String) throws -> String? {
        guard let v = value(key) else { return nil }
        guard let s = v as? String else { throw HarnessError.badRequest("'\(key)' must be a string") }
        return s
    }

    func requireString(_ key: String) throws -> String {
        guard let s = try string(key) else { throw HarnessError.badRequest("'\(key)' is required") }
        return s
    }

    func bool(_ key: String) throws -> Bool? {
        guard let v = value(key) else { return nil }
        guard let n = v as? NSNumber, CFGetTypeID(n) == CFBooleanGetTypeID() else {
            throw HarnessError.badRequest("'\(key)' must be true or false")
        }
        return n.boolValue
    }

    func double(_ key: String) throws -> Double? {
        guard let v = value(key) else { return nil }
        guard let n = v as? NSNumber, CFGetTypeID(n) != CFBooleanGetTypeID() else {
            throw HarnessError.badRequest("'\(key)' must be a number")
        }
        let d = n.doubleValue
        guard d.isFinite else { throw HarnessError.badRequest("'\(key)' must be finite") }
        return d
    }

    func requireDouble(_ key: String) throws -> Double {
        guard let d = try double(key) else { throw HarnessError.badRequest("'\(key)' is required") }
        return d
    }

    func int(_ key: String) throws -> Int? {
        // Integers arrive as integer NSNumbers: take them exactly (no round trip through Double).
        if let n = value(key) as? NSNumber, CFGetTypeID(n) != CFBooleanGetTypeID(), CFNumberIsFloatType(n) == false {
            // Exactly representable as Int (an unsigned value past Int.max is not).
            guard NSNumber(value: n.int64Value) == n else { throw HarnessError.badRequest("'\(key)' is out of range") }
            return Int(n.int64Value)
        }
        guard let d = try double(key) else { return nil }
        guard d.rounded(.towardZero) == d else { throw HarnessError.badRequest("'\(key)' must be an integer") }
        // Double(Int.max) rounds up to 2^63, which Int cannot hold: the upper bound must be exclusive.
        guard d >= -9_223_372_036_854_775_808.0, d < 9_223_372_036_854_775_808.0 else {
            throw HarnessError.badRequest("'\(key)' is out of range")
        }
        return Int(d)
    }

    func dict(_ key: String) throws -> [String: Any]? {
        guard let v = value(key) else { return nil }
        guard let d = v as? [String: Any] else { throw HarnessError.badRequest("'\(key)' must be an object") }
        return d
    }

    func array(_ key: String) throws -> [Any]? {
        guard let v = value(key) else { return nil }
        guard let a = v as? [Any] else { throw HarnessError.badRequest("'\(key)' must be an array") }
        return a
    }

    func any(_ key: String) -> Any? { value(key) }
}
