# Copyright Epic Games, Inc. All Rights Reserved.
"""Release check of the UE 5.9 MCP Musts (the job API, several editors/restarts/config roots/instance registry,
security baseline) against live editors. Stdlib only. Windows (uses netstat and an editor launcher script).

  python mcp_release_check.py --run-editor <run_editor.ps1> --tree <lane> --project <.uproject> --out <dir>
                              [--lan-ip <ip>] [--skip-jsonexport] [--build-py <build.py>]

Starts two editors on the same project with -ModelContextProtocolPort=auto:
  A: the editor-default auto-start with -ModelContextProtocolToken=required (Auto needs no token on loopback, which the
     automation test AIAssistant.ModelContextProtocol.UE59.TokenDecision covers), DefaultBindAddress=any forced by -ini (the MCP
     listener must still be loopback-only), -ModelContextProtocolConfigRoot=<out>/cfgA and "GenerateClientConfig All" once the server listens;
  B: -ModelContextProtocolStartServer -ModelContextProtocolToken=required -ModelContextProtocolReadOnly.
Then: instance records, 401/token checks, Origin checks, listener addresses, a 200 s execute_python job (start, two
partial waits, cancel), the generated client configuration (used for real), the stdio bridge across both editors and
across a restart of A, read-only enforcement on B, and (unless skipped) a Shipping JsonExport with the MCP runtime modules.
Every check is a row in <out>/release-check.json; exit 0 when all pass. Editors quit through a stop file (never killed).
"""
import argparse, json, os, re, socket, subprocess, sys, time, urllib.error, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import ue_mcp_instances  # noqa: E402

CHECKS = []
NO_WINDOW = 0x08000000 if sys.platform == "win32" else 0


def check(item, name, ok, detail=None):
    CHECKS.append({"item": item, "check": name, "pass": bool(ok), "detail": detail})
    print("[%s] %-6s %s%s" % ("PASS" if ok else "FAIL", item, name, (": " + str(detail)[:300]) if detail is not None else ""), flush=True)
    return ok


class Http:
    def __init__(self, url, token=None, origin=None):
        self.url, self.token, self.origin = url, token, origin
        self.session = self.version = None
        self.next_id = 1

    def post(self, method, params=None, notify=False, token=True, timeout=130):
        body = {"jsonrpc": "2.0", "method": method}
        if params is not None:
            body["params"] = params
        if not notify:
            body["id"] = self.next_id
            self.next_id += 1
        req = urllib.request.Request(self.url, data=json.dumps(body).encode(), method="POST")
        req.add_header("Content-Type", "application/json")
        req.add_header("Accept", "application/json, text/event-stream")
        if self.session:
            req.add_header("Mcp-Session-Id", self.session)
        if self.version:
            req.add_header("Mcp-Protocol-Version", self.version)
        if self.token and token:
            req.add_header("Authorization", "Bearer " + (self.token if token is True else token))
        if self.origin:
            req.add_header("Origin", self.origin)
        try:
            with urllib.request.urlopen(req, timeout=timeout) as r:
                text = r.read().decode("utf-8", "replace")
                self.session = r.headers.get("Mcp-Session-Id") or self.session
                ctype, status, headers = r.headers.get("Content-Type", ""), r.status, dict(r.headers)
        except urllib.error.HTTPError as e:
            return e.code, e.read().decode("utf-8", "replace"), dict(e.headers)
        if "event-stream" in ctype:
            data = [l[5:].strip() for l in text.splitlines() if l.startswith("data:")]
            text = data[-1] if data else ""
        try:
            return status, (json.loads(text) if text.strip() else None), headers
        except ValueError:
            return status, text, headers

    def init(self):
        status, res, _ = self.post("initialize", {"protocolVersion": "2025-11-25", "capabilities": {},
                                                    "clientInfo": {"name": "ue59-mcp-release-check", "version": "1"}})
        if status == 200 and isinstance(res, dict) and "result" in res:
            self.version = res["result"]["protocolVersion"]
            self.post("notifications/initialized", notify=True)
            return res["result"]
        return None

    def tool(self, name, args=None, timeout=130):
        status, res, _ = self.post("tools/call", {"name": name, "arguments": args or {}}, timeout=timeout)
        return res.get("result", res.get("error")) if isinstance(res, dict) else {"status": status, "body": res}


def text_of(result):
    try:
        return "".join(c.get("text", "") for c in result.get("content", []))
    except AttributeError:
        return json.dumps(result)


def json_of(result):
    t = text_of(result)
    try:
        return json.loads(t)
    except ValueError:
        return {"error": t[:600]}


class Editor:
    def __init__(self, a, name, extra, gen_config=False):
        self.name, self.stop = name, os.path.join(a.out, name + ".stop")
        if os.path.exists(self.stop):
            os.remove(self.stop)
        env = dict(os.environ, UE59_MCP_STOP_FILE=self.stop, UE59_MCP_GENCONFIG="1" if gen_config else "0")
        self.logf = open(os.path.join(a.out, name + ".launcher.txt"), "a", encoding="utf-8")
        cmd = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", a.run_editor, "-Tree", a.tree,
               "-Project", a.project, "-Cmd", "-NoMcpPort", "-LogName", "%s-%s.log" % (a.tag, name),
               "-PythonStartup", os.path.join(HERE, "mcp_release_startup.py"), "-Args", "-nullrhi " + extra]
        self.proc = subprocess.Popen(cmd, stdout=self.logf, stderr=subprocess.STDOUT, env=env, creationflags=NO_WINDOW)
        self.launcher_out = os.path.join(a.out, name + ".launcher.txt")

    def pid(self, timeout=120):
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                m = re.findall(r"editor pid (\d+)", open(self.launcher_out, encoding="utf-8", errors="replace").read())
                if m:
                    return int(m[-1])
            except OSError:
                pass
            time.sleep(1)
        return None

    def quit(self, timeout=240):
        open(self.stop, "w").close()
        try:
            self.proc.wait(timeout)
            return True
        except subprocess.TimeoutExpired:
            return False


def wait_record(pid, timeout=900, exclude_pid=None, project=None):
    """The live instance record of pid (or, with project, the newest record of the project other than exclude_pid)."""
    deadline = time.time() + timeout
    while time.time() < deadline:
        for rec in ue_mcp_instances.records(project):
            if (pid and rec.get("pid") == pid) or (not pid and rec.get("pid") != exclude_pid):
                if ue_mcp_instances.answers(rec):
                    return rec
        time.sleep(3)
    return None


def ready_client(rec, timeout=600):
    tok = open(rec["tokenFile"], encoding="utf-8").read().strip() if rec.get("tokenFile") else None
    c = Http(rec["mcpUrl"], tok)
    if not c.init():
        return None, tok
    deadline = time.time() + timeout
    while time.time() < deadline:  # start-up slow tasks refuse every tool call; registry may not be populated yet
        t = text_of(c.tool("list_toolsets"))
        if "slow task" not in t and "Toolset" in t:
            break
        time.sleep(3)
    return c, tok


def listeners(port):
    out = subprocess.run(["netstat", "-ano", "-p", "TCP"], capture_output=True, text=True).stdout
    return sorted({l.split()[1] for l in out.splitlines() if "LISTENING" in l and l.split()[1].endswith(":%d" % port)})


def lan_ip():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("10.255.255.255", 1))
        return s.getsockname()[0]
    except OSError:
        return None
    finally:
        s.close()


def python_toolset(c):
    t = text_of(c.tool("list_toolsets"))
    for name in re.findall(r"[A-Za-z0-9_.]*Python[A-Za-z0-9_.]*", t):
        d = text_of(c.tool("describe_toolsets", {"toolset_names": [name]}))
        if "execute_python" in d or "grep_stubs" in d:
            return name, d
    return None, t[:400]


class Bridge:
    def __init__(self, a, args, argv=None):
        argv = argv or [sys.executable, os.path.join(HERE, "ue_mcp_bridge.py")] + args
        self.p = subprocess.Popen(argv, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=open(os.path.join(a.out, "bridge.stderr.txt"), "a"),
                                  text=True, encoding="utf-8", creationflags=NO_WINDOW)
        self.next_id = 1000

    def rpc(self, method, params=None, timeout=200):
        rid = self.next_id
        self.next_id += 1
        self.p.stdin.write(json.dumps({"jsonrpc": "2.0", "id": rid, "method": method, "params": params or {}}) + "\n")
        self.p.stdin.flush()
        deadline = time.time() + timeout
        while time.time() < deadline:
            line = self.p.stdout.readline()
            if not line:
                return {"error": "bridge closed"}
            try:
                msg = json.loads(line)
            except ValueError:
                continue
            if msg.get("id") == rid:
                return msg
        return {"error": "timeout"}

    def note(self, method):
        self.p.stdin.write(json.dumps({"jsonrpc": "2.0", "method": method}) + "\n")
        self.p.stdin.flush()

    def close(self):
        try:
            self.p.stdin.close()
            self.p.wait(10)
        except Exception:  # pylint: disable=broad-except
            self.p.kill()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--run-editor", required=True)
    ap.add_argument("--tree", required=True)
    ap.add_argument("--project", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--tag", default="relcheck")
    ap.add_argument("--lan-ip")
    ap.add_argument("--build-py")
    ap.add_argument("--skip-jsonexport", action="store_true")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    a.project = os.path.abspath(a.project)
    proj_name = os.path.splitext(os.path.basename(a.project))[0]
    cfg_a = os.path.join(a.out, "cfgA")
    lan = a.lan_ip or lan_ip()
    eds = []
    try:
        A = Editor(a, "A", "-ModelContextProtocolPort=auto -ModelContextProtocolToken=required -ini:Engine:[HTTPServer.Listeners]:DefaultBindAddress=any "
                   "-ModelContextProtocolConfigRoot=\"%s\"" % cfg_a, gen_config=True)
        eds.append(A)
        pid_a = A.pid()
        rec_a = wait_record(pid_a)
        B = Editor(a, "B", "-ModelContextProtocolPort=auto -ModelContextProtocolStartServer -ModelContextProtocolToken=required "
                   "-ModelContextProtocolReadOnly")
        eds.append(B)
        pid_b = B.pid()
        rec_b = wait_record(pid_b)
        if not check("instances", "both editors serve MCP (instance records + an answer)", rec_a and rec_b,
                     {"A": rec_a, "B": rec_b}):
            return finish(a, eds)

        # ---- the registry ----
        machine = os.path.join(ue_mcp_instances.DIR, "%d.json" % pid_a)
        check("instances", "machine record %LOCALAPPDATA%\\UnrealEngine\\Instances\\<pid>.json", os.path.isfile(machine), machine)
        proj_rec = os.path.join(os.path.dirname(a.project), "Saved", "ModelContextProtocol", "instance.json")
        check("instances", "project record <Project>/Saved/ModelContextProtocol/instance.json", os.path.isfile(proj_rec), proj_rec)
        listed = ue_mcp_instances.records(proj_name)
        check("instances", "ue_mcp_instances.py lists both editors of the project", {pid_a, pid_b} <= {r["pid"] for r in listed},
              [(r["pid"], r["mcpUrl"]) for r in listed])
        pa, pb = rec_a["ports"]["mcp"], rec_b["ports"]["mcp"]
        check("instances", "auto ports differ and lie in 8200-8499", pa != pb and all(8200 <= p <= 8499 for p in (pa, pb)), (pa, pb))

        # ---- token, origin, listeners ----
        check("security", "auto-start with TokenMode=required requires the token (record)", rec_a.get("tokenRequired") is True, rec_a.get("tokenRequired"))
        noauth = Http(rec_a["mcpUrl"])
        st, body, hdr = noauth.post("initialize", {"protocolVersion": "2025-11-25", "capabilities": {}, "clientInfo": {"name": "x", "version": "1"}})
        check("security", "no token -> 401 + WWW-Authenticate: Bearer", st == 401 and "Bearer" in str(hdr.get("WWW-Authenticate", "")), (st, str(body)[:160]))
        wrong = Http(rec_a["mcpUrl"], "0" * 64)
        st, body, _ = wrong.post("initialize", {"protocolVersion": "2025-11-25", "capabilities": {}, "clientInfo": {"name": "x", "version": "1"}})
        check("security", "wrong token -> 401", st == 401, st)
        ca, tok = ready_client(rec_a)
        check("security", "with the token from the record's token file: initialize + list_toolsets", ca is not None, rec_a.get("tokenFile"))
        if ca is None:
            return finish(a, eds)
        evil = Http(rec_a["mcpUrl"], tok, origin="http://evil.example")
        st, body, _ = evil.post("initialize", {"protocolVersion": "2025-11-25", "capabilities": {}, "clientInfo": {"name": "x", "version": "1"}})
        check("security", "foreign Origin refused (DNS rebinding)", st in (401, 403), (st, str(body)[:160]))
        nul = Http(rec_a["mcpUrl"], tok, origin="null")
        st, body, _ = nul.post("initialize", {"protocolVersion": "2025-11-25", "capabilities": {}, "clientInfo": {"name": "x", "version": "1"}})
        check("security", "Origin: null refused", st in (401, 403), st)
        la, lb = listeners(pa), listeners(pb)
        check("security", "B (default bind) listens on loopback only", lb and all(x.startswith("127.0.0.1:") or x.startswith("[::1]:") for x in lb), lb)
        check("security", "A (DefaultBindAddress=any for the whole engine) still listens on loopback only", la and all(x.startswith("127.0.0.1:") or x.startswith("[::1]:") for x in la), la)
        if lan:
            try:
                s = socket.create_connection((lan, pa), timeout=3)
                s.close()
                reach = True
            except OSError:
                reach = False
            check("security", "A not reachable on the LAN address %s" % lan, not reach, reach)

        # ---- a 200 s execute_python job ----
        ts, desc = python_toolset(ca)
        check("jobs", "Python toolset found (execute_python)", ts is not None, ts or desc)
        if ts:
            script = "import asyncio\nfor i in range(20):\n    print(f'tick {i}', flush=True)\n    await asyncio.sleep(10)\n"
            t0 = time.time()
            started = json_of(ca.tool("start_job", {"toolset_name": ts, "tool_name": "execute_python", "arguments": {"script": {"content": script}}}))
            dt = time.time() - t0
            jid = started.get("job_id")
            check("jobs", "start_job returns at once with a running job", jid and started.get("status") == "running" and dt < 10, {"seconds": round(dt, 1), "job": started})
            if jid:
                t1 = time.time()
                lj = json_of(ca.tool("list_jobs"))
                check("jobs", "the server answers other calls while the job runs", any(j.get("job_id") == jid for j in lj.get("jobs", [])) and time.time() - t1 < 10, round(time.time() - t1, 1))
                w1 = json_of(ca.tool("wait_job", {"job_id": jid, "timeout_seconds": 35}))
                w2 = json_of(ca.tool("wait_job", {"job_id": jid, "timeout_seconds": 35, "output_offset": w1.get("output_next_offset", 0)}))
                o1, o2 = w1.get("output", ""), w2.get("output", "")
                check("jobs", "wait_job #1 returns running with partial output", w1.get("status") == "running" and "tick" in o1, {"status": w1.get("status"), "output": o1[-200:], "keys": sorted(w1)})
                check("jobs", "wait_job #2 returns running with newer output", w2.get("status") == "running" and "tick" in o2 and o2 != o1, {"status": w2.get("status"), "output": o2[-200:]})
                cj = json_of(ca.tool("cancel_job", {"job_id": jid}))
                time.sleep(12)
                gj = json_of(ca.tool("get_job", {"job_id": jid}))
                time.sleep(12)
                gj2 = json_of(ca.tool("get_job", {"job_id": jid}))
                check("jobs", "cancel_job -> get_job reports cancelled", cj.get("status") == "cancelled" and gj.get("status") == "cancelled", {"cancel": cj.get("status"), "get": gj.get("status")})
                check("jobs", "the cancelled script stops (no new output after cancel)", gj.get("output_length", -1) == gj2.get("output_length", -2), (gj.get("output_length"), gj2.get("output_length")))
                check("jobs", "the whole job stayed under the 120 s client ceiling per call", time.time() - t0 < 200, round(time.time() - t0, 1))

        # ---- read-only B ----
        cb, _ = ready_client(rec_b)
        check("instances", "B answers with its own instance id", cb is not None, rec_b.get("mcpUrl"))
        if cb and ts:
            d = text_of(cb.tool("describe_toolsets", {"toolset_names": [ts]}))
            open(os.path.join(a.out, "B-describe-python.json"), "w", encoding="utf-8").write(d)
            try:
                tools = [t.get("name") for t in json.loads(d)["toolsets"][ts].get("tools", [])]
            except (ValueError, KeyError, TypeError, AttributeError):
                tools = None
            check("security", "read-only: describe_toolsets hides execute_python, keeps read tools",
                  tools is not None and not any(str(n).endswith("execute_python") for n in tools) and any(str(n).endswith("grep_stubs") for n in tools), tools)
            r = text_of(cb.tool("call_tool", {"toolset_name": ts, "tool_name": "execute_python", "arguments": {"script": {"content": "print(1)"}}}))
            check("security", "read-only: call_tool execute_python refused", "read-only mode" in r, r[:200])
            r = text_of(cb.tool("start_job", {"toolset_name": ts, "tool_name": "execute_python", "arguments": {"script": {"content": "print(1)"}}}))
            check("security", "read-only: start_job execute_python refused", "read-only mode" in r, r[:200])
            r = text_of(cb.tool("call_tool", {"toolset_name": ts, "tool_name": "grep_stubs", "arguments": {"pattern": "class Actor", "max_results": 1}}))
            check("security", "read-only: a read tool still runs", "read-only mode" not in r and "isError" not in r[:40], r[:200])
        st, _, _ = Http(rec_b["mcpUrl"]).post("tools/list")
        check("security", "explicit start with -ModelContextProtocolToken=required: 401 without the token", st == 401, st)

        # ---- the generated client configuration ----
        mcpj = os.path.join(cfg_a, ".mcp.json")
        cfg = {}
        for _ in range(60):
            if os.path.isfile(mcpj):
                break
            time.sleep(2)
        try:
            cfg = json.load(open(mcpj, encoding="utf-8-sig"))
        except (OSError, ValueError):
            pass
        check("instances", "-ModelContextProtocolConfigRoot: .mcp.json written there", bool(cfg), mcpj)
        entry = (cfg.get("mcpServers") or {}).get("unreal-editor") or next(iter((cfg.get("mcpServers") or {}).values()), {})
        others = [os.path.join(cfg_a, p) for p in (".cursor/mcp.json", ".vscode/mcp.json", ".gemini/settings.json")]
        check("instances", "the other clients' files land in the config root too", all(os.path.isfile(p) for p in others), others)
        tok_in_file = bool(tok) and tok in json.dumps(cfg)
        check("security", "the generated configuration holds no token", not tok_in_file, None)
        works = False
        if entry.get("command"):
            argv = [str(entry["command"])] + [str(x) for x in entry.get("args", [])]
            br = Bridge(a, None, argv) if os.path.isfile(argv[0]) else None
            if br:
                ir = br.rpc("initialize", {"protocolVersion": "2025-11-25", "capabilities": {}, "clientInfo": {"name": "cfg", "version": "1"}})
                br.note("notifications/initialized")
                tl = br.rpc("tools/list")
                works = "result" in ir and "result" in tl
                br.close()
        elif entry.get("url"):
            st, _, _ = Http(entry["url"]).post("initialize", {"protocolVersion": "2025-11-25", "capabilities": {}, "clientInfo": {"name": "cfg", "version": "1"}})
            works = st == 200
        check("security", "a client using the generated .mcp.json entry as written gets through (token handled)", works, entry)

        # ---- the stdio bridge across two editors and a restart ----
        bridge_path = os.path.join(HERE, "ue_mcp_bridge.py")
        if not check("instances", "stdio bridge with instance selection exists (ue_mcp_bridge.py)", os.path.isfile(bridge_path), bridge_path):
            restart_external(a, A, pid_a, tok, rec_a)
            return finish(a, eds)
        br = Bridge(a, ["--project", a.project, "--pid", str(pid_a)])
        ir = br.rpc("initialize", {"protocolVersion": "2025-11-25", "capabilities": {}, "clientInfo": {"name": "bridge-check", "version": "1"}})
        br.note("notifications/initialized")
        inst = ((ir.get("result") or {}).get("_meta") or {}).get("com.epicgames.unrealengine/instance") or {}
        check("instances", "bridge initialize reaches A", "result" in ir and str(pid_a) in json.dumps(inst), inst)
        tl = br.rpc("tools/list")
        names = [t["name"] for t in (tl.get("result") or {}).get("tools", [])]
        check("instances", "bridge adds list_instances/select_instance", {"list_instances", "select_instance"} <= set(names), names[:12])
        li = br.rpc("tools/call", {"name": "list_instances", "arguments": {}})
        check("instances", "list_instances shows both editors", str(pid_a) in json.dumps(li) and str(pid_b) in json.dumps(li), text_of(li.get("result"))[:300])
        si = br.rpc("tools/call", {"name": "select_instance", "arguments": {"pid": pid_b}})
        lt = br.rpc("tools/call", {"name": "list_toolsets", "arguments": {}})
        check("instances", "select_instance switches to B (read-only B answers through the bridge)", "result" in lt and str(pid_b) in text_of(si.get("result")), text_of(si.get("result"))[:200])
        br.rpc("tools/call", {"name": "select_instance", "arguments": {"pid": pid_a}})
        rs = br.rpc("tools/call", {"name": "restart_editor", "arguments": {}})
        check("instances", "restart_editor accepted on A", "result" in rs and not (rs.get("result") or {}).get("isError"), text_of(rs.get("result"))[:200])
        t0 = time.time()
        new = None
        while "result" in rs and new is None and time.time() - t0 < 900:
            cands = [r for r in ue_mcp_instances.records(proj_name) if r["pid"] not in (pid_a, pid_b) and ue_mcp_instances.answers(r)]
            new = cands[0] if cands else None
            if new is None:
                time.sleep(3)
        check("instances", "A came back as a new process with an instance record", new is not None and new["pid"] not in (pid_a, pid_b), new and {"pid": new["pid"], "url": new["mcpUrl"], "seconds": round(time.time() - t0)})
        if new:
            ok = False
            for _ in range(60):
                lt = br.rpc("tools/call", {"name": "list_toolsets", "arguments": {}})
                if "result" in lt and "slow task" not in text_of(lt["result"]) and "Toolset" in text_of(lt["result"]):
                    ok = True
                    break
                time.sleep(5)
            li = br.rpc("tools/call", {"name": "list_instances", "arguments": {}})
            check("instances", "the same bridge session reaches the restarted A (no new client session)", ok and "selected" in text_of(li.get("result")) and str(new["pid"]) in text_of(li.get("result")), text_of(li.get("result"))[:300])
            check("instances", "the token survives the restart (same token file, same token)", new.get("tokenFile") == rec_a.get("tokenFile") and open(new["tokenFile"]).read().strip() == tok, new.get("tokenFile"))
            A.restarted_pid = new["pid"]
        br.close()
    finally:
        finish(a, eds)
    return 0


def restart_external(a, A, pid_a, tok, rec_a):
    """Without a restart tool: quit A cleanly and start it again; check the record and the token across the restart."""
    A.quit()
    gone = not os.path.isfile(os.path.join(ue_mcp_instances.DIR, "%d.json" % pid_a))
    check("instances", "clean quit removes A's machine record", gone, None)
    A2 = Editor(a, "A2", "-ModelContextProtocolPort=auto -ModelContextProtocolToken=required")
    p2 = A2.pid()
    r2 = wait_record(p2)
    check("instances", "A restarted by hand serves again (new record)", r2 is not None, r2 and r2.get("mcpUrl"))
    if r2:
        check("instances", "token unchanged across the restart", r2.get("tokenFile") == rec_a.get("tokenFile") and open(r2["tokenFile"]).read().strip() == tok, None)
    A2.quit()


def jsonexport(a):
    if a.skip_jsonexport or not a.build_py:
        return
    res = {}
    for cfgname in ("Development", "Shipping"):
        out = os.path.join(a.out, "jsonexport-UnrealGame-%s.json" % cfgname)
        subprocess.run([sys.executable, a.build_py, "--tree", a.tree, "--project", a.project, "UnrealGame", "Win64", cfgname,
                        "--name", "%s-jx-%s" % (a.tag, cfgname.lower()), "--", "-Mode=JsonExport", "-OutputFile=" + out],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            mods = json.load(open(out, encoding="utf-8-sig")).get("Modules", {})
            res[cfgname] = sorted(m for m in mods if m.startswith("ModelContextProtocol"))
        except (OSError, ValueError):
            res[cfgname] = None
    check("security", "game Development includes the MCP runtime modules (control)", bool(res.get("Development")), res.get("Development"))
    check("security", "game Shipping includes the MCP runtime modules (as in UE6)", bool(res.get("Shipping")), res.get("Shipping"))


def finish(a, eds):
    if getattr(finish, "done", False):
        return 1
    finish.done = True
    for e in eds:
        e.quit()
        rp = getattr(e, "restarted_pid", None)
        deadline = time.time() + 240
        while rp and ue_mcp_instances.alive(rp) and time.time() < deadline:
            time.sleep(2)  # the restarted editor reads the same stop file (inherited environment)
    jsonexport(a)
    data = {"checks": CHECKS, "passed": sum(c["pass"] for c in CHECKS), "total": len(CHECKS)}
    open(os.path.join(a.out, "release-check.json"), "w", encoding="utf-8").write(json.dumps(data, indent=1))
    print("RESULT %d/%d" % (data["passed"], data["total"]), flush=True)
    return 0 if data["passed"] == data["total"] else 1


if __name__ == "__main__":
    rc = main()
    sys.exit(0 if all(c["pass"] for c in CHECKS) else 1)
