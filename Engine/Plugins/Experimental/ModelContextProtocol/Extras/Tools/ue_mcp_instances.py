"""Find the Unreal processes that serve MCP on this machine (UE 5.9, MCP-11; stdlib only).

Every editor, game or commandlet whose MCP server is listening writes an instance record
(%LOCALAPPDATA%/UnrealEngine/Instances/<pid>.json, and <Project>/Saved/ModelContextProtocol/instance.json) and removes it
when the server stops. A crashed process leaves its record behind: this tool drops records whose process is gone.

  python ue_mcp_instances.py list [--project <name or .uproject path>]       one JSON object per live instance
  python ue_mcp_instances.py wait --project <...> [--timeout 600]            wait until the project's MCP server answers
                                                                              initialize; prints its record
  python ue_mcp_instances.py url  --project <...>                            print the MCP URL of the newest live instance
"""
import argparse, json, os, sys, time, urllib.error, urllib.request

def _user_dir():
    # Mirrors the C++ side: %LOCALAPPDATA% when set on any platform, else FPlatformProcess::UserSettingsDir().
    if os.environ.get("LOCALAPPDATA"):
        return os.environ["LOCALAPPDATA"]
    if sys.platform == "win32":
        return os.path.expanduser("~")
    if sys.platform == "darwin":
        return os.path.expanduser("~/Library/Application Support/Epic")
    return os.path.expanduser("~/.config/Epic")


DIR = os.path.join(_user_dir(), "UnrealEngine", "Instances")


def alive(pid):
    if sys.platform == "win32":
        import ctypes
        from ctypes import wintypes
        k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        k32.OpenProcess.restype = wintypes.HANDLE
        k32.OpenProcess.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
        k32.GetExitCodeProcess.argtypes = (wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD))
        k32.CloseHandle.argtypes = (wintypes.HANDLE,)
        handle = k32.OpenProcess(0x1000, False, int(pid))  # PROCESS_QUERY_LIMITED_INFORMATION
        if not handle:
            # ERROR_INVALID_PARAMETER: no such process. Anything else (access denied): treat as alive.
            return ctypes.get_last_error() != 87
        code = wintypes.DWORD()
        ok = k32.GetExitCodeProcess(handle, ctypes.byref(code))
        k32.CloseHandle(handle)
        return not ok or code.value == 259  # STILL_ACTIVE
    try:
        os.kill(int(pid), 0)
        return True
    except OSError:
        return False


def records(project=None):
    out = []
    if not os.path.isdir(DIR):
        return out
    for name in os.listdir(DIR):
        if not name.endswith(".json"):
            continue
        path = os.path.join(DIR, name)
        try:
            with open(path, encoding="utf-8-sig") as f:
                rec = json.load(f)
        except (OSError, ValueError):
            continue
        if not alive(rec.get("pid", 0)):
            if "mcpUrl" in rec:  # only the MCP plugin's own records; Core's (AIX-17) are Core's to clean
                try:
                    os.remove(path)  # stale: the process is gone
                except OSError:
                    pass
            continue
        # Core's agent-mode records (AIX-17) use "mcp_url" and ports.mcp; the MCP plugin's own use "mcpUrl".
        port = (rec.get("ports") or {}).get("mcp") or 0
        url = (rec.get("mcpUrl") or rec.get("mcp_url")) if port > 0 else None
        if not url:
            continue  # this process serves no MCP
        rec["mcpUrl"] = url
        if project:
            p = project.replace("\\", "/").lower()
            if p not in (rec.get("project", "").replace("\\", "/").lower(), rec.get("projectName", "").lower()):
                continue
        out.append(rec)
    out.sort(key=lambda r: r.get("startTimeUtc", ""), reverse=True)
    return out


def answers(rec):
    body = {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {
        "protocolVersion": "2025-11-25", "capabilities": {}, "clientInfo": {"name": "ue_mcp_instances", "version": "1"}}}
    req = urllib.request.Request(rec["mcpUrl"], data=json.dumps(body).encode(), method="POST")
    req.add_header("Content-Type", "application/json")
    req.add_header("Accept", "application/json, text/event-stream")
    try:
        with urllib.request.urlopen(req, timeout=10) as r:
            session = r.headers.get("Mcp-Session-Id")
            if session:  # do not leave a session behind per probe
                d = urllib.request.Request(rec["mcpUrl"], method="DELETE")
                d.add_header("Mcp-Session-Id", session)
                try:
                    urllib.request.urlopen(d, timeout=5).close()
                except (urllib.error.URLError, OSError):
                    pass
            return r.status == 200
    except urllib.error.HTTPError as e:
        return e.code == 401  # listening, needs the token
    except (urllib.error.URLError, OSError):
        return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("command", choices=["list", "wait", "url"])
    ap.add_argument("--project")
    ap.add_argument("--timeout", type=float, default=600)
    a = ap.parse_args()
    if a.command == "list":
        for rec in records(a.project):
            print(json.dumps(rec))
        return 0
    if a.command == "url":
        recs = records(a.project)
        if not recs:
            return 1
        print(recs[0]["mcpUrl"])
        return 0
    deadline = time.time() + a.timeout
    while time.time() < deadline:
        for rec in records(a.project):
            if answers(rec):
                print(json.dumps(rec))
                return 0
        time.sleep(2)
    print(json.dumps({"error": "timeout", "project": a.project}))
    return 1


if __name__ == "__main__":
    sys.exit(main())
