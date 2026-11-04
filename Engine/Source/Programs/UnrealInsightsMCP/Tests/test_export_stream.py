"""trace_export_stream writes the CLI's output unchanged and about as fast as the CLI: the file holds the bytes the CLI
writes for the same arguments, the result counts its bytes and records, and the pipe the server drains does not
throttle the export child (a sleep after every drain once made an 879 MB export over 10 times as slow as the CLI on
Windows and 4 times on Linux). Needs UIMCP_TEST_TRACE: a trace with CPU scopes (on the Lyra test trace the export of
the timers named *Tick* is 110 MB). Any platform."""
import filecmp
import os
import subprocess
import time

from common import (EXE, SMALL_TRACE, Proxy, check, delete_at_exit, env_for, fresh_state, have_trace, info, need, report,
                    require_exe, section, skip)

require_exe()
if not have_trace(SMALL_TRACE):
    skip("set UIMCP_TEST_TRACE to a small trace file")

# The CLI's arguments, and the same export through the tool.
CLI_ARGS = ["-logger=CpuProfiler", "-timers=Tick"]
TOOL_ARGS = {"logger": "CpuProfiler", "timer_filter": "Tick"}

state = fresh_state("export_stream")
os.makedirs(state, 0o700, exist_ok=True)
cli_path = os.path.join(state, "cli.jsonl")
tool_path = os.path.join(state, "tool.jsonl")
delete_at_exit(cli_path)
delete_at_exit(tool_path)

section("the export is the CLI's output, with its byte and record counts")
t0 = time.monotonic()
with open(cli_path, "wb") as out:
    cli = subprocess.run([EXE, SMALL_TRACE, *CLI_ARGS], stdout=out, stderr=subprocess.DEVNULL, timeout=600)
cli_seconds = time.monotonic() - t0
cli_bytes = os.path.getsize(cli_path)
need(cli.returncode == 0 and cli_bytes > 0, f"the CLI export ran (exit {cli.returncode}, {cli_bytes} bytes)")

p = Proxy(env_for(state, "export-stream"), mode_args=())
opened = p.tool_result(1, "trace_open", {"file_path": SMALL_TRACE}, timeout=300)
need(isinstance(opened, dict) and opened.get("status") == "ok", f"the trace opened ({str(opened)[:120]})")
t0 = time.monotonic()
result = p.tool_result(2, "call_tool", {"toolset_name": "trace-export", "tool_name": "trace_export_stream",
                                        "arguments": {**TOOL_ARGS, "output_path": tool_path}}, timeout=900)
tool_seconds = time.monotonic() - t0
need(isinstance(result, dict) and result.get("status") == "ok", f"trace_export_stream succeeded ({str(result)[:160]})")
tool_bytes = os.path.getsize(tool_path) if os.path.exists(tool_path) else -1
with open(tool_path, "rb") as f:
    lines = sum(chunk.count(b"\n") for chunk in iter(lambda: f.read(1 << 24), b""))
check(tool_bytes == cli_bytes and filecmp.cmp(cli_path, tool_path, shallow=False),
      f"the file holds exactly the CLI's output ({tool_bytes} and {cli_bytes} bytes)")
check(result.get("bytes_written") == tool_bytes and result.get("record_count") == lines,
      f"bytes_written and record_count are the file's ({result.get('bytes_written')} bytes, {result.get('record_count')} records; "
      f"the file has {tool_bytes} bytes in {lines} lines)")

section("the export runs about as fast as the CLI")
# The tool's child does the CLI's work and writes into a pipe instead of a file; a throttled drain shows on any export
# large enough to fill the pipe many times over.
if cli_bytes >= 10_000_000:
    check(tool_seconds <= 2 * cli_seconds + 3,
          f"the tool took at most twice the CLI's time, plus 3 s ({tool_seconds:.1f} s; the CLI {cli_seconds:.1f} s, "
          f"{cli_bytes / 1e6:.0f} MB)")
else:
    info(f"skipped: the speed check; the export is only {cli_bytes / 1e6:.1f} MB")
p.close()

report()
