# Copyright Epic Games, Inc. All Rights Reserved.
"""Live agent smoke for UE 5.9 MCP (acceptance with real agent clients). Stdlib only. Windows.

Starts one headless editor on the lane's MCP port with the client configuration generated into <out>/cfg, then:
  1. inventories every registered toolset (list_toolsets + describe_toolsets) and calls one read tool without required
     arguments per toolset (working / registered-no-probe / failed), and maps each enabled toolset plugin to its toolsets;
  2. asks real agent CLIs (Claude Code, Codex) to drive the editor through the generated configuration, as written, and
     checks their answers against the editor's own values (engine version, actor count, toolset count);
  3. quits the editor through the stop file (mcp_release_startup.py).

  python mcp_agent_smoke.py --run-editor <run_editor.ps1> --tree <lane> --project <.uproject> --out <dir>
                            [--claude <claude.exe>] [--codex <codex.exe>] [--plugin-root <Engine/Plugins/Experimental/Toolsets>]
"""
import argparse, json, os, re, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mcp_release_check as rc  # noqa: E402
import ue_mcp_instances  # noqa: E402

PROMPT = ("An Unreal Editor is running and reachable through the MCP server named \"{server}\". Use only that server's tools "
          "(no shell commands, no file edits). 1) Call list_toolsets and count the toolsets it lists. 2) Find the Python "
          "scripting toolset with describe_toolsets and use its execute_python tool (through call_tool) to run a script that "
          "prints unreal.SystemLibrary.get_engine_version() and the number of actors returned by "
          "unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors(). 3) Reply with exactly one line "
          "of JSON and nothing else: {{\"toolsets\": <count>, \"engine_version\": \"<string>\", \"actors\": <int>}}")
TRUTH_SCRIPT = ("import unreal\nprint('UE59TRUTH ' + __import__('json').dumps({'engine_version': unreal.SystemLibrary.get_engine_version(), "
                "'actors': len(unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors())}))\n")


class Editor(rc.Editor):
    """rc.Editor on the fixed port (the launcher passes it) instead of -NoMcpPort and auto."""

    def __init__(self, a, name, extra, gen_config=False):
        self.name, self.stop = name, os.path.join(a.out, name + ".stop")
        if os.path.exists(self.stop):
            os.remove(self.stop)
        env = dict(os.environ, UE59_MCP_STOP_FILE=self.stop, UE59_MCP_GENCONFIG="1" if gen_config else "0")
        self.logf = open(os.path.join(a.out, name + ".launcher.txt"), "a", encoding="utf-8")
        cmd = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", a.run_editor, "-Tree", a.tree,
               "-Project", a.project, "-Cmd", "-LogName", "%s-%s.log" % (a.tag, name),
               "-PythonStartup", os.path.join(HERE, "mcp_release_startup.py"), "-Args", a.editor_args + " " + extra]
        self.proc = subprocess.Popen(cmd, stdout=self.logf, stderr=subprocess.STDOUT, env=env, creationflags=rc.NO_WINDOW)
        self.launcher_out = os.path.join(a.out, name + ".launcher.txt")


class PatientHttp(rc.Http):
    """rc.Http that waits out the editor's slow tasks (asset registry, shader maps): they refuse every tool call while
    they run, and they come and go after ready_client's first answer."""

    def tool(self, name, args=None, timeout=130, patience=600):
        deadline = time.time() + patience
        while True:
            r = rc.Http.tool(self, name, args, timeout)
            if "running a slow task" not in rc.text_of(r) or time.time() > deadline:
                return r
            time.sleep(3)


def toolset_names(c):
    t = rc.text_of(c.tool("list_toolsets"))
    return [m.strip() for m in re.findall(r"^- ([^:\n]+):", t, re.M)], t


def describe(c, names):
    out = {}
    for n in names:  # one at a time: a failing toolset must not hide the others
        d = rc.json_of(c.tool("describe_toolsets", {"toolset_names": [n], "include_schemas": True}, timeout=120))
        out[n] = ((d or {}).get("toolsets") or {}).get(n) or {"error": d}
    return out


# a tool that answers with a clear refusal for the headless editor's state (no PIE, -nullrhi viewport, no source control)
# works: the refusal is the tool's own message, not a crash or a registry error
HEADLESS = re.compile(r"Start a Play In Editor session|active viewport has zero size|Source control is not enabled", re.I)


def short(tool_name, toolset):
    return tool_name[len(toolset) + 1:] if tool_name.startswith(toolset + ".") else tool_name


def probe(c, ts, info):
    """Call one read tool with no required arguments; returns (status, tool, detail)."""
    tools = info.get("tools") or []
    if not tools:
        return "no-tools", None, info.get("error")
    cands = [t for t in tools if (t.get("annotations") or {}).get("accessMode", "read") == "read"
             and not (t.get("inputSchema") or {}).get("required")]
    # prefer listing/getting tools; never a capture/run/execute tool for a probe
    bad = re.compile(r"execute|run_|capture|start|launch|play|record|compile|build|delete|remove|restart|quit", re.I)
    cands = [t for t in cands if not bad.search(short(t["name"], ts))]
    cands.sort(key=lambda t: (0 if re.match(r"(list|get|find|describe|search)", short(t["name"], ts)) else 1, t["name"]))
    if not cands:
        return "registered-no-probe", None, "%d tools, none read-only without required arguments" % len(tools)
    t = cands[0]
    name = short(t["name"], ts)
    t0 = time.time()
    r = c.tool("call_tool", {"toolset_name": ts, "tool_name": name, "arguments": {}}, timeout=120)
    txt = rc.text_of(r)
    err = (isinstance(r, dict) and r.get("isError")) or (isinstance(r, dict) and "code" in r and "message" in r)
    if err and HEADLESS.search(txt):
        return "working-refused-headless", name, "%.1fs %s" % (time.time() - t0, txt[:240].replace("\n", " "))
    return ("failed" if err else "working"), name, "%.1fs %s" % (time.time() - t0, txt[:240].replace("\n", " "))


def plugin_map(root, names, enabled):
    """Each enabled toolset plugin -> the registered toolsets that belong to it (by module, plugin or Python package)."""
    rows = []
    for p in enabled:
        f = os.path.join(root, p, p + ".uplugin")
        try:
            up = json.load(open(f, encoding="utf-8-sig"))
        except (OSError, ValueError):
            rows.append({"plugin": p, "toolsets": [], "note": "no uplugin at " + f})
            continue
        keys = {p.lower()} | {m["Name"].lower() for m in up.get("Modules", [])}
        pyroot = os.path.join(root, p, "Content", "Python")
        if os.path.isdir(pyroot):
            keys |= {d.lower() for d in os.listdir(pyroot) if os.path.isdir(os.path.join(pyroot, d)) and not d.startswith("_")}
        mods = [m["Name"] for m in up.get("Modules", [])]
        dlls = os.path.join(root, p, "Binaries", "Win64")
        built = sorted(os.listdir(dlls)) if os.path.isdir(dlls) else []
        mine = [n for n in names if n.split(".")[0].lower() in keys]
        rows.append({"plugin": p, "modules": mods, "python": os.path.isdir(pyroot),
                     "built_dlls": len([b for b in built if b.endswith(".dll")]), "toolsets": mine})
    return rows


def run_agent(label, argv, out, cwd, timeout):
    t0 = time.time()
    env = dict(os.environ)
    env.pop("CLAUDECODE", None)  # a nested Claude Code refuses to start when it thinks it runs inside another session
    try:
        p = subprocess.run(argv, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=timeout,
                           cwd=cwd, env=env, stdin=subprocess.DEVNULL, creationflags=rc.NO_WINDOW)
        code, so, se = p.returncode, p.stdout, p.stderr
    except subprocess.TimeoutExpired as e:
        code, so, se = "timeout", e.stdout or "", e.stderr or ""
        so, se = (so.decode("utf-8", "replace") if isinstance(so, bytes) else so), (se.decode("utf-8", "replace") if isinstance(se, bytes) else se)
    with open(os.path.join(out, label + ".stdout.txt"), "w", encoding="utf-8") as f:
        f.write(so)
    with open(os.path.join(out, label + ".stderr.txt"), "w", encoding="utf-8") as f:
        f.write(se)
    return code, so, se, time.time() - t0


def answer_json(text):
    for m in reversed(re.findall(r"\{[^{}]*\"engine_version\"[^{}]*\}", text or "")):
        try:
            return json.loads(m)
        except ValueError:
            continue
    return None


def judge(item, label, ans, truth, ntool):
    ok = bool(ans) and ans.get("engine_version") == truth.get("engine_version") and ans.get("actors") == truth.get("actors")
    rc.check(item, "%s drove the editor: engine version and actor count match the editor's" % label, ok, {"answer": ans, "truth": truth})
    rc.check(item, "%s counted the toolsets list_toolsets returns (%d)" % (label, ntool), bool(ans) and ans.get("toolsets") == ntool,
             ans and ans.get("toolsets"))
    return ok


def toml_str(s):
    return json.dumps(s)  # a JSON string is a valid TOML basic string


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--run-editor", required=True)
    ap.add_argument("--tree", required=True)
    ap.add_argument("--project", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--tag", default="agentsmoke")
    ap.add_argument("--plugin-root", default=os.path.normpath(os.path.join(HERE, "..", "..", "..", "Toolsets")))
    ap.add_argument("--claude")
    ap.add_argument("--codex")
    ap.add_argument("--agent-minutes", type=float, default=6)
    ap.add_argument("--editor-args", default="-nullrhi", help="pass it on the command line: heavy_lock.py reads -nullrhi there")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    a.project = os.path.abspath(a.project)
    cfg_root = os.path.join(a.out, "cfg")
    up = json.load(open(a.project, encoding="utf-8-sig"))
    enabled = [p["Name"] for p in up.get("Plugins", []) if p.get("Enabled")]
    if "AllToolsets" in enabled:
        at = json.load(open(os.path.join(a.plugin_root, "AllToolsets", "AllToolsets.uplugin"), encoding="utf-8-sig"))
        enabled += [p["Name"] for p in at.get("Plugins", []) if p.get("Enabled", True)]
    toolset_plugins = [p for p in dict.fromkeys(enabled) if os.path.isdir(os.path.join(a.plugin_root, p)) and p != "AllToolsets"]
    result = {"project": a.project, "enabled_plugins": enabled}
    ed = Editor(a, "A", "-ModelContextProtocolConfigRoot=\"%s\"" % cfg_root, gen_config=True)
    try:
        pid = ed.pid()
        t0 = time.time()
        rec = rc.wait_record(pid, timeout=1200)
        if not rc.check("agents", "editor serves MCP on the fixed port", rec, rec):
            return 1
        result["record"] = rec
        result["boot_to_record_s"] = round(time.time() - t0, 1)
        c, tok = rc.ready_client(rec)
        c.__class__ = PatientHttp
        rc.check("security", "auto-start requires the token (401 without it)",
                 rc.Http(rec["mcpUrl"]).post("initialize", {"protocolVersion": "2025-11-25", "capabilities": {},
                                                             "clientInfo": {"name": "x", "version": "1"}})[0] == 401, None)
        names, raw = toolset_names(c)
        result["list_toolsets"] = raw
        info = describe(c, names)
        json.dump(info, open(os.path.join(a.out, "describe.json"), "w", encoding="utf-8"), indent=1)
        rows = []
        for n in names:
            st, tool, det = probe(c, n, info[n])
            rows.append({"toolset": n, "tools": len(info[n].get("tools") or []), "status": st, "probe": tool, "detail": det})
            print("  %-70s %-20s %s" % (n, st, tool or ""), flush=True)
        result["toolsets"] = rows
        result["plugins"] = plugin_map(a.plugin_root, names, toolset_plugins)
        rc.check("toolsets", "every registered toolset describes its tools", all(r["status"] != "no-tools" for r in rows),
                 [r["toolset"] for r in rows if r["status"] == "no-tools"])
        rc.check("toolsets", "no probed toolset fails", all(r["status"] != "failed" for r in rows),
                 [r["toolset"] for r in rows if r["status"] == "failed"])
        # ground truth from the editor itself
        py = next((n for n in names if "python_scripting" in n.lower()), None)
        truth = {}
        if py:
            t = rc.text_of(c.tool("call_tool", {"toolset_name": py, "tool_name": "execute_python",
                                                 "arguments": {"script": {"content": TRUTH_SCRIPT}}}))
            m = re.search(r"UE59TRUTH (\{.*?\})", t.replace("\\\"", "\""))
            truth = json.loads(m.group(1)) if m else {}
        result["truth"] = truth
        rc.check("jobs", "execute_python answers (ground truth for the agents)", bool(truth), truth)
        # the generated configuration, as written
        mcpj = os.path.join(cfg_root, ".mcp.json")
        for _ in range(60):
            if os.path.isfile(mcpj):
                break
            time.sleep(2)
        cfg = json.load(open(mcpj, encoding="utf-8-sig")) if os.path.isfile(mcpj) else {}
        server, entry = next(iter((cfg.get("mcpServers") or {}).items()), (None, {}))
        result["generated_entry"] = {server: entry}
        rc.check("security", "generated .mcp.json holds no token", bool(cfg) and not (tok and tok in json.dumps(cfg)), mcpj)
        prompt = PROMPT.format(server=server)
        agents = {}
        if a.claude and server:
            argv = [a.claude, "-p", prompt, "--mcp-config", mcpj, "--strict-mcp-config", "--output-format", "json",
                    "--allowedTools", "mcp__%s" % server, "--max-turns", "20"]
            code, so, se, dt = run_agent("claude", argv, a.out, cfg_root, a.agent_minutes * 60)
            try:
                j = json.loads(so)
                text = j.get("result", "")
            except ValueError:
                j, text = None, so
            ans = answer_json(text)
            agents["claude"] = {"exit": code, "seconds": round(dt, 1), "answer": ans, "result_text": text[-600:],
                                "num_turns": j and j.get("num_turns"), "cost_usd": j and j.get("total_cost_usd"),
                                "version": subprocess.run([a.claude, "--version"], capture_output=True, text=True).stdout.strip()}
            judge("agents", "Claude Code", ans, truth, len(names))
        if a.codex and server:
            last = os.path.join(a.out, "codex.last.txt")
            argv = [a.codex, "exec", "--skip-git-repo-check", "--sandbox", "read-only", "-C", cfg_root, "--json",
                    "-o", last,
                    "-c", "mcp_servers.%s.command=%s" % (server, toml_str(entry.get("command", ""))),
                    "-c", "mcp_servers.%s.args=[%s]" % (server, ", ".join(toml_str(x) for x in entry.get("args", []))),
                    "-c", "mcp_servers.%s.tool_timeout_sec=300" % server,
                    # codex exec has nobody to ask: without this every tool not annotated read-only is refused
                    "-c", "mcp_servers.%s.default_tools_approval_mode=\"approve\"" % server,
                    "-c", "approval_policy=\"never\"", prompt]
            code, so, se, dt = run_agent("codex", argv, a.out, cfg_root, a.agent_minutes * 60)
            text = open(last, encoding="utf-8", errors="replace").read() if os.path.isfile(last) else ""
            ans = answer_json(text) or answer_json(so)
            calls = len(re.findall(r"mcp_tool_call", so))
            agents["codex"] = {"exit": code, "seconds": round(dt, 1), "answer": ans, "result_text": text[-600:],
                               "mcp_tool_call_events": calls,
                               "version": subprocess.run([a.codex, "--version"], capture_output=True, text=True).stdout.strip()}
            judge("agents", "Codex", ans, truth, len(names))
        result["agents"] = agents
    finally:
        finish(a, ed, result)
    return 0


def finish(a, ed, result):
    ok = ed.quit()
    rc.check("instances", "editor quits cleanly through the stop file", ok, None)
    result["checks"] = rc.CHECKS
    json.dump(result, open(os.path.join(a.out, "agent-smoke.json"), "w", encoding="utf-8"), indent=1)
    with open(os.path.join(a.out, "checks.txt"), "w", encoding="utf-8") as f:
        for x in rc.CHECKS:
            f.write("[%s] %-6s %s\n" % ("PASS" if x["pass"] else "FAIL", x["item"], x["check"]))
    print("%d of %d checks pass" % (sum(x["pass"] for x in rc.CHECKS), len(rc.CHECKS)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
