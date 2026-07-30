"""
iOS discovery backend for UE Remote Console.

The iOS server (see Engine/Source/Runtime/Launch/Private/TcpRemoteConsole.cpp) is
enabled by default in non-shipping builds and binds to loopback on the device.
iOS has no direct network path to an arbitrary device port, so discovery tunnels
the device-side port to the host over USB with 'iproxy' (libimobiledevice), the
iOS analogue of Android's 'adb forward'. The game needs no -RemoteConsoleIP
argument. If the game runs with -RemoteConsolePort=N, pass a matching
--ios-device-port N.

Unlike 'adb forward' (which returns immediately), 'iproxy' is a long-lived
foreground proxy: discover() spawns one per device and keeps the process alive
for the session, tearing it down at exit.

Auto-discovered by the cross-platform entry point via:
    Engine/Platforms/IOS/Extras/UnrealRemoteConsole/discovery.py
"""

import atexit
import os
import socket
import subprocess
import sys
import time

PLATFORM_NAME = "IOS"
PLATFORM_ALIASES = ["ios", "iphoneos", "iphone"]

# The cross-platform entry point normally probes each discovered target with a
# throwaway connect() to confirm the game is running. That is unsafe here: a
# probe connect to iproxy is accepted as a real client and tears down the USB
# bridge on close, poisoning the first genuine connection. discover() already
# confirms the device is attached via idevice_id, so opt out of the probe.
PROBE_TARGETS = False

DEVICE_PORT = 4600
TOOL_TIMEOUT_SECONDS = 5.0
FORWARD_READY_POLL_SECONDS = 0.05
# Settle time after iproxy's local listener is up, before we hand the port to a
# client. iproxy accepts locally the instant it starts listening, but the USB
# muxer that bridges to the device port needs a moment to warm up; connecting
# during that window can time out. We must NOT probe readiness with a real
# connect() -- iproxy accepts it as a client and tears down the bridge on close,
# which poisons the caller's first real connection.
FORWARD_SETTLE_SECONDS = 0.4

# Bundled libimobiledevice: this file is at
# Engine/Platforms/IOS/Extras/UnrealRemoteConsole/discovery.py, so the Mac tools
# live four directories up under Engine/Extras/ThirdPartyNotUE/libimobiledevice/Mac.
_SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
_BUNDLED_LIMD_DIR = os.path.normpath(os.path.join(
    _SCRIPT_DIR, "..", "..", "..", "..", "Extras", "ThirdPartyNotUE",
    "libimobiledevice", "Mac"))

# Live iproxy proxies, keyed by (udid, device_port) -> subprocess.Popen. Kept at
# module scope so Python does not garbage-collect (and kill) the tunnel, and torn
# down at interpreter exit.
_ACTIVE_PROXIES = {}


def _tool_path(tool):
    """Locate a libimobiledevice tool: bundled Mac build first, then PATH."""
    bundled = os.path.join(_BUNDLED_LIMD_DIR, tool)
    if os.path.isfile(bundled) and os.access(bundled, os.X_OK):
        return bundled
    import shutil
    return shutil.which(tool)


def _tool_env():
    """Environment that lets the bundled tools find their sibling dylibs."""
    env = os.environ.copy()
    if os.path.isdir(_BUNDLED_LIMD_DIR):
        existing = env.get("DYLD_LIBRARY_PATH", "")
        env["DYLD_LIBRARY_PATH"] = (
            _BUNDLED_LIMD_DIR + (os.pathsep + existing if existing else ""))
    return env


def _run_tool(tool, tool_args):
    """Run a libimobiledevice tool. Returns stdout, or None on any failure."""
    path = _tool_path(tool)
    if not path:
        return None
    try:
        result = subprocess.run([path] + tool_args, capture_output=True, text=True,
                                timeout=TOOL_TIMEOUT_SECONDS, env=_tool_env())
    except (OSError, subprocess.TimeoutExpired):
        return None
    if result.returncode != 0:
        return None
    return result.stdout


def add_arguments(parser):
    """Add iOS-specific CLI arguments."""
    parser.add_argument("--ios-udid",
                        help="Only connect to the device with this UDID")
    parser.add_argument("--ios-device-port", type=int,
                        help=f"Device-side remote console port (default {DEVICE_PORT})")


def is_available():
    """Available when the iproxy and idevice_id tools can be located."""
    return _tool_path("iproxy") is not None and _tool_path("idevice_id") is not None


def _list_devices():
    """Return UDIDs of devices attached via USB (skips network-only devices)."""
    output = _run_tool("idevice_id", ["-l"])
    if output is None:
        return []
    return [line.strip() for line in output.splitlines() if line.strip()]


def _pick_free_port():
    """Ask the OS for a free loopback TCP port for iproxy to bind locally."""
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]
    finally:
        sock.close()


def _ensure_forward(udid, device_port):
    """Return a live host-side port tunnelled to device_port over USB via iproxy.

    Reuses an existing proxy for the same (udid, device_port); otherwise spawns a
    new iproxy and lets it settle. Returns None on failure.

    We deliberately do NOT probe readiness with a test connect(): iproxy accepts
    such a probe as a real client and tears down the freshly-established USB bridge
    when we close it, which makes the caller's first genuine connection time out.
    Instead we confirm iproxy launched, then wait a brief fixed settle for its USB
    muxer to warm up.
    """
    key = (udid, device_port)
    existing = _ACTIVE_PROXIES.get(key)
    if existing is not None and existing.proc.poll() is None:
        return existing.local_port

    iproxy = _tool_path("iproxy")
    if not iproxy:
        return None

    local_port = _pick_free_port()
    # This iproxy build takes positional LOCAL_PORT DEVICE_PORT (not LOCAL:DEVICE).
    cmd = [iproxy, "-u", udid, str(local_port), str(device_port)]
    try:
        proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL,
                                stderr=subprocess.DEVNULL, env=_tool_env())
    except OSError:
        return None

    # Give iproxy a moment to start up, then confirm it didn't exit immediately
    # (bad UDID / local port in use / no device). We poll the process rather than
    # the socket so we never open a bridge-consuming probe connection.
    deadline = time.monotonic() + FORWARD_SETTLE_SECONDS
    while time.monotonic() < deadline:
        if proc.poll() is not None:
            return None  # iproxy exited early.
        time.sleep(FORWARD_READY_POLL_SECONDS)

    if proc.poll() is not None:
        return None

    _ACTIVE_PROXIES[key] = _Proxy(proc, local_port)
    return local_port


class _Proxy:
    """A running iproxy tunnel and the local port it exposes."""
    __slots__ = ("proc", "local_port")

    def __init__(self, proc, local_port):
        self.proc = proc
        self.local_port = local_port


def _terminate(proc):
    try:
        proc.terminate()
        try:
            proc.wait(timeout=1.0)
        except subprocess.TimeoutExpired:
            proc.kill()
    except OSError:
        pass


# atexit covers normal exit and Ctrl+C (SIGINT unwinds as KeyboardInterrupt).
# A hard kill (SIGTERM/SIGKILL) can orphan an iproxy; not handled here.
@atexit.register
def _shutdown_proxies():
    for proxy in _ACTIVE_PROXIES.values():
        if proxy.proc.poll() is None:
            _terminate(proxy.proc)
    _ACTIVE_PROXIES.clear()


def discover(args=None, quiet=False):
    """Return one candidate per attached device, tunnelled over iproxy."""
    if not is_available():
        if not quiet:
            print("Error: iproxy/idevice_id not found (looked in the bundled "
                  "Engine/Extras/ThirdPartyNotUE/libimobiledevice/Mac and on PATH). "
                  "These tools are macOS-only.", file=sys.stderr)
        return []

    device_port = (getattr(args, "ios_device_port", None) if args else None) or DEVICE_PORT
    udid_filter = getattr(args, "ios_udid", None) if args else None

    targets = []
    for udid in _list_devices():
        if udid_filter and udid != udid_filter:
            continue
        local_port = _ensure_forward(udid, device_port)
        if local_port is None:
            continue
        targets.append({
            "host": "127.0.0.1",
            "port": local_port,
            "label": f"iOS@{udid}",
        })
    return targets


def resolve(target_info):
    """Resolve a discovered target to (host, port, label)."""
    return (target_info["host"], target_info["port"], target_info.get("label", "iOS"))
