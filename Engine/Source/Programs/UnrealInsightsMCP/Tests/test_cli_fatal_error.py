"""A fatal error in the CLI leaves diagnostics: every record written before it reaches stdout, and stderr has the error
with its callstack (a crash's from the function that crashed, on Windows and Linux), which the -abslog file gets too; trace_export_stream reports them (exit_code, stderr).
UNREAL_INSIGHTS_MCP_TEST_FATAL ends the CLI once its export is done: with a fatal error (fatal, as a failed check gives),
or with a null pointer write on an engine thread (crash, as the analysis runs on one). Before, a crash left nothing on
stderr, nor did a fatal error on Windows, and what stdout still buffered was lost. On Linux and Mac, SIGTERM keeps its
default action, so trace_export_stream's cancel still ends an export blocked writing to a full pipe. No trace file
needed. Any platform (the SIGTERM section on Linux and Mac)."""
import os
import signal
import subprocess
import time

from common import (EXE, IS_LINUX, IS_MAC, IS_WINDOWS, Proxy, check, env_for, fresh_state, info, kill_at_exit, need,
                    report, require_exe, run_exe, section)
from trace_writer import UINT32, UINT8_ARRAY, WIDE_STRING, TraceWriter, varint

require_exe()

# Scopes enough for an export (one record of 510 KB) past a pipe's buffer (64 KiB on Linux) and the C runtime's stdout
# buffer many times over.
SCOPES = 20_000
CLI_ARGS = ["-logger=CpuProfiler"]
# The exit code of a fatal error, as without the CLI's handler: FPlatformMisc::RequestExit with a critical error.
FATAL_EXIT = 1 if IS_LINUX else 3
# EXCEPTION_ACCESS_VIOLATION, as a process's exit code (Windows); the signal of a null pointer write elsewhere.
ACCESS_VIOLATION = 0xC0000005
CRASH_SIGNALS = (signal.SIGSEGV, signal.SIGBUS) if IS_MAC else (getattr(signal, "SIGSEGV", 11),)


def write_scopes_trace(path):
    """SCOPES CPU scopes of one timer on the game thread, a millisecond apart from 1 ms (TraceServices checks that a cycle
    is above 0), in batches of 100."""
    with TraceWriter(path) as trace:
        trace.declare("CpuProfiler", "EventSpec", [("Id", UINT32), ("Name", WIDE_STRING)])
        trace.declare("CpuProfiler", "EventBatchV3", [("Data", UINT8_ARRAY)])
        trace.event("CpuProfiler", "EventSpec", Id=1, Name="SynthFatalScope")
        for batch in range(SCOPES // 100):
            data = b""
            for index in range(batch * 100, batch * 100 + 100):
                begin, end = trace.cycle((index + 1) * 0.001), trace.cycle((index + 1) * 0.001 + 0.0005)
                data += varint((begin << 2) | 1) + varint(1 << 1) + varint(end << 2)
            trace.event("CpuProfiler", "EventBatchV3", Data=data)


def cli_env(kind=None):
    env = env_for(state, None)
    if kind is not None:
        env["UNREAL_INSIGHTS_MCP_TEST_FATAL"] = kind
    return env


def crashed(code):
    return code == ACCESS_VIOLATION if IS_WINDOWS else code is not None and -code in CRASH_SIGNALS


state = fresh_state("cli_fatal_error")
os.makedirs(state, exist_ok=True)
trace_path = os.path.join(state, "scopes.utrace")
write_scopes_trace(trace_path)

section("the export without a fatal error")
baseline = run_exe([EXE, trace_path, *CLI_ARGS], env=cli_env(), timeout=120)
need(baseline.returncode == 0 and len(baseline.stdout) > 1 << 18,
     f"the CLI exported the scopes ({baseline.returncode}, {len(baseline.stdout)} bytes; stderr {baseline.stderr[-300:]!r})")
check(b"fatal error" not in baseline.stderr, f"no fatal error on stderr ({baseline.stderr[-200:]!r})")

section("a fatal error (as a failed check gives): every record on stdout, the error and its callstack on stderr, the exit "
        "code of a fatal error")
fatal = run_exe([EXE, trace_path, *CLI_ARGS], env=cli_env("fatal"), timeout=120)
fatal_err = fatal.stderr.decode(errors="replace")
check(fatal.returncode == FATAL_EXIT, f"exit code {FATAL_EXIT} ({fatal.returncode})")
check(fatal.stdout == baseline.stdout,
      f"stdout has every record of the export ({len(fatal.stdout)} of {len(baseline.stdout)} bytes)")
check("UnrealInsightsMCP: fatal error: LowLevelFatalError" in fatal_err and "UNREAL_INSIGHTS_MCP_TEST_FATAL=fatal" in fatal_err,
      f"stderr has the error and its message ({fatal_err[:300]!r})")
check("TriggerTestFatalError" in fatal_err, f"stderr has the callstack, with the function that failed ({fatal_err[:600]!r})")

section("a crash on an engine thread: every record on stdout, the crash and its callstack on stderr, and in the -abslog "
        "file; the exit code of the exception (Windows), or the signal")
log_path = os.path.join(state, "cli.log")
crash = run_exe([EXE, trace_path, *CLI_ARGS, f"-abslog={log_path}"], env=cli_env("crash"), timeout=120)
crash_err = crash.stderr.decode(errors="replace")
check(crashed(crash.returncode), f"the process ended with the crash's exception or signal ({crash.returncode})")
# The report names the signal that ended the process (Mac can give SIGBUS for the write).
wanted = ("unhandled exception 0xC0000005" if IS_WINDOWS
          else f"({signal.Signals(-crash.returncode).name})" if crashed(crash.returncode) else "(SIGSEGV)")
check(crash.stdout == baseline.stdout,
      f"stdout has every record of the export ({len(crash.stdout)} of {len(baseline.stdout)} bytes)")
check("UnrealInsightsMCP: fatal error: " in crash_err and wanted in crash_err, f"stderr has the crash ({crash_err[:300]!r})")
check("FCrashRunnable" in crash_err, f"stderr has the callstack, with the function that crashed ({crash_err[:600]!r})")
frames = [line for line in crash_err.splitlines() if line.startswith("0x")]
if IS_MAC:
    info("not checked on Mac: where the callstack starts")
else:
    check(frames and "FCrashRunnable" in frames[0],
          f"the callstack starts at the function that crashed, not in the crash handler ({frames[:3]})")
log_text = open(log_path, encoding="utf-8", errors="replace").read() if os.path.exists(log_path) else ""
check(wanted in log_text and "FCrashRunnable" in log_text,
      f"the -abslog file has the crash and its callstack ({len(log_text)} characters; {log_text[-400:]!r})")

section("trace_export_stream reports a crashed export: the child's exit code and its stderr, with the crash")
p = Proxy(env_for(state, "cli-fatal-error", UNREAL_INSIGHTS_MCP_TEST_FATAL="crash"), mode_args=())
opened = p.tool_result(1, "trace_open", {"file_path": trace_path}, timeout=120)
need(isinstance(opened, dict) and opened.get("status") == "ok", f"the trace opened ({str(opened)[:160]})")
output_path = os.path.join(state, "export.jsonl")
result = p.tool_result(2, "call_tool", {"toolset_name": "trace-export", "tool_name": "trace_export_stream",
                                        "arguments": {"logger": "CpuProfiler", "output_path": output_path}}, timeout=300)
result = result if isinstance(result, dict) else {}
exit_code = result.get("exit_code")
exit_code = int(exit_code) & 0xFFFFFFFF if IS_WINDOWS and isinstance(exit_code, (int, float)) else exit_code
check(crashed(exit_code) if IS_WINDOWS else exit_code not in (None, 0),
      f"the tool reports the child's exit code ({result.get('exit_code')})")
check("UnrealInsightsMCP: fatal error: " in str(result.get("stderr", "")) and wanted in str(result.get("stderr", "")),
      f"the tool reports the child's stderr, with the crash ({str(result)[:400]})")
p.close()

section("Linux and Mac: SIGTERM keeps its default action, also for an export blocked writing to a full pipe")
if IS_WINDOWS:
    info("skipped: Windows (trace_export_stream's cancel ends the child with TerminateProcess)")
else:
    import fcntl
    import struct
    import termios

    def pipe_bytes(pipe):
        return struct.unpack("i", fcntl.ioctl(pipe.fileno(), termios.FIONREAD, b"\0\0\0\0"))[0]

    blocked = subprocess.Popen([EXE, trace_path, *CLI_ARGS], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                               env=cli_env())
    kill_at_exit(blocked.pid)
    # Blocked: the pipe holds all it can (its size, on Linux), and the export alive writes no more for a second.
    capacity = fcntl.fcntl(blocked.stdout.fileno(), getattr(fcntl, "F_GETPIPE_SZ", 1032)) if IS_LINUX else None
    held, held_since, deadline = -1, time.monotonic(), time.monotonic() + 60
    while blocked.poll() is None and time.monotonic() < deadline:
        now = pipe_bytes(blocked.stdout)
        if now != held:
            held, held_since = now, time.monotonic()
        elif held > 0 and time.monotonic() - held_since >= 1:
            break
        time.sleep(0.05)
    check(blocked.poll() is None and held > 0 and time.monotonic() - held_since >= 1 and held == (capacity or held),
          f"the export waits on its full stdout pipe, unread ({held} bytes in the pipe"
          f"{f' of {capacity}' if capacity else ''}; exit {blocked.returncode})")
    if IS_LINUX:
        caught = 0
        with open(f"/proc/{blocked.pid}/status") as f:
            for line in f:
                if line.startswith("SigCgt:"):
                    caught = int(line.split()[1], 16)
        check(caught & (1 << (signal.SIGSEGV - 1)) and not caught & (1 << (signal.SIGTERM - 1)),
              f"the CLI handles SIGSEGV, not SIGTERM (SigCgt {caught:016x})")
    blocked.send_signal(signal.SIGTERM)
    try:
        code = blocked.wait(10)
    except subprocess.TimeoutExpired:
        code = None
        blocked.kill()
    check(code == -signal.SIGTERM, f"SIGTERM ended the blocked export at once ({code})")
    blocked.stdout.close()

report()
