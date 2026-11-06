import Foundation

/// `input.*`: synthetic DOM events dispatched by the bridge (`isTrusted` is false).
@MainActor
enum Input {
    static func register(_ r: Router) {
        r.main("input.tap") { ctx in
            let a = ctx.args
            try call(ctx, "input.tap(deadline, x, y, holdMs)",
                     ["x": try a.requireDouble("x"), "y": try a.requireDouble("y"), "holdMs": try a.double("holdMs") ?? 50])
        }
        r.main("input.swipe") { ctx in
            let a = ctx.args
            try call(ctx, "input.swipe(deadline, fromX, fromY, toX, toY, durationMs, steps)",
                     ["fromX": try a.requireDouble("fromX"), "fromY": try a.requireDouble("fromY"),
                      "toX": try a.requireDouble("toX"), "toY": try a.requireDouble("toY"),
                      "durationMs": try a.double("durationMs") ?? 300, "steps": try a.int("steps") ?? 20])
        }
        r.main("input.key") { ctx in
            let a = ctx.args
            try call(ctx, "input.key(deadline, key, code, down, up, holdMs)",
                     ["key": try a.requireString("key"), "code": try a.string("code") ?? NSNull(),
                      "down": try a.bool("down") ?? true, "up": try a.bool("up") ?? true,
                      "holdMs": try a.double("holdMs") ?? 30])
        }
        r.main("input.text") { ctx in
            try call(ctx, "input.text(deadline, text)", ["text": try ctx.args.requireString("text")])
        }
    }

    static let maxSteps = 1000

    private static func call(_ ctx: CommandContext, _ js: String, _ args: [String: Any]) throws {
        // The page cannot be told to stop once the command times out. So: refuse durations that cannot finish in
        // time, and pass the deadline to the bridge, which skips an operation still queued at its deadline and stops
        // swipes and typing there (otherwise a tap's release and click could happen after the command had failed).
        let timeoutMs = Router.timeoutMs(ctx.args)
        for key in ["holdMs", "durationMs"] {
            if let v = args[key] as? Double {
                guard v >= 0 else { throw HarnessError.badRequest("'\(key)' must not be negative") }
                guard v <= timeoutMs - 1000 else {
                    throw HarnessError.badRequest(String(format: "'%@' (%.0f) must be at least 1 s shorter than timeoutMs (%.0f)",
                                                         key, v, timeoutMs))
                }
            }
        }
        if let steps = args["steps"] as? Int, steps < 1 || steps > maxSteps {
            throw HarnessError.badRequest("'steps' must be between 1 and \(maxSteps)")
        }
        var withDeadline = args
        // From when the request arrived (the command's own timeout clock), not from when this handler got to run.
        withDeadline["deadline"] = ctx.reply.started.timeIntervalSince1970 * 1000 + timeoutMs
        try WebHost.shared.callBridge(js, arguments: withDeadline, reply: ctx.reply) { d in
            ctx.reply.ok(["target": d["target"] ?? "none"])
        }
    }
}
