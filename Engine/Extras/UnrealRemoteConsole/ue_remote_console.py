#!/usr/bin/env python3
"""
UE Remote Console -- cross-platform entry point.

Auto-discovers platform-specific discovery backends by scanning
Engine/Platforms/*/Extras/UnrealRemoteConsole/discovery.py
(same convention as ushell).

Usage:
    python ue_remote_console.py                              # Auto-detect
    python ue_remote_console.py --platform <name>            # Force platform
    python ue_remote_console.py --host 10.0.0.5 --port 4600  # Direct TCP
    python ue_remote_console.py -c "stat unit"               # Single command
"""

import argparse
import importlib.util
import os
import queue
import socket
import sys
import threading
import time

_SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
if _SCRIPT_DIR not in sys.path:
    sys.path.insert(0, _SCRIPT_DIR)

from remote_console import (
    RemoteConsole, DEFAULT_TIMEOUT, interactive_loop, pipe_mode,
    _format_log_msg, _disable_colors, _run_self_tests,
)


def _find_engine_platforms_dir():
    """Find Engine/Platforms/ by walking up from this script."""
    # Script is at Engine/Extras/UnrealRemoteConsole/ue_remote_console.py
    d = _SCRIPT_DIR
    for _ in range(5):
        candidate = os.path.join(d, 'Engine', 'Platforms')
        if os.path.isdir(candidate):
            return candidate
        # Also check if we're already inside Engine/
        candidate = os.path.join(d, 'Platforms')
        if os.path.isdir(candidate) and os.path.basename(d) == 'Engine':
            return candidate
        d = os.path.dirname(d)
    return None


def _discover_backends():
    """Scan Engine/Platforms/*/Extras/UnrealRemoteConsole/discovery.py"""
    platforms_dir = _find_engine_platforms_dir()
    if not platforms_dir:
        return {}

    backends = {}
    for platform_name in os.listdir(platforms_dir):
        discovery_path = os.path.join(
            platforms_dir, platform_name, 'Extras', 'UnrealRemoteConsole', 'discovery.py')
        if not os.path.isfile(discovery_path):
            continue
        try:
            spec = importlib.util.spec_from_file_location(
                f"remote_console_discovery_{platform_name}", discovery_path)
            mod = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(mod)
            required = ('PLATFORM_NAME', 'PLATFORM_ALIASES', 'is_available', 'discover', 'resolve')
            if not all(hasattr(mod, a) for a in required):
                continue
            for alias in mod.PLATFORM_ALIASES:
                backends[alias.lower()] = mod
            backends[mod.PLATFORM_NAME.lower()] = mod
        except Exception as e:
            print(f"Warning: Failed to load {discovery_path}: {e}", file=sys.stderr)
    return backends


if sys.platform == "win32":
    import ctypes
    import struct

    # Windows otherwise retries SYN twice after an RST, so a refused probe takes ~2s.
    _SIO_TCP_INITIAL_RTO = 0x98000011
    _NO_SYN_RETRANSMIT = struct.pack("<HBx", 0xFFFF, 0xFE)  # TCP_INITIAL_RTO_PARAMETERS
    _ws2_32 = ctypes.WinDLL("ws2_32")
    _ws2_32.WSAIoctl.argtypes = [ctypes.c_size_t, ctypes.c_ulong, ctypes.c_char_p, ctypes.c_ulong,
                                 ctypes.c_void_p, ctypes.c_ulong, ctypes.POINTER(ctypes.c_ulong),
                                 ctypes.c_void_p, ctypes.c_void_p]

    def _disable_syn_retransmit(sock):
        returned = ctypes.c_ulong()
        _ws2_32.WSAIoctl(sock.fileno(), _SIO_TCP_INITIAL_RTO, _NO_SYN_RETRANSMIT,
                         len(_NO_SYN_RETRANSMIT), None, 0, ctypes.byref(returned), None, None)


def _probe_port(host, port, timeout=1.0):
    """Try a TCP connect to check if something is listening. Returns True if reachable."""
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
            sock.settimeout(timeout)
            if sys.platform == "win32":
                _disable_syn_retransmit(sock)
            sock.connect((host, port))
        return True
    except OSError:
        return False


def _discover_backend(mod, args):
    """Returns [(target_info, host, port, label)], or None if the backend's SDK is unavailable."""
    if not mod.is_available():
        return None
    try:
        return [(t, *mod.resolve(t)) for t in mod.discover(args=args, quiet=True)]
    except Exception:
        return []


def _discover_all_targets(backends, args=None, quiet=False):
    """Discover targets across all available platform backends.

    Each backend's SDK discovery runs on its own thread, and each discovered target
    is probed as soon as it is found, to verify the UE process is actually running.
    Returns a list of (platform_mod, target_info) tuples in backend order.
    """
    # Daemon threads and a polled get() so Ctrl+C never waits on a slow SDK tool.
    events = queue.Queue()

    def spawn(key, fn, *fn_args):
        def run():
            try:
                result = fn(*fn_args)
            except Exception:
                result = None
            events.put((key, result))
        threading.Thread(target=run, daemon=True).start()

    mods = list(dict.fromkeys(backends.values()))
    for mod_index, mod in enumerate(mods):
        spawn((mod_index, None), _discover_backend, mod, args)

    # Some backends tunnel to the target over a proxy where a probe connect() is
    # NOT free -- e.g. iOS 'iproxy', which accepts the probe as a real client and
    # tears down the freshly-built USB bridge on close, poisoning the caller's
    # first real connect. Such backends set PROBE_TARGETS = False; their discover()
    # already confirmed the device is present, so we accept them without probing.
    found = []  # ((mod_index, target_index), mod, target_info)
    candidates = {}
    any_available = False
    pending = len(mods)
    while pending:
        try:
            (mod_index, target_index), result = events.get(timeout=0.1)
        except queue.Empty:
            continue
        pending -= 1
        mod = mods[mod_index]
        if target_index is None:
            if result is None:
                continue
            any_available = True
            if not result and not quiet:
                print(f"  {mod.PLATFORM_NAME}: no targets found", file=sys.stderr)
            for target_index, candidate in enumerate(result):
                key = (mod_index, target_index)
                if getattr(mod, "PROBE_TARGETS", True):
                    candidates[key] = candidate
                    spawn(key, _probe_port, candidate[1], candidate[2])
                    pending += 1
                else:
                    found.append((key, mod, candidate[0]))
        else:
            t, host, port, label = candidates[(mod_index, target_index)]
            if result:
                found.append(((mod_index, target_index), mod, t))
            elif not quiet:
                print(f"  {label or mod.PLATFORM_NAME}: devkit found but port {port} not responding (game not running?)",
                      file=sys.stderr)

    if not any_available and not quiet:
        print("  No platform SDKs available.", file=sys.stderr)
    found.sort(key=lambda f: f[0])
    return [(mod, t) for _, mod, t in found]


def _select_target(all_targets):
    """Present a selection menu when multiple targets are found.

    Returns the selected (platform_mod, target_info) tuple, or None if aborted.
    """
    print("\nMultiple targets found:", file=sys.stderr)
    for i, (mod, info) in enumerate(all_targets, 1):
        host, port, label = mod.resolve(info)
        print(f"  [{i}] {label or mod.PLATFORM_NAME} ({host}:{port})", file=sys.stderr)

    while True:
        try:
            choice = input(f"\nSelect target [1-{len(all_targets)}]: ").strip()
        except (KeyboardInterrupt, EOFError):
            print("\nAborted.", file=sys.stderr)
            return None
        try:
            idx = int(choice)
            if 1 <= idx <= len(all_targets):
                return all_targets[idx - 1]
        except ValueError:
            pass
        print(f"Invalid choice. Enter a number between 1 and {len(all_targets)}.", file=sys.stderr)


def main():
    backends = _discover_backends()

    parser = argparse.ArgumentParser(
        description="UE Remote Console",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="""
Examples:
  %(prog)s                              Auto-detect platform and connect
  %(prog)s --platform <name>            Force platform backend
  %(prog)s --host 10.0.0.5 --port 4600  Direct TCP (any platform)
  %(prog)s -c "stat unit"               Single command
""")
    parser.add_argument("--host", help="Target IP (bypasses platform discovery)")
    parser.add_argument("--port", type=int, help="Target port (bypasses platform discovery)")
    parser.add_argument("--platform", help="Force platform backend (see --list-platforms)")
    parser.add_argument("-c", "--command", action="append",
                        help="Execute command(s) and exit")
    parser.add_argument("-t", "--timeout", type=float, default=DEFAULT_TIMEOUT,
                        help=f"Response timeout in seconds (default: {DEFAULT_TIMEOUT})")
    parser.add_argument("-v", "--verbose", action="store_true",
                        help="Diagnostic debug output")
    parser.add_argument("--debug-log-raw", metavar="FILE",
                        help="Log raw bytes received from server to FILE")
    parser.add_argument("--debug-log-decoded", metavar="FILE",
                        help="Log decoded text to FILE (UTF-8)")
    parser.add_argument("--test", action="store_true",
                        help="Run self-tests and exit")
    parser.add_argument("--list-platforms", action="store_true",
                        help="List discovered platform backends and exit")
    parser.add_argument("--no-color", action="store_true",
                        help="Disable colored output")

    for mod in dict.fromkeys(backends.values()):
        if hasattr(mod, 'add_arguments'):
            try:
                mod.add_arguments(parser)
            except Exception:
                pass

    args = parser.parse_args()

    if args.no_color:
        _disable_colors()

    if args.test:
        _run_self_tests()
        return

    if args.list_platforms:
        seen = set()
        for mod in backends.values():
            if id(mod) not in seen:
                seen.add(id(mod))
                avail = "available" if mod.is_available() else "not available"
                aliases = ", ".join(mod.PLATFORM_ALIASES)
                print(f"  {mod.PLATFORM_NAME:<20s} ({avail})  aliases: {aliases}")
        if not backends:
            print("  No platform backends found.")
        return

    # Resolve platform
    platform_mod = None
    if args.host and args.port:
        pass
    elif args.platform:
        platform_mod = backends.get(args.platform.lower())
        if not platform_mod:
            avail = ", ".join(sorted(set(m.PLATFORM_NAME.lower() for m in backends.values())))
            print(f"Error: Unknown platform '{args.platform}'. Available: {avail or 'none'}",
                  file=sys.stderr)
            sys.exit(1)

    # Discover target
    host, port, label = args.host, args.port, None
    if host and not port:
        print("Error: --port is required with --host.", file=sys.stderr)
        sys.exit(1)
    if port and not host:
        print("Error: --host is required with --port.", file=sys.stderr)
        sys.exit(1)

    if not host or not port:
        if platform_mod:
            # Explicit --platform: discover only from that backend
            print(f"Using {platform_mod.PLATFORM_NAME} discovery...", file=sys.stderr)
            targets = platform_mod.discover(args=args)
            if not targets:
                print(f"No targets found. Retrying every 1s (Ctrl+C to abort)...", file=sys.stderr)
                while not targets:
                    try:
                        time.sleep(1.0)
                    except KeyboardInterrupt:
                        print("\nAborted.", file=sys.stderr)
                        sys.exit(1)
                    targets = platform_mod.discover(args=args, quiet=True)
            target_info = targets[0]
            host, port, label = platform_mod.resolve(target_info)
        else:
            # Auto-detect: discover across ALL platforms, present menu if multiple
            print("Scanning for targets...", file=sys.stderr)
            try:
                all_targets = _discover_all_targets(backends, args=args)
                if not all_targets:
                    print("No targets found. Retrying every 1s (Ctrl+C to abort)...", file=sys.stderr)
                while not all_targets:
                    time.sleep(1.0)
                    all_targets = _discover_all_targets(backends, args=args, quiet=True)
            except KeyboardInterrupt:
                print("\nAborted.", file=sys.stderr)
                sys.exit(1)

            if len(all_targets) == 1:
                platform_mod, target_info = all_targets[0]
            else:
                selection = _select_target(all_targets)
                if selection is None:
                    sys.exit(1)
                platform_mod, target_info = selection

            host, port, label = platform_mod.resolve(target_info)

        print(f"Found {label or 'target'} at {host}:{port}", file=sys.stderr)

    console = RemoteConsole(host, port, timeout=args.timeout, verbose=args.verbose,
                            log_file=args.debug_log_raw, decoded_log_file=args.debug_log_decoded)
    if label:
        console.label = label

    # Without a label there is no identity to re-find the target by, so reconnect
    # retries the same endpoint instead of risking a switch to another device.
    if platform_mod and not args.host and label:
        console.set_endpoint_discovery(
            lambda: _rediscover(platform_mod, args, label))

    print(f"Connecting to {host}:{port}...", file=sys.stderr)

    if not console.connect(quiet=True):
        print("Connection failed, retrying every 1s (Ctrl+C to abort)...", file=sys.stderr)
        while not console.connect(quiet=True):
            try:
                time.sleep(1.0)
            except KeyboardInterrupt:
                print("\nAborted.", file=sys.stderr)
                sys.exit(1)
            console.try_rediscover_endpoint()

    print("Connected.", file=sys.stderr)

    try:
        if args.command:
            _last_log_time = [time.monotonic()]
            def _cmd_log_cb(msg):
                print(f"  {_format_log_msg(msg)}")
                _last_log_time[0] = time.monotonic()
            console.set_log_callback(_cmd_log_cb)
            for cmd in args.command:
                resp = console.execute(cmd)
                if resp.get("error"):
                    print(f"Error: {resp['error']}")
                _last_log_time[0] = time.monotonic()
            while time.monotonic() - _last_log_time[0] < 0.15:
                time.sleep(0.05)
        elif sys.stdin.isatty():
            interactive_loop(console)
        else:
            pipe_mode(console)
    except (ConnectionError, TimeoutError) as e:
        print(f"Connection lost: {e}", file=sys.stderr)
    finally:
        console.close(permanent=True)


def _rediscover(platform_mod, args, label):
    """Re-find the target identified by label (the port may change across game restarts).

    Never switch to a different target: that would show another device's output in
    this console, and kick that device's own console from servers that accept one
    client. Backends must therefore return a label that identifies the device; if
    several targets still share it, or there is no label, none is chosen.
    """
    if not label:
        return None, None, None
    # Runs on the reconnect thread, which an exception would end for good: a failing
    # backend means nothing found this time, and a bad entry only skips that target.
    try:
        targets = platform_mod.discover(args=args, quiet=True)
    except Exception:
        targets = []
    resolved = []
    for target in targets:
        try:
            resolved.append(platform_mod.resolve(target))
        except Exception:
            pass
    matches = [r for r in resolved if r[2] == label]
    if len(matches) > 1 and label not in _ambiguous_labels_reported:
        _ambiguous_labels_reported.add(label)
        print(f"  [{len(matches)} targets are labeled '{label}'; not reconnecting to any of them]",
              file=sys.stderr)
    return matches[0] if len(matches) == 1 else (None, None, None)


_ambiguous_labels_reported = set()


if __name__ == "__main__":
    main()
