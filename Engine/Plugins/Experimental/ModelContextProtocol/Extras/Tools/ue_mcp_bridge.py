# Copyright Epic Games, Inc. All Rights Reserved.
"""Stdio MCP bridge to Unreal editors (UE 5.9, MCP-11 and MCP-14; stdlib only, runs on the engine's own Python).

An MCP client starts this as a stdio server. The bridge finds the editor through the instance registry
(%LOCALAPPDATA%/UnrealEngine/Instances, see ue_mcp_instances.py), sends the bearer token from the record's token file
(the token never appears in a client configuration), and keeps the client's session across editor restarts: when the
editor goes away it waits for the project's next instance, initializes it again and retries the call once.

  python ue_mcp_bridge.py --project <path or name of the .uproject> [--port <preferred port>] [--pid <pid>]
  python ue_mcp_bridge.py --url http://127.0.0.1:<port>/mcp [--token-file <file>]

Two tools are added to the editor's list:
  list_instances    the live MCP instances of this machine (or of --project), with the one in use marked
  select_instance   {"pid": N} or {"port": N}: talk to another editor from now on (for example a second editor of the
                    same project started with -ModelContextProtocolPort=auto)
The editor generates this entry itself (ModelContextProtocol.GenerateClientConfig) when its server needs the token.
"""
import argparse, json, os, sys, threading, time, urllib.error, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import ue_mcp_instances  # noqa: E402

LOCAL_TOOLS = [
    {"name": "list_instances",
     "description": "List the Unreal processes on this machine that serve MCP (pid, project, URL, read-only, start time); "
                    "the one this bridge talks to has selected=true.",
     "inputSchema": {"type": "object", "properties": {}},
     "annotations": {"readOnlyHint": True}},
    {"name": "select_instance",
     "description": "Talk to another Unreal process from now on, chosen by pid or port (see list_instances). The bridge "
                    "initializes it and keeps your session.",
     "inputSchema": {"type": "object", "properties": {"pid": {"type": "number"}, "port": {"type": "number"}}},
     "annotations": {"readOnlyHint": True}},
]
RESTART_WAIT = 600


def log(*a):
    if VERBOSE:
        print("[ue_mcp_bridge]", *a, file=sys.stderr, flush=True)


VERBOSE = False


class Upstream:
    def __init__(self, url, token):
        self.url, self.token = url, token
        self.session = self.version = None

    def post(self, body, timeout=3600):
        req = urllib.request.Request(self.url, data=json.dumps(body).encode(), method="POST")
        req.add_header("Content-Type", "application/json")
        req.add_header("Accept", "application/json, text/event-stream")
        if self.session:
            req.add_header("Mcp-Session-Id", self.session)
        if self.version:
            req.add_header("Mcp-Protocol-Version", self.version)
        if self.token:
            req.add_header("Authorization", "Bearer " + self.token)
        with urllib.request.urlopen(req, timeout=timeout) as r:
            self.session = r.headers.get("Mcp-Session-Id") or self.session
            ctype = r.headers.get("Content-Type", "")
            text = r.read().decode("utf-8", "replace")
        if not text.strip():
            return []
        if "event-stream" in ctype:
            out = []
            for line in text.splitlines():
                if line.startswith("data:") and line[5:].strip():
                    try:
                        out.append(json.loads(line[5:].strip()))
                    except ValueError:
                        pass
            return out
        return [json.loads(text)]

    def close(self):
        if not self.session:
            return
        req = urllib.request.Request(self.url, method="DELETE")
        req.add_header("Mcp-Session-Id", self.session)
        if self.token:
            req.add_header("Authorization", "Bearer " + self.token)
        try:
            urllib.request.urlopen(req, timeout=2).close()
        except (urllib.error.URLError, OSError):
            pass


class Bridge:
    def __init__(self, a):
        self.a = a
        self.out_lock = threading.Lock()
        self.lock = threading.RLock()
        self.up = None
        self.record = None
        self.init_params = None
        self.want_pid, self.want_port = a.pid, a.port
        self.read_only_tools = set()

    # ---- output ----
    def send(self, msg):
        with self.out_lock:
            sys.stdout.write(json.dumps(msg) + "\n")
            sys.stdout.flush()

    # ---- instance selection ----
    def candidates(self):
        return ue_mcp_instances.records(self.a.project) if self.a.project else ue_mcp_instances.records()

    def pick(self, strict):
        """The wanted pid, else the wanted port, else (unless strict) the project's newest instance."""
        recs = [r for r in self.candidates() if ue_mcp_instances.answers(r)]
        for key, want in (("pid", self.want_pid), ("port", self.want_port)):
            if want:
                for r in recs:
                    if (r.get("pid") if key == "pid" else (r.get("ports") or {}).get("mcp")) == want:
                        return r
        if strict and (self.want_pid or self.want_port):
            return None
        return recs[0] if recs else None

    def token_for(self, rec):
        path = self.a.token_file or (rec or {}).get("tokenFile")
        if path and (self.a.token_file or (rec or {}).get("tokenRequired")):
            try:
                return open(path, encoding="utf-8").read().strip()
            except OSError:
                return None
        return None

    def by_url(self):
        """--url: the live record serving that URL (it names the token file a token server needs), else the bare URL."""
        want = self.a.url.rstrip("/").lower()
        for r in ue_mcp_instances.records():
            if (r.get("mcpUrl") or "").rstrip("/").lower() == want and ue_mcp_instances.answers(r):
                return r
        return {"mcpUrl": self.a.url}

    def connect(self, wait, strict=None):
        """(Re)connects to the chosen instance and initializes it with the client's own initialize params.
        strict=True never falls back to another instance than the wanted pid/port (select_instance)."""
        with self.lock:
            start = time.time()
            deadline = start + wait
            while True:
                if self.a.url:
                    rec = self.by_url()
                else:
                    # A restarting editor comes back on its port: wait for it there for the first half of the wait
                    # rather than switching to another editor of the same project.
                    rec = self.pick(strict=strict if strict is not None else
                                    (self.init_params is not None and time.time() < start + wait / 2))
                if rec:
                    up = Upstream(rec["mcpUrl"], self.token_for(rec))
                    try:
                        params = self.init_params or {"protocolVersion": "2025-11-25", "capabilities": {},
                                                      "clientInfo": {"name": "ue_mcp_bridge", "version": "1"}}
                        res = up.post({"jsonrpc": "2.0", "id": "ue59-bridge-init", "method": "initialize", "params": params}, timeout=60)
                        result = next((m.get("result") for m in res if m.get("id") == "ue59-bridge-init"), None)
                        if result:
                            up.version = result.get("protocolVersion")
                            up.post({"jsonrpc": "2.0", "method": "notifications/initialized"}, timeout=30)
                            if self.up:
                                self.up.close()
                            self.up, self.record = up, rec
                            if rec.get("pid"):
                                self.want_pid = rec["pid"]
                                self.want_port = (rec.get("ports") or {}).get("mcp") or self.want_port
                            log("connected to", rec.get("pid"), rec["mcpUrl"])
                            return result
                    except (urllib.error.URLError, OSError, ValueError) as e:
                        log("connect failed:", e)
                if time.time() >= deadline:
                    return None
                # The selected editor is gone (restart): follow the project to its next process on the same port, else any.
                if self.record and self.record.get("pid") and not ue_mcp_instances.alive(self.record["pid"]):
                    self.want_pid = None
                time.sleep(2)

    # ---- requests ----
    def forward(self, msg, retry=True):
        if self.up is None and not self.connect(RESTART_WAIT if self.init_params else 60):
            raise ConnectionError("no Unreal MCP server found")
        up = self.up
        try:
            return up.post(msg)
        except urllib.error.HTTPError as e:
            body = e.read().decode("utf-8", "replace")
            if retry and e.code in (401, 404, 400) and ("session" in body.lower() or e.code != 400):
                log("upstream said", e.code, "- reconnecting")
                with self.lock:
                    if self.up is up:
                        self.up = None
                return self.forward(msg, retry=False)
            try:
                return [json.loads(body)]
            except ValueError:
                raise ConnectionError("HTTP %d from Unreal: %s" % (e.code, body[:200]))
        except (urllib.error.URLError, OSError) as e:
            if not retry:
                raise ConnectionError(str(e))
            if not self.replay_safe(msg):
                # The call may have run before the connection broke: never run it twice (spawn, save, execute_python).
                with self.lock:
                    if self.up is up:
                        self.up = None
                raise ConnectionError("the connection to Unreal broke during this call (%s); it may or may not have run. "
                                      "Check the editor's state before calling it again." % e)
            log("upstream unreachable (%s) - waiting for the editor" % e)
            with self.lock:
                if self.up is up:
                    self.up = None
            return self.forward(msg, retry=False)

    def replay_safe(self, msg):
        """A request that may be sent again after a broken connection: lists, and calls of tools marked read-only."""
        method = msg.get("method")
        if method != "tools/call":
            return method in ("ping", "tools/list", "resources/list", "resources/templates/list", "prompts/list")
        return (msg.get("params") or {}).get("name") in self.read_only_tools

    def local_tool(self, msg, name, args):
        if name == "list_instances":
            rows = []
            for r in self.candidates():
                rows.append({"pid": r.get("pid"), "project": r.get("project"), "url": r.get("mcpUrl"),
                             "kind": r.get("kind"), "readOnly": r.get("readOnly"), "tokenRequired": r.get("tokenRequired"),
                             "started": r.get("startTimeUtc"),
                             "selected": bool(self.record and r.get("pid") == self.record.get("pid"))})
            text = json.dumps({"instances": rows}, indent=1)
            return {"jsonrpc": "2.0", "id": msg["id"], "result": {"content": [{"type": "text", "text": text}]}}
        pid, port = args.get("pid"), args.get("port")
        with self.lock:
            old = (self.want_pid, self.want_port)
            self.want_pid, self.want_port = (int(pid) if pid else None), (int(port) if port else None)
            matched = [r for r in self.candidates() if (pid and r.get("pid") == int(pid)) or (port and (r.get("ports") or {}).get("mcp") == int(port))]
            if not matched or not self.connect(10, strict=True):
                self.want_pid, self.want_port = old
                return {"jsonrpc": "2.0", "id": msg["id"], "result": {"isError": True, "content": [
                    {"type": "text", "text": "No live MCP instance with %s; see list_instances." % json.dumps(args)}]}}
        self.send({"jsonrpc": "2.0", "method": "notifications/tools/list_changed"})
        text = "selected pid %s (%s)" % (self.record.get("pid"), self.record.get("mcpUrl"))
        return {"jsonrpc": "2.0", "id": msg["id"], "result": {"content": [{"type": "text", "text": text}]}}

    def handle(self, msg):
        method, rid = msg.get("method"), msg.get("id")
        try:
            if method == "initialize":
                self.init_params = msg.get("params")
                result = self.connect(60)
                if result is None:
                    raise ConnectionError("no Unreal MCP server found for %s" % (self.a.project or self.a.url or "this machine"))
                self.send({"jsonrpc": "2.0", "id": rid, "result": result})
                return
            if method == "notifications/initialized":
                return  # the bridge already sent it upstream
            if method == "tools/call" and (msg.get("params") or {}).get("name") in ("list_instances", "select_instance"):
                self.send(self.local_tool(msg, msg["params"]["name"], msg["params"].get("arguments") or {}))
                return
            replies = self.forward(msg)
            for reply in replies:
                if method == "tools/list" and reply.get("id") == rid and isinstance(reply.get("result"), dict) \
                        and not (msg.get("params") or {}).get("cursor"):
                    reply["result"].setdefault("tools", []).extend(LOCAL_TOOLS)
                if method == "tools/list" and isinstance(reply.get("result"), dict):
                    self.read_only_tools.update(t.get("name") for t in reply["result"].get("tools", [])
                                                if (t.get("annotations") or {}).get("readOnlyHint") is True)
                self.send(reply)
        except Exception as e:  # pylint: disable=broad-except
            if rid is not None:
                self.send({"jsonrpc": "2.0", "id": rid, "error": {"code": -32603, "message": "ue_mcp_bridge: %s" % e}})

    def run(self):
        for line in sys.stdin:
            line = line.strip()
            if not line:
                continue
            try:
                msg = json.loads(line)
            except ValueError:
                continue
            if msg.get("method") == "initialize":
                self.handle(msg)  # in order: everything else needs the connection
            else:
                threading.Thread(target=self.handle, args=(msg,), daemon=True).start()
        if self.up:
            self.up.close()


def main():
    global VERBOSE
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--project")
    ap.add_argument("--port", type=int)
    ap.add_argument("--pid", type=int)
    ap.add_argument("--url")
    ap.add_argument("--token-file")
    ap.add_argument("-v", action="store_true")
    a = ap.parse_args()
    VERBOSE = a.v
    if sys.platform == "win32":
        sys.stdin.reconfigure(encoding="utf-8")
        sys.stdout.reconfigure(encoding="utf-8", newline="\n")
    Bridge(a).run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
