# Copyright Epic Games, Inc. All Rights Reserved.
"""Mock of the Fab hosted content service and its storage, for the Artifact Download Manager tests.

Standard library only. Run with the engine Python:

    python artifact_mock_server.py --dir <folder> [--parent-pid <pid>] [--idle-timeout <seconds>] [--port 0]

Files in --dir:

    ready.json     Written once the server listens: {"port": 51234, "pid": 1234}.
    config.json    Written by the test: {"sequence": 3, "config": {...}}. Read every 25 ms.
                   A new sequence replaces the whole config and resets fault counters,
                   accepted agreements and added files.
                   Links survive it: each link keeps the bytes it was minted for (seed and size,
                   or path, and the sha256) and its own expiry, whatever later configs say.
                   Faults and expiredStatus of the current config apply to old links too.
                   A link is forgotten 600 s after it expires (then 403), or when over 10000 links.
    applied.json   Written by the server once a sequence is in use: {"sequence": 3, "error": null}.
                   A config that fails validation is not used and "error" says why.
    requests.jsonl One JSON line per request, written before the reply is sent:
                   {"seq": 1, "time": 1700000000.5, "method": "GET", "path": "/api/ue/content/items/mh-models",
                    "call": "item", "id": "mh-models", "query": [["plugin", "x"]], "authorization": "Bearer t1",
                    "range": "bytes=10-", "headers": {"Host": "127.0.0.1:51234", ...}, "body": "",
                    "status": 200, "fault": null, "dropped": false, "requestId": "mock-000001"}
                   "headers" holds every request header, as sent.
                   "call" is item, download-info, agreement, agreement-check, agreement-accept, storage or unknown.
                   "status" is 0 when the connection is dropped before a reply. "fault" is the index of the
                   fault rule used, or null. "dropped" is true when the reply is cut short.
    server.log     Diagnostics.

The server exits by itself when the parent process is gone or after --idle-timeout seconds with no request
and no new config.

Config (every key optional):

    {
      "codes": false,                 # True: error bodies carry "code". False, as gamedev today: only "detail".
      "requestIds": true,             # x-epic-correlation-id header on every service reply.
      "country": "US",                # Caller country, checked against a file's allowed and blocked lists.
      "plugins": ["MetaHumanSDK"],    # Known plugin= values. Missing: any. Unknown: 400 unknown_plugin.
      "tokens": {                     # Missing: any bearer token is valid and not private.
        "user": {},
        "insider": {"private": true}, # In the private-access group.
        "stale": {"invalid": true}    # 401 token_invalid.
      },
      "privateAnonymousStatus": 404,  # Anonymous download-info for a private version: 404 or 401.
      "linkTtl": 300,                 # Seconds a storage link lives. 0 or less: expired at once.
      "expiredStatus": 403,           # Storage status for an expired link.
      "agreements": {"mh-models-eula": {"version": 2, "body": "Text", "locale": "en", "country": "US"}},
      "accepted": {"user": {"mh-models-eula": 1}},  # Already accepted on the service, per token.
      "items": {
        "mh-models": {
          "title": "MetaHuman models",
          "agreements": ["mh-models-eula"],
          "latestVersion": "1.2.1",   # null: nothing live. Missing: highest visible release.
          "files": [
            {"version": "1.2.1", "size": 1048576, "seed": 7},  # Bytes made from seed and size.
            {"version": "1.3.0-beta.1", "size": 10, "private": true},  # Seed defaults to "<item>:<version>".
            {"version": "1.0.0", "path": "D:/data/file.bin", "allowedCountries": ["US"], "blockedCountries": null}
          ]
        }
      },
      "faults": [ ... ]               # Rules, see below. The first rule that fires is used.
    }

A fault rule has match keys, counters and effects:

    Match:    "call" (as in the log, or "any"; default "any"), "id" (item or agreement id),
              "version" (download-info version= text, or the link's version for storage),
              "token" (bearer token, null for anonymous), "range" (storage: true only with a Range header,
              false only without), "link" ("new": first request on a storage link, "used": later ones).
    Counters: "skip": N   let the first N matching requests through.
              "times": N  fire N times, then stop. Missing: every time.
    Effects:  "delay": s             wait before replying.
              "addFiles": {"mh-models": [{"version": "1.3.0", "size": 100}]}  add versions when it fires.
              "status": 503          error reply. With "code" (string, or null for none; missing: the usual
                                     code for the status when codes are on), "detail" (string or object),
                                     "retryAfter" (the Retry-After header), "agreements" ([{"id", "version"}]),
                                     "withCode" (overrides "codes" for this reply).
                                     429 and 503 have no body, as the service. Storage errors are as
                                     gamedev's: 403 plain text, 416 an HTML page with Content-Range: bytes */size,
                                     others an XML page.
              "redirect": url        302 to url. "{port}" becomes the server port, "{path}" the request path
                                     and query.
              "html": true           HTML login page, status 200 unless "status" is given.
              "body", "contentType"  raw reply body instead, with "status" (default 200).
              "drop": true           close the connection with no reply. "reset": true sends a TCP reset.
              "patch": {...}         merge keys into a JSON reply, e.g. {"sha256": "00", "version": "2.0.0"}.
              "padTo": n             add a "pad" string to a JSON reply so it is about n bytes.
              "headers": {...}       add or replace reply headers. A null value removes the header.
              "trickle": s           send the body one byte every s seconds. "trickleHead": true also the head.
              Storage only:
              "full": true           ignore Range, answer 200 with the whole file.
              "dropAt": n            close the stream after byte n of the file (absolute offset).
              "corrupt": true        wrong bytes, correct length.
              "bytesPerSecond": n    slow stream.
              "rangeOffset": n       shift the start in Content-Range by n.
"""

import argparse
import ctypes
import datetime
import functools
import hashlib
import http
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
MAX_SEMVER_LENGTH = 64
MAX_INT32 = 2147483647
# An expired link is kept this long so it still answers expiredStatus.
LINK_GRACE_SECONDS = 600
MAX_LINKS = 10000

CALLS = {"any", "item", "download-info", "agreement", "agreement-check", "agreement-accept", "storage", "unknown"}

# Code sent for a status when a fault names none and codes are on.
DEFAULT_CODES = {
    400: "bad_request",
    401: "token_invalid",
    403: "forbidden",
    404: "item_not_found",
    410: "withdrawn",
    429: "rate_limited",
    451: "country_restricted",
    503: "service_unavailable",
}

LOGIN_PAGE = (
    "<!DOCTYPE html>\n<html><head><title>Sign in to the network</title></head>"
    "<body><h1>Welcome</h1><p>Sign in to use this Wi-Fi network.</p>"
    "<form method=\"post\" action=\"/login\"><input name=\"user\"><input type=\"password\" name=\"pass\">"
    "<button>Sign in</button></form></body></html>\n"
)

NOT_SET = object()


# ---------------------------------------------------------------- semver

SEMVER_RE = re.compile(
    r"^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)"
    r"(?:-([0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*))?"
    r"(?:\+([0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*))?$"
)
# 1.x, 1.x.x, 1.2.x and the same with *.
WILDCARD_RE = re.compile(r"^(0|[1-9]\d*)\.(?:[xX*](?:\.[xX*])?|(0|[1-9]\d*)\.[xX*])$")


class Semver:
    """A full semver 2.0.0 version."""

    def __init__(self, major, minor, patch, pre=()):
        self.major = major
        self.minor = minor
        self.patch = patch
        self.pre = tuple(pre)

    @staticmethod
    def parse(text):
        if not isinstance(text, str) or not text or len(text) > MAX_SEMVER_LENGTH:
            return None
        match = SEMVER_RE.match(text)
        if not match:
            return None
        numbers = [int(match.group(i)) for i in (1, 2, 3)]
        if any(n > MAX_INT32 for n in numbers):
            return None
        pre = match.group(4).split(".") if match.group(4) else []
        if any(p.isdigit() and len(p) > 1 and p[0] == "0" for p in pre):
            return None
        return Semver(numbers[0], numbers[1], numbers[2], pre)

    def same_core(self, other):
        return (self.major, self.minor, self.patch) == (other.major, other.minor, other.patch)

    def compare(self, other):
        a = (self.major, self.minor, self.patch)
        b = (other.major, other.minor, other.patch)
        if a != b:
            return -1 if a < b else 1
        if not self.pre or not other.pre:
            if not self.pre and not other.pre:
                return 0
            return 1 if not self.pre else -1
        for x, y in zip(self.pre, other.pre):
            if x == y:
                continue
            if x.isdigit() and y.isdigit():
                return -1 if int(x) < int(y) else 1
            if x.isdigit() != y.isdigit():
                # Numeric identifiers order below alphanumeric ones.
                return -1 if x.isdigit() else 1
            return -1 if x < y else 1
        if len(self.pre) == len(other.pre):
            return 0
        return -1 if len(self.pre) < len(other.pre) else 1


def lowest_of(major, minor, patch):
    """Lowest version of MAJOR.MINOR.PATCH, below all its pre-releases."""
    return Semver(major, minor, patch, ["0"])


class SemverRange:
    """Same syntax as FSemverRange in ArtifactSemver.cpp, plus x and * wildcards."""

    def __init__(self, sets):
        self.sets = sets

    @staticmethod
    def parse(text):
        if not isinstance(text, str) or not text or len(text) > MAX_SEMVER_LENGTH:
            return None
        sets = []
        for set_text in text.split("||"):
            comparators = []
            tokens = set_text.split()
            if not tokens:
                return None
            for token in tokens:
                if not SemverRange._parse_comparator(token, comparators):
                    return None
            sets.append(comparators)
        return SemverRange(sets)

    @staticmethod
    def _parse_comparator(token, out):
        if token in ("*", "x", "X"):
            out.append((">=", Semver(0, 0, 0)))
            return True
        if token[0] in "^~":
            lower = Semver.parse(token[1:])
            if lower is None:
                return False
            if token[0] == "^" and lower.major > 0:
                upper = lowest_of(lower.major + 1, 0, 0)
            elif token[0] == "~" or lower.minor > 0:
                upper = lowest_of(lower.major, lower.minor + 1, 0)
            else:
                upper = lowest_of(lower.major, lower.minor, lower.patch + 1)
            out.append((">=", lower))
            out.append(("<", upper))
            return True
        operator = "="
        for prefix in (">=", "<=", ">", "<", "="):
            if token.startswith(prefix):
                operator = prefix
                token = token[len(prefix):]
                break
        wildcard = WILDCARD_RE.match(token) if operator == "=" else None
        if wildcard:
            major = int(wildcard.group(1))
            if wildcard.group(2) is not None:
                minor = int(wildcard.group(2))
                out.append((">=", Semver(major, minor, 0)))
                out.append(("<", lowest_of(major, minor + 1, 0)))
            else:
                out.append((">=", Semver(major, 0, 0)))
                out.append(("<", lowest_of(major + 1, 0, 0)))
            return True
        version = Semver.parse(token)
        if version is None:
            return False
        out.append((operator, version))
        return True

    def is_satisfied_by(self, version):
        for comparators in self.sets:
            all_match = True
            pre_allowed = not version.pre
            for operator, bound in comparators:
                result = version.compare(bound)
                ok = {
                    "=": result == 0,
                    ">": result > 0,
                    ">=": result >= 0,
                    "<": result < 0,
                    "<=": result <= 0,
                }[operator]
                if not ok:
                    all_match = False
                    break
                if bound.pre and bound.same_core(version):
                    pre_allowed = True
            if all_match and pre_allowed:
                return True
        return False


def sort_newest_first(files):
    return sorted(files, key=functools.cmp_to_key(lambda a, b: -a["_semver"].compare(b["_semver"])))


# ---------------------------------------------------------------- content

@functools.lru_cache(maxsize=64)
def seeded_chunk(seed, index):
    return random.Random("adm-mock:%s:%d" % (seed, index)).randbytes(CHUNK_SIZE)


class Blob:
    """File bytes, from a seed and size or from a path."""

    _hash_cache = {}
    _hash_lock = threading.Lock()

    def __init__(self, seed=None, size=0, path=None):
        self.seed = seed
        self.path = path
        self.size = os.path.getsize(path) if path else int(size)

    def _key(self):
        if self.path:
            return ("path", self.path, os.path.getmtime(self.path), self.size)
        return ("seed", str(self.seed), self.size)

    def chunks(self, start, end):
        """Yields the bytes in [start, end)."""
        if self.path:
            with open(self.path, "rb") as file:
                file.seek(start)
                remaining = end - start
                while remaining > 0:
                    data = file.read(min(CHUNK_SIZE, remaining))
                    if not data:
                        return
                    remaining -= len(data)
                    yield data
            return
        position = start
        while position < end:
            index = position // CHUNK_SIZE
            offset = position % CHUNK_SIZE
            take = min(CHUNK_SIZE - offset, end - position)
            yield seeded_chunk(str(self.seed), index)[offset:offset + take]
            position += take

    def sha256(self):
        return self._digest("sha256")

    def md5(self):
        """Storage sends it as the ETag."""
        return self._digest("md5")

    def _digest(self, name):
        key = (name,) + self._key()
        with Blob._hash_lock:
            if key in Blob._hash_cache:
                return Blob._hash_cache[key]
        digest = hashlib.new(name)
        for data in self.chunks(0, self.size):
            digest.update(data)
        result = digest.hexdigest()
        with Blob._hash_lock:
            Blob._hash_cache[key] = result
        return result


# ---------------------------------------------------------------- state

class Reply:
    def __init__(self, status, body=b"", content_type="application/json", headers=None):
        self.status = status
        self.body = body
        self.content_type = content_type
        self.headers = dict(headers or {})
        self.drop = False
        self.reset = False
        # Storage stream: (blob, start, end, corrupt, drop_at).
        self.stream = None


class MockState:
    def __init__(self, folder, idle_timeout):
        self.folder = folder
        self.idle_timeout = idle_timeout
        self.lock = threading.RLock()
        self.log_lock = threading.Lock()
        self.config = {}
        self.sequence = None
        self.raw_config = None
        self.fault_seen = []
        self.fault_fired = []
        self.accepted = {}
        self.added_files = {}
        self.links = {}
        self.request_seq = 0
        self.last_activity = time.monotonic()
        self.port = 0

    # Diagnostics.
    def log(self, message):
        line = "%s %s\n" % (datetime.datetime.now().isoformat(timespec="milliseconds"), message)
        with self.log_lock:
            with open(os.path.join(self.folder, "server.log"), "a", encoding="utf-8") as file:
                file.write(line)

    def touch(self):
        self.last_activity = time.monotonic()

    # Config.
    def poll_config(self):
        path = os.path.join(self.folder, "config.json")
        try:
            with open(path, "r", encoding="utf-8-sig") as file:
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
        if not isinstance(wrapper, dict) or "sequence" not in wrapper:
            self.log("config.json has no sequence, ignored")
            return
        sequence = wrapper["sequence"]
        if sequence == self.sequence:
            return
        config = wrapper.get("config") or {}
        error = validate_config(config)
        if error is None:
            with self.lock:
                self.config = config
                self.sequence = sequence
                faults = config.get("faults") or []
                self.fault_seen = [0] * len(faults)
                self.fault_fired = [0] * len(faults)
                self.accepted = {
                    token: dict(values) for token, values in (config.get("accepted") or {}).items()
                }
                self.added_files = {}
            self.log("config %s applied" % sequence)
        else:
            self.sequence = sequence
            self.log("config %s rejected: %s" % (sequence, error))
        self.touch()
        write_json_atomic(os.path.join(self.folder, "applied.json"), {"sequence": sequence, "error": error})

    def item_files(self, item_id, item):
        files = list(item.get("files") or []) + list(self.added_files.get(item_id, []))
        result = []
        for entry in files:
            parsed = dict(entry)
            parsed["_semver"] = Semver.parse(entry["version"])
            if entry.get("path"):
                parsed["_blob"] = Blob(path=entry["path"])
            else:
                seed = entry.get("seed", "%s:%s" % (item_id, entry["version"]))
                parsed["_blob"] = Blob(seed=seed, size=entry.get("size", 0))
            result.append(parsed)
        return sort_newest_first(result)

    def prune_links(self, now):
        """Drops links long expired, and the oldest ones past MAX_LINKS. Caller holds the lock."""
        for link_id in [k for k, v in self.links.items() if now > v["expires"] + LINK_GRACE_SECONDS]:
            del self.links[link_id]
        while len(self.links) >= MAX_LINKS:
            del self.links[next(iter(self.links))]

    # Faults.
    def pick_fault(self, request):
        with self.lock:
            faults = self.config.get("faults") or []
            chosen = None
            for index, rule in enumerate(faults):
                if not fault_matches(rule, request):
                    continue
                self.fault_seen[index] += 1
                if chosen is not None:
                    continue
                if self.fault_seen[index] <= int(rule.get("skip", 0)):
                    continue
                times = rule.get("times")
                if times is not None and self.fault_fired[index] >= int(times):
                    continue
                self.fault_fired[index] += 1
                chosen = index
            if chosen is None:
                return None, None
            rule = faults[chosen]
            for item_id, files in (rule.get("addFiles") or {}).items():
                self.added_files.setdefault(item_id, []).extend(files)
            return chosen, rule

    # Request log.
    def next_request_id(self):
        with self.lock:
            self.request_seq += 1
            return self.request_seq

    def log_request(self, entry):
        line = json.dumps(entry, separators=(",", ":")) + "\n"
        with self.log_lock:
            with open(os.path.join(self.folder, "requests.jsonl"), "a", encoding="utf-8") as file:
                file.write(line)


def fault_matches(rule, request):
    call = rule.get("call", "any")
    if call != "any" and call != request["call"]:
        return False
    if "id" in rule and rule["id"] != request["id"]:
        return False
    if "version" in rule and rule["version"] != request["version"]:
        return False
    if "token" in rule and rule["token"] != request["token"]:
        return False
    if "range" in rule and bool(rule["range"]) != (request["range"] is not None):
        return False
    if "link" in rule:
        if request["call"] != "storage" or request["link_new"] is None:
            return False
        if (rule["link"] == "new") != request["link_new"]:
            return False
    return True


def validate_config(config):
    if not isinstance(config, dict):
        return "config is not an object"
    items = config.get("items") or {}
    if not isinstance(items, dict):
        return "items is not an object"
    for item_id, item in items.items():
        if not isinstance(item, dict):
            return "item %s is not an object" % item_id
        latest = item.get("latestVersion")
        if latest is not None and Semver.parse(latest) is None:
            return "item %s latestVersion %r is not semver" % (item_id, latest)
        error = validate_files(item_id, item.get("files") or [])
        if error:
            return error
    faults = config.get("faults") or []
    if not isinstance(faults, list):
        return "faults is not a list"
    for index, rule in enumerate(faults):
        if not isinstance(rule, dict):
            return "fault %d is not an object" % index
        if rule.get("call", "any") not in CALLS:
            return "fault %d has an unknown call %r" % (index, rule.get("call"))
        for item_id, files in (rule.get("addFiles") or {}).items():
            error = validate_files(item_id, files)
            if error:
                return "fault %d: %s" % (index, error)
    return None


def validate_files(item_id, files):
    if not isinstance(files, list):
        return "item %s files is not a list" % item_id
    for entry in files:
        if not isinstance(entry, dict) or Semver.parse(entry.get("version")) is None:
            return "item %s has a file without a semver version: %r" % (item_id, entry)
        if entry.get("path"):
            if not os.path.isfile(entry["path"]):
                return "item %s file %s not found" % (item_id, entry["path"])
        elif not isinstance(entry.get("size", 0), int) or entry.get("size", 0) < 0:
            return "item %s version %s has a bad size" % (item_id, entry["version"])
    return None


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


def iso_utc(epoch):
    # Milliseconds, as gamedev.
    moment = datetime.datetime.fromtimestamp(epoch, datetime.timezone.utc)
    return moment.strftime("%Y-%m-%dT%H:%M:%S.") + "%03dZ" % (moment.microsecond // 1000)


# ---------------------------------------------------------------- handler

class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "ArtifactMockServer/1.0"
    state = None

    def log_message(self, format, *args):
        self.state.log("%s %s" % (self.address_string(), format % args))

    def do_GET(self):
        self.handle_any()

    def do_POST(self):
        self.handle_any()

    def do_PUT(self):
        self.handle_any()

    def do_DELETE(self):
        self.handle_any()

    def do_HEAD(self):
        self.handle_any()

    def handle_any(self):
        state = self.state
        state.touch()
        try:
            self.connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        except OSError:
            pass

        split = urllib.parse.urlsplit(self.path)
        path = urllib.parse.unquote(split.path)
        query = urllib.parse.parse_qsl(split.query, keep_blank_values=True)
        length = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(length) if length > 0 else b""

        authorization = self.headers.get("Authorization")
        range_header = self.headers.get("Range")
        call, ident = classify(self.command, path)
        request = {
            "call": call,
            "id": ident,
            "version": None,
            "token": parse_bearer(authorization),
            "range": range_header,
            "link_new": None,
            "query": query,
            "body": body,
            "path": path,
            "method": self.command,
        }
        link = None
        if call == "storage":
            with state.lock:
                link = state.links.get(ident)
                if link is not None:
                    request["link_new"] = link["uses"] == 0
                    request["version"] = link["version"]
                    link["uses"] += 1
        elif call == "download-info":
            request["version"] = first_value(query, "version")

        seq = state.next_request_id()
        request_id = "mock-%06d" % seq
        request["request_id"] = request_id
        fault_index, rule = state.pick_fault(request)
        rule = rule or {}

        with state.lock:
            config = state.config

        try:
            reply = self.build_reply(config, request, rule, link)
        except Exception:
            state.log("handler error: %s" % traceback.format_exc())
            reply = Reply(500, json.dumps({"detail": "Mock server error."}).encode())

        if call != "storage" and config.get("requestIds", True):
            reply.headers.setdefault("x-epic-correlation-id", request_id)
        for name, value in (rule.get("headers") or {}).items():
            reply.headers.pop(name, None)
            if value is not None:
                reply.headers[name] = str(value)

        dropped = reply.drop
        if reply.stream is not None:
            blob, start, end, corrupt, drop_at = reply.stream
            dropped = drop_at is not None and drop_at < end

        state.log_request({
            "seq": seq,
            "time": time.time(),
            "method": self.command,
            "path": path,
            "call": call,
            "id": ident,
            "query": [[k, v] for k, v in query],
            "authorization": authorization,
            "range": range_header,
            "headers": {name: value for name, value in self.headers.items()},
            "body": body.decode("utf-8", "replace"),
            "status": 0 if reply.drop else reply.status,
            "fault": fault_index,
            "dropped": dropped,
            "requestId": request_id,
        })

        if rule.get("delay"):
            time.sleep(float(rule["delay"]))
        self.send_reply(reply, rule)

    # Builds the reply for one request.
    def build_reply(self, config, request, rule, link):
        call = request["call"]
        if rule.get("drop"):
            reply = Reply(0)
            reply.drop = True
            reply.reset = bool(rule.get("reset"))
            return reply
        if "body" in rule:
            body = rule["body"]
            if not isinstance(body, str):
                body = json.dumps(body)
            return Reply(int(rule.get("status", 200)), body.encode("utf-8"), rule.get("contentType", "text/plain"))
        if rule.get("html"):
            return Reply(int(rule.get("status", 200)), LOGIN_PAGE.encode("utf-8"), "text/html; charset=utf-8")
        if rule.get("redirect"):
            split = urllib.parse.urlsplit(self.path)
            target = str(rule["redirect"]).replace("{port}", str(self.state.port))
            target = target.replace("{path}", split.path + ("?" + split.query if split.query else ""))
            return Reply(302, b"", None, {"Location": target})
        if "status" in rule:
            if call == "storage":
                reply = self.storage_error(int(rule["status"]), link, config)
                if rule.get("retryAfter") is not None:
                    reply.headers["Retry-After"] = str(rule["retryAfter"])
                return reply
            return error_reply(
                config,
                request,
                int(rule["status"]),
                rule.get("detail", "Injected error."),
                code=rule.get("code", NOT_SET),
                agreements=rule.get("agreements"),
                retry_after=rule.get("retryAfter"),
                with_code=rule.get("withCode"),
            )

        if call == "storage":
            return self.storage_reply(config, request, rule, link)
        reply = self.service_reply(config, request)
        if rule.get("patch") and reply.status == 200 and reply.body:
            value = json.loads(reply.body)
            value.update(rule["patch"])
            reply.body = json.dumps(value).encode("utf-8")
        if rule.get("padTo") and reply.status == 200 and reply.body:
            value = json.loads(reply.body)
            value["pad"] = "x" * max(0, int(rule["padTo"]) - len(reply.body))
            reply.body = json.dumps(value).encode("utf-8")
        return reply

    def service_reply(self, config, request):
        call = request["call"]
        if call == "unknown":
            return error_reply(config, request, 404, "Not found.", code=None)

        authorization = self.headers.get("Authorization")
        token = request["token"]
        token_info = {}
        if authorization is not None:
            tokens = config.get("tokens")
            if token is None:
                return error_reply(config, request, 401, "Invalid access token.", code="token_invalid")
            if tokens is not None:
                if isinstance(tokens, list):
                    tokens = {name: {} for name in tokens}
                token_info = tokens.get(token)
                if token_info is None or token_info.get("invalid"):
                    return error_reply(config, request, 401, "Invalid access token.", code="token_invalid")
        private_access = bool(token_info.get("private"))

        if call == "item":
            return self.item_reply(config, request, private_access, token)
        if call == "download-info":
            return self.download_info_reply(config, request, private_access, token)
        return self.agreement_reply(config, request, token)

    def visible_files(self, item_id, item, private_access, token):
        files = self.state.item_files(item_id, item)
        return [f for f in files if private_access or not f.get("private")]

    def item_reply(self, config, request, private_access, token):
        item_id = request["id"]
        item = (config.get("items") or {}).get(item_id)
        if item is None:
            return error_reply(config, request, 404, "Not found.", code="item_not_found")
        files = self.visible_files(item_id, item, private_access, token)
        if "latestVersion" in item:
            latest = item["latestVersion"]
        else:
            releases = [f for f in files if not f["_semver"].pre]
            latest = releases[0]["version"] if releases else None
        return json_reply(200, {
            "id": item_id,
            "title": item.get("title", item_id),
            "agreements": list(item.get("agreements") or []),
            "latestVersion": latest,
            "files": [file_json(f) for f in files],
        })

    def download_info_reply(self, config, request, private_access, token):
        query = request["query"]
        item_id = request["id"]
        plugin = first_value(query, "plugin")
        if not plugin:
            return error_reply(config, request, 400, {"plugin": ["This field is required."]}, code="bad_request")
        plugins = config.get("plugins")
        if plugins is not None and plugin not in plugins:
            return error_reply(config, request, 400, {"plugin": ["Unknown plugin."]}, code="unknown_plugin")
        mode = first_value(query, "mode")
        if mode is not None and mode != "direct":
            return error_reply(config, request, 400, {"mode": ['"%s" is not a valid choice.' % mode]}, code="bad_request")

        item = (config.get("items") or {}).get(item_id)
        if item is None:
            return error_reply(config, request, 404, "Not found.", code="item_not_found")
        all_files = self.state.item_files(item_id, item)
        files = [f for f in all_files if private_access or not f.get("private")]

        version_text = first_value(query, "version")
        if version_text is None:
            if "latestVersion" in item:
                version_text = item["latestVersion"]
            else:
                releases = [f for f in files if not f["_semver"].pre]
                version_text = releases[0]["version"] if releases else None
            if version_text is None:
                return error_reply(config, request, 404, "Not found.", code="version_not_found")

        chosen = None
        exact = Semver.parse(version_text)
        if exact is not None:
            hidden = [f for f in all_files if f["_semver"].compare(exact) == 0 and f not in files]
            matches = [f for f in files if f["_semver"].compare(exact) == 0]
            if hidden and not matches and token is None and int(config.get("privateAnonymousStatus", 404)) == 401:
                return error_reply(config, request, 401, "Sign in to download this file.", code="auth_required")
            chosen = matches[0] if matches else None
        else:
            version_range = SemverRange.parse(version_text)
            if version_range is None:
                return error_reply(config, request, 400, {"version": ["Not a valid version or range."]}, code="bad_request")
            for entry in files:
                if version_range.is_satisfied_by(entry["_semver"]):
                    chosen = entry
                    break
        if chosen is None:
            return error_reply(config, request, 404, "Not found.", code="version_not_found")

        country = config.get("country", "US")
        allowed = chosen.get("allowedCountries")
        blocked = chosen.get("blockedCountries")
        if (allowed is not None and country not in allowed) or (blocked is not None and country in blocked):
            return error_reply(config, request, 403, "This file is not available in your region.", code="country_restricted")

        missing = []
        anonymous_accepts = set(v for k, v in query if k == "acceptEulas")
        for agreement_id in item.get("agreements") or []:
            current = agreement_version(config, agreement_id)
            if token is not None:
                with self.state.lock:
                    accepted = self.state.accepted.get(token, {}).get(agreement_id)
                ok = accepted == current
            else:
                ok = "%s:%d" % (agreement_id, current) in anonymous_accepts
            if not ok:
                missing.append({"id": agreement_id, "version": current})
        if missing:
            return error_reply(
                config, request, 403, "Accept the licence to download this item.",
                code="agreement_required", agreements=missing)

        ttl = float(config.get("linkTtl", 300))
        now = time.time()
        expires = now + ttl
        link_id = uuid.uuid4().hex
        blob = chosen["_blob"]
        sha256 = blob.sha256()
        with self.state.lock:
            self.state.prune_links(now)
            # Keep each link independent of later configs.
            self.state.links[link_id] = {
                "item": item_id, "version": chosen["version"], "expires": expires, "uses": 0,
                "blob": blob, "sha256": sha256, "token": link_id[:16],
            }
        # One signed parameter, as gamedev. Plain http: the client allows it to 127.0.0.1 outside Shipping.
        name = urllib.parse.quote("%s-%s.bin" % (item_id, chosen["version"]))
        url = "http://127.0.0.1:%d%s%s/%s?cf_token=%s" % (self.state.port, STORAGE_PREFIX, link_id, name, link_id[:16])
        return json_reply(200, {
            "mode": "direct",
            "version": chosen["version"],
            "size": blob.size,
            "sha256": sha256,
            "url": url,
            "expiresAt": iso_utc(expires),
        })

    def agreement_reply(self, config, request, token):
        call = request["call"]
        agreement_id = request["id"]
        agreement = (config.get("agreements") or {}).get(agreement_id)
        if call in ("agreement-check", "agreement-accept") and token is None:
            return error_reply(
                config, request, 401, "Authentication credentials were not provided.", code="auth_required")
        if agreement is None:
            return error_reply(config, request, 404, "Not found.", code=None)
        current = agreement_version(config, agreement_id)
        if call == "agreement":
            return json_reply(200, {
                "id": agreement_id,
                "version": current,
                "body": agreement.get("body", "Agreement text for %s." % agreement_id),
                "locale": agreement.get("locale", "en"),
                "country": agreement.get("country", config.get("country", "US")),
            })
        if call == "agreement-check":
            with self.state.lock:
                accepted = self.state.accepted.get(token, {}).get(agreement_id)
            return json_reply(200, {"version": current, "accepted": accepted == current})
        try:
            value = json.loads(request["body"] or b"null")
        except ValueError:
            value = None
        version = value.get("version") if isinstance(value, dict) else None
        if not isinstance(version, int) or isinstance(version, bool):
            return error_reply(config, request, 400, {"version": ["A valid integer is required."]}, code="bad_request")
        with self.state.lock:
            self.state.accepted.setdefault(token, {})[agreement_id] = version
        return Reply(204, b"", None)

    # Storage.
    def storage_error(self, status, link, config, message=None):
        if status == 403:
            # Gamedev: plain text, no Content-Type.
            reply = Reply(status, (message or "invalid signature").encode("utf-8"), None)
            reply.headers["X-Epic-Functions"] = "token_auth"
            return reply
        if status == 416:
            body = "<html><body><h1>Sorry, invalid request</h1></body></html>\n"
            reply = Reply(status, body.encode("utf-8"), "text/html")
            if link is not None:
                reply.headers["Content-Range"] = "bytes */%d" % link["blob"].size
            return reply
        names = {400: "InvalidRequest", 404: "NoSuchKey"}
        code = names.get(status, "InternalError")
        body = ('<?xml version="1.0" encoding="UTF-8"?>\n<Error><Code>%s</Code><Message>%s</Message></Error>\n'
                % (code, message or code))
        return Reply(status, body.encode("utf-8"), "application/xml")

    def storage_reply(self, config, request, rule, link):
        tokens = [value for key, value in request["query"] if key == "cf_token"]
        if link is None or tokens != [link["token"]]:
            return self.storage_error(403, None, config, "invalid signature")
        if time.time() > link["expires"]:
            return self.storage_error(int(config.get("expiredStatus", 403)), link, config, "expired token")
        blob = link["blob"]
        if blob.path and not os.path.isfile(blob.path):
            return self.storage_error(404, link, config)

        size = blob.size
        start = 0
        end = size
        status = 200
        headers = {"ETag": '"%s"' % blob.md5(), "Accept-Ranges": "bytes"}
        range_header = request["range"]
        if range_header and not rule.get("full"):
            match = re.match(r"^bytes=(\d+)-(\d*)$", range_header.strip())
            if not match:
                return self.storage_error(416, link, config)
            start = int(match.group(1))
            if match.group(2):
                end = min(int(match.group(2)) + 1, size)
            if start >= size or start >= end:
                return self.storage_error(416, link, config)
            status = 206
            shown_start = start + int(rule.get("rangeOffset", 0))
            headers["Content-Range"] = "bytes %d-%d/%d" % (shown_start, end - 1, size)
        reply = Reply(status, b"", "application/octet-stream", headers)
        drop_at = rule.get("dropAt")
        reply.stream = (blob, start, end, bool(rule.get("corrupt")), int(drop_at) if drop_at is not None else None)
        return reply

    # Sending.
    def send_reply(self, reply, rule):
        if reply.drop:
            self.drop_connection(reply.reset)
            return
        headers = {}
        if reply.content_type:
            headers["Content-Type"] = reply.content_type
        if reply.stream is not None:
            blob, start, end, corrupt, drop_at = reply.stream
            headers["Content-Length"] = str(end - start)
        elif reply.status not in (204, 304):
            headers["Content-Length"] = str(len(reply.body))
        headers.update(reply.headers)
        if reply.status == 204:
            headers.pop("Content-Type", None)
        try:
            reason = http.HTTPStatus(reply.status).phrase
        except ValueError:
            reason = "Unknown"
        lines = ["HTTP/1.1 %d %s" % (reply.status, reason)]
        lines.append("Date: %s" % self.date_time_string())
        lines.append("Server: %s" % self.server_version)
        lines += ["%s: %s" % (name, value) for name, value in headers.items()]
        head = ("\r\n".join(lines) + "\r\n\r\n").encode("latin-1")

        trickle = rule.get("trickle")
        rate = rule.get("bytesPerSecond")
        try:
            if trickle and rule.get("trickleHead"):
                self.write_slowly(head, float(trickle))
            else:
                self.wfile.write(head)
            if self.command == "HEAD":
                return
            if reply.stream is None:
                if trickle:
                    self.write_slowly(reply.body, float(trickle))
                else:
                    self.wfile.write(reply.body)
                return
            blob, start, end, corrupt, drop_at = reply.stream
            stop = end if drop_at is None else max(start, min(end, drop_at))
            started = time.monotonic()
            sent = 0
            for data in blob.chunks(start, stop):
                if corrupt:
                    data = bytes(b ^ 0x5A for b in data)
                if trickle:
                    self.write_slowly(data, float(trickle))
                elif rate:
                    # No bigger than one second's worth, so a small file is slow too.
                    step = max(1, min(4096, int(rate)))
                    for offset in range(0, len(data), step):
                        piece = data[offset:offset + step]
                        self.wfile.write(piece)
                        sent += len(piece)
                        wait = started + sent / float(rate) - time.monotonic()
                        if wait > 0:
                            time.sleep(wait)
                else:
                    self.wfile.write(data)
            if stop < end:
                self.drop_connection(bool(rule.get("reset")))
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError, OSError):
            self.close_connection = True

    def write_slowly(self, data, interval):
        for index in range(len(data)):
            self.wfile.write(data[index:index + 1])
            if index + 1 < len(data):
                time.sleep(interval)

    def drop_connection(self, reset):
        self.close_connection = True
        try:
            if reset:
                self.connection.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, b"\x01\x00\x00\x00\x00\x00\x00\x00")
            else:
                self.connection.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass


def classify(method, path):
    if path.startswith(STORAGE_PREFIX):
        parts = path[len(STORAGE_PREFIX):].split("/")
        return ("storage" if method in ("GET", "HEAD") else "unknown"), parts[0]
    if not path.startswith(API_PREFIX):
        return "unknown", None
    parts = path[len(API_PREFIX):].rstrip("/").split("/")
    if len(parts) >= 2 and parts[0] == "items":
        if len(parts) == 2 and method == "GET":
            return "item", parts[1]
        if len(parts) == 3 and parts[2] == "download-info" and method == "GET":
            return "download-info", parts[1]
    if len(parts) >= 2 and parts[0] == "agreements":
        if len(parts) == 2 and method == "GET":
            return "agreement", parts[1]
        if len(parts) == 3 and parts[2] == "check" and method == "GET":
            return "agreement-check", parts[1]
        if len(parts) == 3 and parts[2] == "accept" and method == "POST":
            return "agreement-accept", parts[1]
    return "unknown", None


def parse_bearer(authorization):
    if not authorization:
        return None
    parts = authorization.split(None, 1)
    if len(parts) != 2 or parts[0].lower() != "bearer" or not parts[1].strip():
        return None
    return parts[1].strip()


def first_value(query, name):
    for key, value in query:
        if key == name:
            return value
    return None


def agreement_version(config, agreement_id):
    agreement = (config.get("agreements") or {}).get(agreement_id) or {}
    return int(agreement.get("version", 1))


def file_json(entry):
    blob = entry["_blob"]
    return {
        "version": entry["version"],
        "size": blob.size,
        "sha256": blob.sha256(),
        "allowedCountries": entry.get("allowedCountries"),
        "blockedCountries": entry.get("blockedCountries"),
    }


def json_reply(status, value):
    return Reply(status, json.dumps(value).encode("utf-8"))


def error_reply(config, request, status, detail, code=NOT_SET, agreements=None, retry_after=None, with_code=None):
    headers = {}
    if retry_after is not None:
        headers["Retry-After"] = str(retry_after)
    if status in (429, 503):
        # No body: the wait is in the header only.
        return Reply(status, b"", None, headers)
    if status == 401:
        headers["WWW-Authenticate"] = "Bearer"
    codes_on = config.get("codes", False) if with_code is None else bool(with_code)
    if code is NOT_SET:
        code = DEFAULT_CODES.get(status)
    body = {"detail": detail}
    if codes_on and code is not None:
        body["code"] = code
        if agreements is not None:
            body["agreements"] = agreements
    return Reply(status, json.dumps(body).encode("utf-8"), "application/json", headers)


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


def watch(state, server, parent):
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

    parent = open_parent(args.parent_pid)
    threading.Thread(target=watch, args=(state, server, parent), daemon=True).start()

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
