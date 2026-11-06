#!/usr/bin/env python3
"""Client for the IOSWebTestHarness app (see ../Protocol.md).

As a library:
    from harness import Harness
    h = Harness(usb=True)                         # USB through usbmuxd directly (no iproxy); usb="<udid>" picks one
    h = Harness()                                 # TCP 127.0.0.1:7790 (the simulator, or iproxy 7790 7790)
    h = Harness("192.168.0.20", token="a-long-random-token")  # network: TLS-PSK on 7791 (bind "any"; Python 3.13+)
    h.call("webview.create", url="https://example.com")
    ev = h.wait_event("console", lambda e: "ready" in e["data"]["text"], timeout=60)

As a command line tool:
    harness.py --usb hello             # direct USB (recommended for devices)
    harness.py hello                   # TCP 127.0.0.1:7790
    harness.py --host 192.168.0.20 --token a-long-random-token ping   # token: 16+ characters
    harness.py webview.load '{"url": "https://example.com"}'
    harness.py js.eval '{"script": "return document.title"}'
    harness.py --events                # print events until interrupted
    harness.py --pull Screenshots/a.png ./a.png      # fs.read in chunks
    harness.py --push ./local.bin www/remote.bin     # fs.write in chunks
"""
import argparse
import base64
import collections
import hashlib
import itertools
import json
import os
import plistlib
import queue
import selectors
import socket
import ssl
import struct
import tempfile
import sys
import threading
import time

PLAIN_PORT = 7790
TLS_PORT = 7791
PSK_IDENTITY = "IOSWebTestHarness"
PSK_ITERATIONS = 200000
DEFAULT_TIMEOUT_MS = 30000
MAX_TIMEOUT_MS = 86400000


def server_timeout_ms(args):
    """The timeout the app applies to a request (Router.timeoutMs): a positive number (not a bool), capped at a day."""
    v = args.get("timeoutMs")
    if isinstance(v, bool) or not isinstance(v, (int, float)) or not v > 0 or v != v or v == float("inf"):
        return DEFAULT_TIMEOUT_MS
    return min(v, MAX_TIMEOUT_MS)
MAX_WRITE = 16 << 20  # the app's per-fs.write limit (decoded bytes)


class HarnessError(Exception):
    def __init__(self, error):
        self.code = error.get("code")
        self.message = error.get("message")
        self.details = error.get("details")
        super().__init__(f"{self.code}: {self.message}")


def tls_context(token):
    """TLS 1.2 with a pre-shared key derived from the token, as the app's network listener expects:
    PBKDF2-HMAC-SHA256(token, salt "IOSWebTestHarness", 200000 iterations, 32 bytes), identity "IOSWebTestHarness".
    Needs Python 3.13+."""
    if not hasattr(ssl.SSLContext, "set_psk_client_callback"):
        raise RuntimeError("network (TLS-PSK) connections need Python 3.13 or later; use USB instead")
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    ctx.check_hostname = False
    ctx.verify_mode = ssl.CERT_NONE  # the pre-shared key authenticates both sides; there is no certificate
    ctx.minimum_version = ssl.TLSVersion.TLSv1_2
    ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    ctx.set_ciphers("PSK-AES128-GCM-SHA256")
    psk = hashlib.pbkdf2_hmac("sha256", token.encode(), PSK_IDENTITY.encode(), PSK_ITERATIONS, 32)
    ctx.set_psk_client_callback(lambda hint: (PSK_IDENTITY, psk))
    return ctx


def _usbmux_socket():
    if sys.platform == "win32":
        return socket.create_connection(("127.0.0.1", 27015), timeout=10)
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(10)
    s.connect("/var/run/usbmuxd")
    return s


def _usbmux_request(sock, msg, tag):
    msg = dict(msg, ClientVersionString="IOSWebTestHarness harness.py", ProgName="harness.py")
    body = plistlib.dumps(msg)
    sock.sendall(struct.pack("<IIII", 16 + len(body), 1, 8, tag) + body)
    hdr = _recv_exact(sock, 16)
    length = struct.unpack("<IIII", hdr)[0]
    return plistlib.loads(_recv_exact(sock, length - 16))


def _recv_exact(sock, n):
    buf = b""
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise ConnectionError("usbmuxd closed the connection")
        buf += chunk
    return buf


def usb_devices():
    """[(udid, device_id)] for devices attached over USB."""
    s = _usbmux_socket()
    try:
        r = _usbmux_request(s, {"MessageType": "ListDevices"}, 1)
    finally:
        s.close()
    out = []
    for d in r.get("DeviceList", []):
        p = d.get("Properties", {})
        if p.get("ConnectionType", "USB") == "USB":
            out.append((p.get("SerialNumber", ""), d["DeviceID"]))
    return out


def usb_connect(port, udid=None):
    """A socket connected to `port` on the device through usbmuxd (what iproxy does, without its partial-write bug)."""
    devices = usb_devices()
    if udid:
        devices = [d for d in devices if d[0].lower() == udid.lower()]
    if not devices:
        raise ConnectionError(f"no USB device{' ' + udid if udid else ''} attached")
    if len(devices) > 1 and not udid:
        raise ConnectionError("several USB devices attached; pass a UDID: " + ", ".join(d[0] for d in devices))
    s = _usbmux_socket()
    r = _usbmux_request(s, {"MessageType": "Connect", "DeviceID": devices[0][1],
                            "PortNumber": socket.htons(port)}, 2)
    if r.get("Number", -1) != 0:
        s.close()
        raise ConnectionError(f"usbmuxd could not connect to device port {port} (result {r.get('Number')}); is the app running?")
    return s


class Harness:
    """One connection to the app. A single I/O thread owns the (non-blocking) socket, which is what makes sharing
    a TLS connection between a reader and writers safe; callers queue requests and wait for replies and events."""

    def __init__(self, host="127.0.0.1", port=None, client="harness.py", token=None, connect_timeout=10, usb=None,
                 max_events=100000, replay_events=0, max_event_bytes=256 << 20):
        if max_events < 1:
            raise ValueError("max_events must be at least 1")
        if usb:
            sock = usb_connect(port or PLAIN_PORT, None if usb is True else usb)
        else:
            sock = socket.create_connection((host, port or (TLS_PORT if token else PLAIN_PORT)), timeout=connect_timeout)
            sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            if token:
                sock.settimeout(connect_timeout)
                sock = tls_context(token).wrap_socket(sock, server_hostname=None)  # handshake: the authentication
        sock.setblocking(False)
        self.sock = sock
        self.tls = isinstance(sock, ssl.SSLSocket)
        self.ids = itertools.count(1)
        self.lock = threading.Lock()          # pending, outgoing buffer, counters, closed
        self.pending = {}
        self.out = bytearray()
        self.queued = 0                       # bytes ever queued
        self.sent = 0                         # bytes ever sent
        self.sent_cond = threading.Condition(self.lock)
        self.cond = threading.Condition()     # events
        self.inbox = collections.deque(maxlen=max_events)
        self.all_events = collections.deque(maxlen=max_events)
        self.event_count = 0
        # Retained events are also bounded by (approximate) size: the oldest go first.
        self.max_event_bytes = max_event_bytes
        self.inbox_bytes = 0
        self.history_bytes = 0
        self.sizes = {}
        self.closed = False
        self.wake_r, self.wake_w = socket.socketpair()
        self.wake_r.setblocking(False)
        self.wake_w.setblocking(False)  # a full wake pipe already means "wake up": never block a caller on it
        self.writing = b""  # a TLS write being retried must be retried with exactly the same bytes
        # selectors (kqueue/epoll/...) rather than select(): no limit on the descriptor's number.
        self.sel = selectors.DefaultSelector()
        self.io = threading.Thread(target=self._io_loop, daemon=True)
        self.io.start()
        self.hello = None
        if client is not None:
            args = {"client": client}
            if replay_events:
                args["replayEvents"] = replay_events
            try:
                self.hello = self.call("hello", **args)
            except BaseException:
                self.close()
                raise

    # ---- I/O thread ----

    def _io_loop(self):
        buf = bytearray()
        scanned = 0  # bytes of buf already known to hold no newline (so long lines are not rescanned: no quadratic cost)
        try:
            while not self.closed:
                with self.lock:
                    want_write = bool(self.out) or bool(self.writing)
                events = selectors.EVENT_READ | (selectors.EVENT_WRITE if want_write else 0)
                try:
                    self.sel.modify(self.sock, events)
                except KeyError:
                    self.sel.register(self.sock, events)
                    self.sel.register(self.wake_r, selectors.EVENT_READ)
                ready = self.sel.select(1.0)
                r = [k.fileobj for k, m in ready if m & selectors.EVENT_READ]
                w = [k.fileobj for k, m in ready if m & selectors.EVENT_WRITE]
                if self.wake_r in r:
                    try:
                        while self.wake_r.recv(4096):
                            pass
                    except (BlockingIOError, InterruptedError):
                        pass
                if self.sock in r or (self.tls and self.sock.pending()):
                    open_ = self._read_into(buf)
                    while True:  # deliver complete lines even if the peer closed right after them
                        nl = buf.find(b"\n", scanned)
                        if nl < 0:
                            scanned = len(buf)
                            break
                        line = bytes(buf[:nl])
                        del buf[:nl + 1]
                        scanned = 0
                        if line.strip():
                            self._dispatch(json.loads(line), len(line))
                    if not open_:
                        break
                if w:
                    self._write_some()
        except (OSError, ValueError, ssl.SSLError):
            pass
        finally:
            self._shutdown()

    def _read_into(self, buf):
        """One receive (at most 1 MB): complete lines are then handled before reading more, so a steady stream of
        events cannot pile up unparsed, nor starve sending. False at EOF."""
        try:
            data = self.sock.recv(1 << 20)
        except (ssl.SSLWantReadError, ssl.SSLWantWriteError, BlockingIOError, InterruptedError):
            return True
        if not data:
            return False
        buf += data
        return True

    def _write_some(self):
        if not self.writing:
            with self.lock:
                self.writing = bytes(self.out[:256 << 10])
        if not self.writing:
            return
        try:
            n = self.sock.send(self.writing)
        except (ssl.SSLWantWriteError, ssl.SSLWantReadError, BlockingIOError, InterruptedError):
            return  # retried next time with the same self.writing
        self.writing = self.writing[n:]
        with self.lock:
            del self.out[:n]
            self.sent += n
            self.sent_cond.notify_all()

    def _dispatch(self, msg, size=0):
        if "event" in msg:
            with self.cond:
                if len(self.all_events) == self.all_events.maxlen:
                    self.history_bytes -= self.sizes.get(id(self.all_events[0]), 0)
                if len(self.inbox) == self.inbox.maxlen:
                    self.inbox_bytes -= self.sizes.get(id(self.inbox[0]), 0)
                self.sizes[id(msg)] = size
                self.all_events.append(msg)
                self.inbox.append(msg)
                self.history_bytes += size
                self.inbox_bytes += size
                while self.history_bytes > self.max_event_bytes and len(self.all_events) > 1:
                    self.history_bytes -= self.sizes.get(id(self.all_events.popleft()), 0)
                while self.inbox_bytes > self.max_event_bytes and len(self.inbox) > 1:
                    self.inbox_bytes -= self.sizes.get(id(self.inbox.popleft()), 0)
                if len(self.sizes) > 4 * (self.all_events.maxlen or 0) + 1000:
                    live = {id(e) for e in self.all_events} | {id(e) for e in self.inbox}
                    self.sizes = {k: v for k, v in self.sizes.items() if k in live}
                self.event_count += 1
                self.cond.notify_all()
            return
        with self.lock:
            slot = self.pending.pop(msg.get("id"), None)
        if slot is not None:
            slot.put(msg)
        else:
            print(f"[harness.py] unmatched reply: {str(msg)[:200]}", file=sys.stderr)

    def _shutdown(self):
        try:
            self.sel.close()
        except (OSError, ValueError):
            pass
        with self.lock:
            self.closed = True
            for slot in self.pending.values():
                slot.put({"ok": False, "error": {"code": "disconnected", "message": "connection closed"}})
            self.pending.clear()
            self.sent_cond.notify_all()
        with self.cond:
            self.cond.notify_all()
        try:
            self.sock.close()
        except OSError:
            pass

    # ---- requests ----

    def send(self, cmd, args=None, timeout_ms=None, send_timeout=None):
        """Queues a request and returns a queue that receives its reply. Raises if it cannot be sent in time (the
        connection is then closed: part of the line may be on the wire, so the stream can no longer be framed)."""
        args = dict(args or {})
        if timeout_ms is not None:
            args["timeoutMs"] = timeout_ms
        if send_timeout is None:
            send_timeout = server_timeout_ms(args) / 1000 + 10
        deadline = time.monotonic() + send_timeout
        rid = next(self.ids)
        # Encoded before registering anything; NaN/Infinity are not JSON (the app could not parse the line).
        try:
            line = (json.dumps({"id": rid, "cmd": cmd, "args": args}, allow_nan=False) + "\n").encode()
        except ValueError as e:
            raise HarnessError({"code": "bad_request", "message": f"arguments are not valid JSON: {e}"})
        slot = queue.Queue(maxsize=1)
        with self.lock:
            if self.closed:
                raise HarnessError({"code": "disconnected", "message": "connection closed"})
            self.pending[rid] = slot
            self.out += line
            self.queued += len(line)
            target = self.queued
        try:
            self.wake_w.send(b"x")
        except (BlockingIOError, OSError):
            pass  # already signalled
        with self.lock:
            while self.sent < target and not self.closed:
                left = deadline - time.monotonic()
                if left <= 0:
                    self.pending.pop(rid, None)
                    break
                self.sent_cond.wait(left)
            done = self.sent >= target
        if not done:
            self.close()
            raise HarnessError({"code": "client_timeout", "message": f"timed out sending {cmd}"})
        slot.rid = rid
        return slot

    def call(self, cmd, timeout=None, **args):
        """Runs a command and returns its result; raises HarnessError on an error reply."""
        wait = timeout if timeout is not None else server_timeout_ms(args) / 1000 + 10
        deadline = time.monotonic() + wait
        slot = self.send(cmd, args, send_timeout=wait)
        try:
            msg = slot.get(timeout=max(0.0, deadline - time.monotonic()))
        except queue.Empty:
            with self.lock:
                self.pending.pop(slot.rid, None)  # a late reply is dropped
            raise HarnessError({"code": "client_timeout", "message": f"no reply to {cmd} in {wait} s"})
        if not msg.get("ok"):
            raise HarnessError(msg.get("error") or {})
        return msg.get("result")

    # ---- events ----

    def events_snapshot(self):
        """A copy of all_events that is safe to iterate while events keep arriving."""
        with self.cond:
            return list(self.all_events)

    def next_event(self, timeout=None):
        """Removes and returns the oldest unconsumed event; None on timeout or once the connection has closed."""
        deadline = None if timeout is None else time.monotonic() + timeout
        with self.cond:
            while not self.inbox:
                if self.closed:
                    return None
                left = None if deadline is None else deadline - time.monotonic()
                if left is not None and left <= 0:
                    return None
                self.cond.wait(left)
            e = self.inbox.popleft()
            self.inbox_bytes -= self.sizes.get(id(e), 0)
            return e

    def wait_event(self, name, predicate=None, timeout=30):
        """Waits for an event called `name` (prefix match if it ends with '.') satisfying `predicate`, and removes it.
        Other events stay queued. The predicate runs without any lock held (so it may itself call the app), once per
        event."""
        def matches(e):
            ok = e["event"].startswith(name) if name.endswith(".") else e["event"] == name
            return ok and (predicate is None or predicate(e))

        deadline = time.monotonic() + timeout
        rejected = set()  # ids of events already found not to match
        while True:
            with self.cond:
                snapshot = [e for e in self.inbox if id(e) not in rejected]
                seen = self.event_count
            for e in snapshot:
                if time.monotonic() >= deadline:
                    raise TimeoutError(f"no {name} event in {timeout} s")
                if not matches(e):
                    rejected.add(id(e))
                    continue
                with self.cond:
                    for i, x in enumerate(self.inbox):
                        if x is e:
                            del self.inbox[i]
                            self.inbox_bytes -= self.sizes.get(id(e), 0)
                            return e
                # taken by a concurrent waiter meanwhile; keep looking
            with self.cond:
                live = {id(e) for e in self.inbox}
                rejected &= live  # forget events no longer queued (their ids may be reused)
                if self.closed:
                    raise ConnectionError(f"connection closed while waiting for {name}")
                left = deadline - time.monotonic()
                if left <= 0:
                    raise TimeoutError(f"no {name} event in {timeout} s")
                if self.event_count == seen:
                    self.cond.wait(left)

    def drain_events(self):
        """Removes and returns every event not yet consumed."""
        with self.cond:
            out = list(self.inbox)
            self.inbox.clear()
            self.inbox_bytes = 0
            return out

    # ---- files ----

    def pull(self, remote, local, chunk=16 << 20, consistent=True):
        """Copies Documents/<remote> to `local` with fs.read. `local` is replaced only once the copy is complete.
        consistent: fail if the file changes during the copy (turn off for a file that is being appended to, such as
        the session log, where a copy of a prefix is what you want)."""
        if chunk <= 0:
            raise ValueError("chunk must be positive")
        # A short temporary name in the destination's folder (the destination's own name may be near the limit).
        fd, tmp = tempfile.mkstemp(prefix=".pull-", suffix=".part", dir=os.path.dirname(os.path.abspath(local)))
        offset = 0
        size = None
        before = self.call("fs.stat", path=remote) if consistent else None  # the version being copied
        try:
            with os.fdopen(fd, "wb") as f:
                while True:
                    r = self.call("fs.read", path=remote, offset=offset, length=chunk, timeoutMs=120000)
                    if size is None:
                        size = r["size"]
                    elif consistent and r["size"] != size:
                        raise HarnessError({"code": "internal", "message": f"{remote} changed during the copy ({size} -> {r['size']} bytes)"})
                    data = base64.b64decode(r["base64"])
                    f.write(data)
                    offset += len(data)
                    if r["eof"]:
                        break
                    if not data:
                        raise HarnessError({"code": "internal", "message": f"fs.read returned no data at offset {offset} before eof"})
            after = self.call("fs.stat", path=remote) if consistent else None
            if consistent and (after["size"], after["modified"]) != (before["size"], before["modified"]):
                raise HarnessError({"code": "internal", "message": f"{remote} changed during the copy; try again"})
            os.replace(tmp, local)
            return offset
        finally:
            if os.path.exists(tmp):
                os.remove(tmp)

    def push(self, local, remote, chunk=8 << 20):
        """Copies `local` to Documents/<remote> with fs.write (chunks of at most 16 MB, the app's limit)."""
        if not 0 < chunk <= MAX_WRITE:
            raise ValueError(f"chunk must be between 1 and {MAX_WRITE}")
        offset = 0
        with open(local, "rb") as f:
            while True:
                data = f.read(chunk)
                if not data and offset > 0:
                    return offset
                self.call("fs.write", path=remote, base64=base64.b64encode(data).decode(), offset=offset,
                          truncate=offset == 0, timeoutMs=120000)
                offset += len(data)
                if len(data) < chunk:
                    return offset

    def close(self):
        with self.lock:
            self.closed = True
        try:
            self.wake_w.send(b"x")
        except OSError:
            pass
        if threading.current_thread() is not self.io:
            self.io.join(timeout=5)
        for s in (self.wake_r, self.wake_w):
            try:
                s.close()
            except OSError:
                pass


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("cmd", nargs="?", help="command name, e.g. webview.load")
    p.add_argument("args", nargs="?", default="{}", help="JSON object of arguments")
    p.add_argument("--usb", action="store_true", help="connect over USB through usbmuxd (no iproxy); --udid picks a device")
    p.add_argument("--udid", help="device UDID for --usb when several are attached")
    p.add_argument("--host", default="127.0.0.1")
    p.add_argument("--port", type=int, help=f"default {PLAIN_PORT}, or {TLS_PORT} with --token")
    p.add_argument("--token", help="connect over the network with TLS-PSK using this token (app with bind \"any\")")
    p.add_argument("--events", action="store_true", help="print events until interrupted")
    p.add_argument("--pull", nargs=2, metavar=("REMOTE", "LOCAL"))
    p.add_argument("--push", nargs=2, metavar=("LOCAL", "REMOTE"))
    a = p.parse_args()

    h = Harness(a.host, a.port, client="harness.py-cli", token=a.token, usb=(a.udid or True) if a.usb else None)
    try:
        if a.pull:
            print(f"{h.pull(*a.pull)} bytes")
        elif a.push:
            print(f"{h.push(*a.push)} bytes")
        elif a.cmd:
            args = json.loads(a.args)
            if not isinstance(args, dict):
                p.error("args must be a JSON object")
            try:
                print(json.dumps(h.call(a.cmd, **args), indent=2))
            except HarnessError as e:
                print(json.dumps({"code": e.code, "message": e.message, "details": e.details}, indent=2), file=sys.stderr)
                sys.exit(1)
        if a.events:
            try:
                while True:
                    e = h.next_event()
                    if e is None:
                        print("[harness.py] connection closed", file=sys.stderr)
                        break
                    print(json.dumps(e), flush=True)
            except KeyboardInterrupt:
                pass
    finally:
        h.close()


if __name__ == "__main__":
    main()
