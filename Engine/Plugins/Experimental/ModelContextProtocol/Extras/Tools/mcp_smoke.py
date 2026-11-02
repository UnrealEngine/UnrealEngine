"""MCP live smoke for UE 5.9 (MCP-26 core; stdlib only).

  python mcp_smoke.py [--url http://127.0.0.1:8114/mcp | --project <name>] [--token-file <path>] [--jobs] [--expect-401]
                      [--read-only-check <toolset>.<write tool>] [--out result.json]

Checks: initialize (instance _meta), tools/list, list_toolsets, ListSkills through call_tool; with --jobs: start_job,
wait_job, get_job, list_jobs; --expect-401: a request without the token is refused with 401; --read-only-check: the named
write tool is refused. Exit 0 when every check passed. --project finds the URL in the instance records
(ue_mcp_instances.py).
"""
import argparse, json, os, subprocess, sys, time, urllib.error, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))


class Client:
    def __init__(self, url, token=None):
        self.url, self.token, self.session, self.version = url, token, None, None
        self.next_id = 1

    def post(self, method, params=None, notify=False, with_token=True):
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
        if self.token and with_token:
            req.add_header("Authorization", "Bearer " + self.token)
        try:
            with urllib.request.urlopen(req, timeout=120) as r:
                text = r.read().decode("utf-8", "replace")
                self.session = r.headers.get("Mcp-Session-Id") or self.session
                ctype = r.headers.get("Content-Type", "")
                status = r.status
        except urllib.error.HTTPError as e:
            return e.code, e.read().decode("utf-8", "replace")
        if "event-stream" in ctype:
            data = [l[5:].strip() for l in text.splitlines() if l.startswith("data:")]
            text = data[-1] if data else ""
        return status, (json.loads(text) if text.strip() else None)

    def call(self, tool, args=None, toolset=None):
        params = {"tool_name": tool, "arguments": args or {}}
        if toolset:
            params["toolset_name"] = toolset
        status, res = self.post("tools/call", {"name": "call_tool", "arguments": params})
        return res.get("result", res.get("error")) if isinstance(res, dict) else {"status": status, "body": res}

    def top(self, tool, args=None):
        status, res = self.post("tools/call", {"name": tool, "arguments": args or {}})
        return res.get("result", res.get("error")) if isinstance(res, dict) else {"status": status, "body": res}


def json_of(result):
    """The JSON a job tool returned as text, or {"error": <text>} when it returned an error message instead."""
    text = text_of(result)
    try:
        return json.loads(text)
    except ValueError:
        return {"error": text[:500]}


def text_of(result):
    try:
        return "".join(c.get("text", "") for c in result.get("content", []))
    except AttributeError:
        return json.dumps(result)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--url")
    ap.add_argument("--project")
    ap.add_argument("--token-file")
    ap.add_argument("--jobs", action="store_true")
    ap.add_argument("--expect-401", action="store_true")
    ap.add_argument("--read-only-check")
    ap.add_argument("--read-only-bypass", action="store_true", help="in read-only mode, start_job and call_tool->cancel_job must be refused")
    ap.add_argument("--out")
    ap.add_argument("--wait", type=float, default=600)
    a = ap.parse_args()
    url = a.url
    out_record = {}
    if not url:
        r = subprocess.run([sys.executable, os.path.join(HERE, "ue_mcp_instances.py"), "wait", "--project", a.project or "",
                            "--timeout", str(a.wait)], capture_output=True, text=True)
        lines = r.stdout.strip().splitlines()
        record = {}
        if r.returncode == 0 and lines:
            try:
                record = json.loads(lines[-1])
            except ValueError:
                record = {}
        url = record.get("mcpUrl")
        if record.get("tokenRequired") and not a.token_file:
            a.token_file = record.get("tokenFile")
        out_record = record
        if not url:
            print(json.dumps({"error": "no MCP server found for project %r within %s s" % (a.project, a.wait)}))
            return 1
    token = open(a.token_file, encoding="utf-8").read().strip() if a.token_file else None
    c = Client(url, token)
    checks, out = {}, {"url": url}

    deadline = time.time() + a.wait
    while True:
        try:
            status, init = c.post("initialize", {"protocolVersion": "2025-11-25", "capabilities": {},
                                                  "clientInfo": {"name": "ue59-mcp-smoke", "version": "1"}})
            break
        except (urllib.error.URLError, ConnectionError):
            if time.time() > deadline:
                print(json.dumps({"error": "no server at " + str(url)})); return 1
            time.sleep(3)
    checks["initialize"] = status == 200 and isinstance(init, dict) and "result" in init
    if not checks["initialize"]:
        out["initialize"] = {"status": status, "body": init}
        print(json.dumps({"checks": checks, **out}, indent=1)); return 1
    c.version = init["result"]["protocolVersion"]
    out["instance"] = init["result"].get("_meta", {}).get("com.epicgames.unrealengine/instance")
    c.post("notifications/initialized", notify=True)
    # Right after start-up the server can answer initialize before the registry has registered its tools.
    for _ in range(30):
        status, tl = c.post("tools/list")
        if status == 200 and isinstance(tl, dict) and "result" in tl:
            break
        time.sleep(2)
    else:
        out["tools/list"] = {"status": status, "body": str(tl)[:300]}
        print(json.dumps({"checks": {"tools/list": False}, **out}, indent=1)); return 1
    names = [t["name"] for t in tl["result"]["tools"]]
    # The editor refuses tool calls while a start-up slow task runs (asset scans, shader maps): wait for it to end.
    for _ in range(90):
        if "slow task" not in text_of(c.top("list_toolsets")):
            break
        time.sleep(2)
    out["tools"] = names
    checks["tools/list"] = "call_tool" in names
    out["list_toolsets"] = text_of(c.top("list_toolsets"))[:800]
    checks["list_toolsets"] = "AgentSkillToolset" in out["list_toolsets"]
    skills = c.call("ListSkills", {}, "ToolsetRegistry.AgentSkillToolset")
    out["ListSkills"] = text_of(skills)[:1500]
    checks["markdown skills listed"] = "/Skills/ModelContextProtocol/unreal-mcp" in out["ListSkills"]
    if a.jobs:
        checks["job tools listed"] = all(n in names for n in ("start_job", "get_job", "wait_job", "cancel_job", "list_jobs"))
        started = json_of((c.top("start_job", {"toolset_name": "ToolsetRegistry.AgentSkillToolset",
                                                         "tool_name": "GetSkills",
                                                         "arguments": {"SkillPaths": ["/Skills/ModelContextProtocol/unreal-mcp"]}})))
        out["start_job"] = started
    if a.jobs and "job_id" not in started:
        checks["job started"] = False
    elif a.jobs:
            waited = json_of((c.top("wait_job", {"job_id": started["job_id"], "timeout_seconds": 30})))
            out["wait_job"] = {k: v for k, v in waited.items() if k != "result"}
            checks["job succeeded"] = waited.get("status") == "succeeded" and "Skill file:" in json.dumps(waited.get("result"))
            got = json_of((c.top("get_job", {"job_id": started["job_id"]})))
            checks["get_job"] = got.get("status") == "succeeded"
            listed = json_of((c.top("list_jobs")))
            checks["list_jobs"] = any(j["job_id"] == started["job_id"] for j in listed.get("jobs", []))
    if a.expect_401:
        status, body = c.post("tools/list", with_token=False)
        out["without_token"] = {"status": status, "body": str(body)[:300]}
        checks["401 without token"] = status == 401
    if a.read_only_check and not out_record.get("readOnly"):
        # Calling a write tool on a server that is not read-only would change the project.
        checks["read-only check skipped: the server is not in read-only mode"] = False
    elif a.read_only_check:
        toolset, tool = a.read_only_check.rsplit(".", 1)
        res = c.call(tool, {"FolderPath": "/Game/UE59Smoke", "AssetName": "S", "Description": "d", "Details": {"Instructions": "i"}}, toolset)
        out["read_only_refusal"] = text_of(res)[:300]
        described = text_of(c.top("describe_toolsets", {"toolset_names": [toolset]}))
        checks["read-only hides the write tool"] = (tool not in described) and ("ListSkills" in described)
        checks["read-only refuses a write tool"] = "read-only mode" in out["read_only_refusal"]
    if a.read_only_bypass:
        direct = text_of(c.top("start_job", {"toolset_name": "ToolsetRegistry.AgentSkillToolset", "tool_name": "CreateSkill", "arguments": {}}))
        checks["read-only refuses start_job"] = "read-only mode" in direct
        empty = text_of(c.top("start_job", {"tool_name": "cancel_job", "arguments": {"job_id": "x"}}))
        checks["read-only refuses start_job with an empty toolset"] = "read-only mode" in empty
        forwarded = text_of(c.call("cancel_job", {"job_id": "x"}))
        checks["read-only refuses call_tool -> top-level write tool"] = "read-only mode" in forwarded
        out["read_only_bypass"] = {"start_job": direct[:200], "empty_toolset": empty[:200], "call_tool": forwarded[:200]}
    out["checks"] = checks
    text = json.dumps(out, indent=1)
    if a.out:
        open(a.out, "w", encoding="utf-8").write(text)
    print(text)
    return 0 if all(checks.values()) else 1


if __name__ == "__main__":
    sys.exit(main())
