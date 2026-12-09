# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
"""Mock of the Fab hosted content service and its storage, for the Artifact Downloader tests.

Standard library only. Plain http on 127.0.0.1. Run with the engine Python:

    python artifact_mock_server.py --dir <folder> [--parent-pid <pid>] [--idle-timeout <seconds>] [--port 0]

Files in --dir:

    ready.json      Written once the server listens: {"port": 51234, "pid": 1234}.
    config.json     Written by the test: {"sequence": 3, "config": {...}}. Read every 25 ms. A new sequence
                    replaces the config and resets fault counters and accepted agreements.
                    Links already given out keep their bytes.
    applied.json    Written once a sequence is in use: {"sequence": 3, "error": null}.
                    A config that is refused is not used and "error" says why.
    requests.jsonl  One line per request, written before the reply:
                    {"seq": 1, "call": "storage", "id": "...", "status": 206, "token": false}.
                    call: item, download-info, agreement, agreement-check, agreement-accept, storage or unknown.
                    id: item or agreement id, or the link id for storage. status: 0 when dropped with no reply.
                    token: true when the request had "Authorization: Bearer <token>".
    server.log      Diagnostics.

Exits when the parent process is gone, or after --idle-timeout seconds with no request and no new config.

Config, every key optional:

    {
      "items": {
        "mh": {
          "agreements": ["eula"],
          "ranges": {"^1.0.0": "1.2.1"},   # Version to answer for a range, by its text. null: nothing fits.
          # Made-up bytes. Seed default: "<item>:<version>". Labels default: none.
          "files": [{"version": "1.2.1", "labels": ["LIVE"], "size": 300000, "seed": 7}]
        }
      },
      "agreements": {"eula": {"version": 2, "body": "Text"}},
      "accepted": {"eula": 1},             # Already accepted on the service. One user.
      "faults": [...]                      # The first rule that fires is used.
    }

download-info answers the version "ranges" maps the asked text to, else the file with exactly that version text.
With no version it answers the first file labelled LIVE.
Storage answers 400 to any request with an Authorization header, before any fault.
agreement-check and agreement-accept without "Authorization: Bearer <token>" get 401 auth_required, before any fault.
The other service calls work without a token. download-info then counts only the agreements the request
lists as acceptEulas=<id>:<version>, not "accepted".

A fault rule:

    Match:   "call" (as in the log, or "any", the default), "id".
             "times": N   fire N times, then stop. Missing: every time.
    Effects: "delay": s           wait before replying.
             "drop": true         close the connection with no reply.
             "status": n          error reply. Service: {"detail", "code", "agreements"} from "detail" (default
                                  "Injected error."), "code" and "agreements" ([{"id", "version"}]), each only if
                                  given. 429 and 503 have no body. Storage: no body.
             "retryAfter": v      Retry-After header, with "status".
             "linkUrl": text      download-info: answer this url.
             "dropAt": n          storage: close the stream after byte n of the file.
             "corrupt": true      storage: wrong bytes, right length.
             "bytesPerSecond": n  storage: slow stream.
"""

import argparse
import ctypes
import datetime
import functools
import hashlib
import json
import os
import random
import re
import socket
import sys
import threading
import time
import traceback
import urllib.parse
import uuid
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

API_PREFIX = "/api/ue/content/"
STORAGE_PREFIX = "/storage/"
CHUNK_SIZE = 65536
CORRUPT_TABLE = bytes(value ^ 0x5A for value in range(256))


# ---------------------------------------------------------------- file bytes

@functools.lru_cache(maxsize=64)
def seeded_chunk(seed, index):
    return random.Random("adm-mock:%s:%d" % (seed, index)).randbytes(CHUNK_SIZE)


def seeded_bytes(seed, start, end):
    """Yields the bytes in [start, end)."""
    position = start
    while position < end:
        offset = position % CHUNK_SIZE
        take = min(CHUNK_SIZE - offset, end - position)
        yield seeded_chunk(seed, position // CHUNK_SIZE)[offset:offset + take]
        position += take


@functools.lru_cache(maxsize=256)
def seeded_sha256(seed, size):
    digest = hashlib.sha256()
    for data in seeded_bytes(seed, 0, size):
        digest.update(data)
    return digest.hexdigest()


def file_bytes(item_id, entry):
    """(seed, size) of a config file entry."""
    return str(entry.get("seed", "%s:%s" % (item_id, entry["version"]))), int(entry.get("size", 0))


# ---------------------------------------------------------------- state

class Reply:
    def __init__(self, status, value=None, headers=None):
        self.status = status
        self.body = b"" if value is None else json.dumps(value).encode("utf-8")
        self.content_type = None if value is None else "application/json"
        self.headers = dict(headers or {})
        self.drop = False
        # Storage: (seed, size, start, end).
        self.stream = None


class MockState:
    def __init__(self, folder, idle_timeout):
        self.folder = folder
        self.idle_timeout = idle_timeout
        self.lock = threading.Lock()
        self.log_lock = threading.Lock()
        self.config = {}
        self.sequence = None
        self.raw_config = None
        self.fired = []
        self.accepted = {}
        # Link id to (seed, size).
        self.links = {}
        self.request_seq = 0
        self.last_activity = time.monotonic()
        self.port = 0

    def log(self, message):
        line = "%s %s\n" % (datetime.datetime.now().isoformat(timespec="milliseconds"), message)
        with self.log_lock:
            with open(os.path.join(self.folder, "server.log"), "a", encoding="utf-8") as file:
                file.write(line)

    def touch(self):
        self.last_activity = time.monotonic()

    def poll_config(self):
        try:
            with open(os.path.join(self.folder, "config.json"), "r", encoding="utf-8-sig") as file:
                raw = file.read()
        except OSError:
            return
        if not raw or raw == self.raw_config:
            return
        try:
            wrapper = json.loads(raw)
        except ValueError:
            # Probably still being written.
            return
        self.raw_config = raw
        if not isinstance(wrapper, dict) or "sequence" not in wrapper or wrapper["sequence"] == self.sequence:
            return
        sequence = wrapper["sequence"]
        config = wrapper.get("config", {})
        error = None
        if not isinstance(config, dict):
            error = "config is not an object"
        elif not isinstance(config.get("faults", []), (list, type(None))) or not all(
                isinstance(rule, dict) for rule in config.get("faults") or []):
            error = "faults is not a list of objects"
        if error is None:
            with self.lock:
                self.config = config
                self.fired = [0] * len(config.get("faults") or [])
                self.accepted = dict(config.get("accepted") or {})
        self.sequence = sequence
        self.log("config %s %s" % (sequence, "applied" if error is None else "refused: " + error))
        self.touch()
        write_json_atomic(os.path.join(self.folder, "applied.json"), {"sequence": sequence, "error": error})

    def pick_fault(self, call, ident):
        with self.lock:
            for index, rule in enumerate(self.config.get("faults") or []):
                if rule.get("call", "any") not in ("any", call) or ("id" in rule and rule["id"] != ident):
                    continue
                if rule.get("times") is not None and self.fired[index] >= int(rule["times"]):
                    continue
                self.fired[index] += 1
                return rule
        return {}

    def log_request(self, call, ident, status, token):
        with self.lock:
            self.request_seq += 1
            entry = {"seq": self.request_seq, "call": call, "id": ident, "status": status, "token": token}
        with self.log_lock:
            with open(os.path.join(self.folder, "requests.jsonl"), "a", encoding="utf-8") as file:
                file.write(json.dumps(entry, separators=(",", ":")) + "\n")


def write_json_atomic(path, value):
    temp = "%s.%s.tmp" % (path, uuid.uuid4().hex[:8])
    with open(temp, "w", encoding="utf-8") as file:
        json.dump(value, file)
    # The reader may hold the file open for a moment.
    for _ in range(100):
        try:
            os.replace(temp, path)
            return
        except PermissionError:
            time.sleep(0.01)
    os.remove(temp)


# ---------------------------------------------------------------- handler

class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "ArtifactMockServer/2.0"
    state = None

    def log_message(self, format, *args):
        self.state.log("%s %s" % (self.address_string(), format % args))

    def do_GET(self):
        self.handle_request()

    def do_POST(self):
        self.handle_request()

    def handle_request(self):
        state = self.state
        state.touch()
        try:
            self.connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        except OSError:
            pass
        split = urllib.parse.urlsplit(self.path)
        length = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(length) if length > 0 else b""
        call, ident = classify(self.command, urllib.parse.unquote(split.path))

        token = has_bearer_token(self.headers.get("Authorization"))
        rule = {}
        if call == "storage" and self.headers.get("Authorization") is not None:
            # Storage links are signed. A token must never go there.
            reply = Reply(400)
        elif call in ("agreement-check", "agreement-accept") and not token:
            # What a user accepted is kept per account.
            reply = error_reply(401, "Authentication credentials were not provided.", "auth_required")
        else:
            rule = state.pick_fault(call, ident)
            try:
                reply = self.build_reply(call, ident, urllib.parse.parse_qsl(split.query), body, rule, token)
            except Exception:
                state.log("handler error: %s" % traceback.format_exc())
                reply = Reply(500, {"detail": "Mock server error."})

        state.log_request(call, ident, 0 if reply.drop else reply.status, token)
        if rule.get("delay"):
            time.sleep(float(rule["delay"]))
        self.send_reply(reply, rule)

    def build_reply(self, call, ident, query, body, rule, token):
        with self.state.lock:
            config = self.state.config
        if rule.get("drop"):
            reply = Reply(0)
            reply.drop = True
            return reply
        if "status" in rule:
            headers = {} if rule.get("retryAfter") is None else {"Retry-After": str(rule["retryAfter"])}
            if call == "storage":
                return Reply(int(rule["status"]), None, headers)
            return error_reply(
                int(rule["status"]), rule.get("detail", "Injected error."), rule.get("code"), rule.get("agreements"), headers)
        if call == "storage":
            return self.storage_reply(ident)
        if call == "item":
            return self.item_reply(config, ident)
        if call == "download-info":
            return self.download_info_reply(config, ident, query, rule, token)
        if call == "unknown":
            return error_reply(404, "Not found.")
        return self.agreement_reply(config, call, ident, body)

    def item_reply(self, config, item_id):
        item = (config.get("items") or {}).get(item_id)
        if item is None:
            return error_reply(404, "Not found.", "item_not_found")
        files = []
        for entry in item.get("files") or []:
            seed, size = file_bytes(item_id, entry)
            files.append({
                "version": entry["version"],
                "labels": list(entry.get("labels") or []),
                "size": size,
                "sha256": seeded_sha256(seed, size),
            })
        return Reply(200, {"id": item_id, "agreements": list(item.get("agreements") or []), "files": files})

    def download_info_reply(self, config, item_id, query, rule, token):
        item = (config.get("items") or {}).get(item_id)
        if item is None:
            return error_reply(404, "Not found.", "item_not_found")
        files = item.get("files") or []
        asked = first_value(query, "version")
        ranges = item.get("ranges") or {}
        version = ranges.get(asked) if asked in ranges else asked
        if asked:
            entry = next((f for f in files if version and f["version"] == version), None)
        else:
            entry = next((f for f in files if "LIVE" in (f.get("labels") or [])), None)
        if entry is None:
            return error_reply(404, "Not found.", "version_not_found")

        # No token: nothing is kept for the caller, only what this request lists counts.
        listed = [value for key, value in query if key == "acceptEulas"]
        missing = []
        for agreement_id in item.get("agreements") or []:
            current = agreement_version(config, agreement_id)
            if token:
                with self.state.lock:
                    is_accepted = self.state.accepted.get(agreement_id) == current
            else:
                is_accepted = "%s:%d" % (agreement_id, current) in listed
            if not is_accepted:
                missing.append({"id": agreement_id, "version": current})
        if missing:
            # As gamedev: the first missing agreement in the sentence, no list.
            first = missing[0]
            detail = "Show the user version %d of the agreement %s and retry with accept_eulas=%s:%d once they accept it." % (
                first["version"], first["id"], first["id"], first["version"])
            return error_reply(403, detail, "agreement_not_accepted")

        seed, size = file_bytes(item_id, entry)
        link_id = uuid.uuid4().hex
        with self.state.lock:
            self.state.links[link_id] = (seed, size)
        name = urllib.parse.quote("%s-%s.bin" % (item_id, entry["version"]))
        url = "http://127.0.0.1:%d%s%s/%s?cf_token=%s" % (self.state.port, STORAGE_PREFIX, link_id, name, link_id[:16])
        return Reply(200, {
            "version": entry["version"],
            "size": size,
            "sha256": seeded_sha256(seed, size),
            "url": rule.get("linkUrl", url),
        })

    def agreement_reply(self, config, call, agreement_id, body):
        agreement = (config.get("agreements") or {}).get(agreement_id)
        if agreement is None:
            return error_reply(404, "Not found.")
        current = agreement_version(config, agreement_id)
        if call == "agreement":
            return Reply(200, {
                "id": agreement_id,
                "version": current,
                "body": agreement.get("body", "Agreement text for %s." % agreement_id),
            })
        with self.state.lock:
            accepted = self.state.accepted.get(agreement_id)
        if call == "agreement-check":
            return Reply(200, {"version": current, "accepted": accepted == current})
        try:
            version = json.loads(body or b"null").get("version")
        except (ValueError, AttributeError):
            version = None
        if not isinstance(version, int) or isinstance(version, bool):
            return error_reply(400, {"version": ["A valid integer is required."]}, "bad_request")
        with self.state.lock:
            self.state.accepted[agreement_id] = version
        return Reply(204)

    def storage_reply(self, link_id):
        with self.state.lock:
            link = self.state.links.get(link_id)
        if link is None:
            return Reply(403)
        seed, size = link
        start = 0
        end = size
        reply = Reply(200)
        range_header = self.headers.get("Range")
        if range_header:
            match = re.match(r"^bytes=(\d+)-(\d*)$", range_header.strip())
            if match:
                start = int(match.group(1))
                end = min(int(match.group(2)) + 1, size) if match.group(2) else size
            if not match or start >= end:
                return Reply(416)
            reply.status = 206
            reply.headers["Content-Range"] = "bytes %d-%d/%d" % (start, end - 1, size)
        reply.content_type = "application/octet-stream"
        reply.stream = (seed, size, start, end)
        return reply

    def send_reply(self, reply, rule):
        if reply.drop:
            self.drop_connection()
            return
        try:
            self.send_response(reply.status)
            if reply.content_type:
                self.send_header("Content-Type", reply.content_type)
            if reply.status != 204:
                length = reply.stream[3] - reply.stream[2] if reply.stream else len(reply.body)
                self.send_header("Content-Length", str(length))
            for name, value in reply.headers.items():
                self.send_header(name, value)
            self.end_headers()
            if reply.stream is None:
                self.wfile.write(reply.body)
                return
            seed, size, start, end = reply.stream
            drop_at = rule.get("dropAt")
            stop = end if drop_at is None else max(start, min(end, int(drop_at)))
            rate = rule.get("bytesPerSecond")
            started = time.monotonic()
            sent = 0
            for data in seeded_bytes(seed, start, stop):
                if rule.get("corrupt"):
                    data = data.translate(CORRUPT_TABLE)
                # No more than a second's worth at a time, so a small file is slow too.
                step = max(1, min(4096, int(rate))) if rate else len(data)
                for offset in range(0, len(data), step):
                    self.wfile.write(data[offset:offset + step])
                    sent += min(step, len(data) - offset)
                    wait = started + sent / float(rate) - time.monotonic() if rate else 0
                    if wait > 0:
                        time.sleep(wait)
            if stop < end:
                self.drop_connection()
        except OSError:
            self.close_connection = True

    def drop_connection(self):
        self.close_connection = True
        try:
            self.connection.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass


def classify(method, path):
    if path.startswith(STORAGE_PREFIX):
        return ("storage" if method == "GET" else "unknown"), path[len(STORAGE_PREFIX):].split("/")[0]
    if not path.startswith(API_PREFIX):
        return "unknown", None
    parts = path[len(API_PREFIX):].rstrip("/").split("/")
    calls = {
        ("GET", "items", 2): "item",
        ("GET", "items", "download-info"): "download-info",
        ("GET", "agreements", 2): "agreement",
        ("GET", "agreements", "check"): "agreement-check",
        ("POST", "agreements", "accept"): "agreement-accept",
    }
    if len(parts) == 2:
        return calls.get((method, parts[0], 2), "unknown"), parts[1]
    if len(parts) == 3:
        return calls.get((method, parts[0], parts[2]), "unknown"), parts[1]
    return "unknown", None


def has_bearer_token(header):
    """True for "Bearer <token>" with a token that is not empty."""
    scheme, _, token = (header or "").strip().partition(" ")
    return scheme == "Bearer" and bool(token.strip())


def first_value(query, name):
    return next((value for key, value in query if key == name), None)


def agreement_version(config, agreement_id):
    return int(((config.get("agreements") or {}).get(agreement_id) or {}).get("version", 1))


def error_reply(status, detail, code=None, agreements=None, headers=None):
    if status in (429, 503):
        # No body, as the service: the wait is in the header only.
        return Reply(status, None, headers)
    value = {"detail": detail}
    if code is not None:
        value["code"] = code
    if agreements is not None:
        value["agreements"] = agreements
    return Reply(status, value, headers)


# ---------------------------------------------------------------- process

def open_parent(pid):
    """Handle to watch the parent, or None when it cannot be watched."""
    if not pid:
        return None
    if os.name == "nt":
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel32.OpenProcess.restype = ctypes.c_void_p
        kernel32.OpenProcess.argtypes = [ctypes.c_uint32, ctypes.c_int, ctypes.c_uint32]
        kernel32.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
        synchronize = 0x00100000
        handle = kernel32.OpenProcess(synchronize, 0, pid)
        if not handle:
            return ("gone", None) if ctypes.get_last_error() == 87 else None
        return ("nt", (kernel32, handle))
    return ("posix", pid)


def parent_alive(parent):
    if parent is None:
        return True
    kind, value = parent
    if kind == "gone":
        return False
    if kind == "nt":
        kernel32, handle = value
        # WAIT_OBJECT_0 means it exited.
        return kernel32.WaitForSingleObject(handle, 0) != 0
    try:
        os.kill(value, 0)
        return True
    except ProcessLookupError:
        return False
    except PermissionError:
        return True


def watch(state, parent):
    while True:
        try:
            state.poll_config()
        except Exception:
            state.log("config poll error: %s" % traceback.format_exc())
        reason = None
        if not parent_alive(parent):
            reason = "parent process is gone"
        elif state.idle_timeout > 0 and time.monotonic() - state.last_activity > state.idle_timeout:
            reason = "idle for %d s" % state.idle_timeout
        if reason:
            state.log("exiting: %s" % reason)
            os._exit(0)
        time.sleep(0.025)


def main():
    parser = argparse.ArgumentParser(description="Mock Fab hosted content service and storage.")
    parser.add_argument("--dir", required=True, help="Folder for config, log and ready files.")
    parser.add_argument("--parent-pid", type=int, default=0, help="Exit when this process is gone.")
    parser.add_argument("--idle-timeout", type=float, default=600, help="Exit after this many idle seconds. 0: never.")
    parser.add_argument("--port", type=int, default=0, help="Port on 127.0.0.1. 0: any free port.")
    args = parser.parse_args()

    folder = os.path.abspath(args.dir)
    os.makedirs(folder, exist_ok=True)
    # The helper starts us with no console.
    sys.stderr = open(os.path.join(folder, "server.log"), "a", encoding="utf-8", buffering=1)
    state = MockState(folder, args.idle_timeout)
    state.poll_config()

    Handler.state = state
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    server.daemon_threads = True
    state.port = server.server_address[1]
    threading.Thread(target=watch, args=(state, open_parent(args.parent_pid)), daemon=True).start()

    write_json_atomic(os.path.join(folder, "ready.json"), {"port": state.port, "pid": os.getpid()})
    state.log("listening on 127.0.0.1:%d, python %s" % (state.port, sys.version.split()[0]))
    try:
        server.serve_forever(poll_interval=0.1)
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
