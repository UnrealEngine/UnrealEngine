"""MCP progress notifications: a tools/call whose params carry _meta.progressToken gets notifications/progress with that
token while it runs, at most one a second and none in its first second, its progress growing with each, and none after
its response: trace_open reports the bytes read of the trace file, its analysis passes making one total; the memory
queries the allocations scanned and trace_export_stream the bytes written, through call_tool. A call without a token,
or with a token that is neither a string nor a number, gets none, and a cancelled call no more. Through the proxy, and
trace_open once with the server started with no arguments. Needs UIMCP_TEST_MEMORY_TRACE (calls that run long enough
to report)."""
import os
import queue
import re
import time

from common import (MEMORY_TRACE, INIT, Proxy, check, delete_file, env_for, fresh_state, have_trace, info, need, report,
                    require_exe, same_id, section, skip, stop_daemons, tool_json)

require_exe()
if not have_trace(MEMORY_TRACE):
    skip("set UIMCP_TEST_MEMORY_TRACE to a trace with memory events (about 1 GB)")
STATE = fresh_state("progress")
# The export goes here. Private, as the server requires.
os.makedirs(STATE, 0o700, exist_ok=True)
EXPORT_PATH = os.path.join(STATE, "progress_export.jsonl")
ENV = env_for(STATE, "progress-test", grace=5)
TRACE_BYTES = os.path.getsize(MEMORY_TRACE)
# The server's interval (FMcpProgress::IntervalSeconds): a call's first notification comes no sooner, and two no closer.
INTERVAL = 1.0
NO_TOKEN = object()


def call(proxy, rid, name, args, token=NO_TOKEN, timeout=1800):
    """Calls the tool with the progress token; returns (seconds until the response, response, notes), notes holding
    (seconds after the call was sent, params) of the progress notifications that came before the response."""
    params = {"name": name, "arguments": args}
    if token is not NO_TOKEN:
        params["_meta"] = {"progressToken": token}
    sent = proxy.request(rid, "tools/call", params)
    notes = []
    deadline = sent + timeout
    while time.monotonic() < deadline:
        try:
            received, msg = proxy.out.get(timeout=max(0.01, deadline - time.monotonic()))
        except queue.Empty:
            break
        if same_id(msg.get("id"), rid):
            return received - sent, msg, notes
        if msg.get("method") == "notifications/progress":
            notes.append((received - sent, msg.get("params") or {}))
        else:
            proxy.others.append(msg)
    return None, None, notes


def later_notes(proxy, seconds):
    """The progress notifications that arrive within the next seconds."""
    return [m.get("params") or {} for m in proxy.collect(seconds) if m.get("method") == "notifications/progress"]


def check_notes(label, notes, token, seconds, min_count=1):
    """The checks every call's notifications pass: at least min_count of them; the call's token, of the same JSON type;
    growing progress; the interval. False when there were too few to check the rest."""
    check(len(notes) >= min_count, f"{label}: {min_count} notifications or more ({len(notes)} in {seconds:.1f} s)")
    if not notes:
        return False
    check(all(same_id(n.get("progressToken"), token) for _, n in notes),
          f"{label}: every notification carries the call's token {token!r}, of the same type "
          f"(got {sorted({repr(n.get('progressToken')) for _, n in notes})})")
    values = [n.get("progress") for _, n in notes]
    check(all(isinstance(v, (int, float)) and not isinstance(v, bool) for v in values)
          and all(b > a for a, b in zip(values, values[1:])),
          f"{label}: the progress grows with every notification ({values[:3]} ... {values[-2:]})")
    gaps = [b[0] - a[0] for a, b in zip(notes, notes[1:])]
    # Lines the server writes a second apart can arrive closer together through the pipes and the proxy.
    check(notes[0][0] >= INTERVAL - 0.1 and (not gaps or min(gaps) >= INTERVAL / 2),
          f"{label}: the first notification after {INTERVAL:.0f} s or more, and none closer to the one before than about that "
          f"(first after {notes[0][0]:.2f} s, " + (f"closest {min(gaps):.2f} s apart)" if gaps else "the only one)"))
    check(len(notes) <= seconds / INTERVAL + 1, f"{label}: at most one notification a second ({len(notes)} in {seconds:.1f} s)")
    return True


def too_short(label, seconds, notes, least):
    """True, after saying so, when the call got no notification and ended within least seconds: too soon to report."""
    if notes or seconds >= least:
        return False
    info(f"skipped: {label} ended in {seconds:.1f} s with no notification, too soon to report; set "
         f"UIMCP_TEST_MEMORY_TRACE to a larger trace")
    return True


# A load's analysis reads the file all along but for the end of each pass, so one that runs this long reports.
LOAD_SECONDS = 3 * INTERVAL
# Byte counts, as FormatProgressBytes writes them: "4 KB", "412 MB", "1.0 GB".
BYTES = r"\d+(\.\d)? [KMG]B"


p = Proxy(ENV)
need(p.rpc(1, "initialize", INIT, timeout=30), "the proxy answered initialize")

section("A. trace_open reports the bytes read, both analysis passes making one total; none after its response")
seconds, msg, notes = call(p, 2, "trace_open", {"file_path": MEMORY_TRACE, "include_memory": True}, token="open-a")
opened = tool_json(msg)
need(opened.get("status") == "ok", f"the trace opened with its memory events ({str(opened)[:160]})")
info(f"trace_open with include_memory: {seconds:.1f} s, {len(notes)} notifications"
     + (f", the last {seconds - notes[-1][0]:.1f} s before the response" if notes else ""))
if (not too_short("trace_open", seconds, notes, LOAD_SECONDS)
        and check_notes("trace_open", notes, "open-a", seconds, min_count=max(1, int(seconds / LOAD_SECONDS)))):
    check(all(n.get("total") == 2 * TRACE_BYTES and 0 < n.get("progress", 0) <= n["total"] for _, n in notes),
          f"each has the total of both passes, twice the file's {TRACE_BYTES} bytes, and progress up to it "
          f"(totals {sorted({n.get('total') for _, n in notes})})")
    PASS_MESSAGE = re.compile(rf"^Analysis pass ([12]) of 2: {BYTES} of {BYTES} read$")
    passes = [PASS_MESSAGE.match(n.get("message", "")) for _, n in notes]
    check(all(passes), f"each says which pass read how much of the file ({[n.get('message') for _, n in notes][:2]})")
    two_pass_numbers = [int(m.group(1)) for m in passes if m]
    # Either pass can end within the interval, pass 1 even within the call's first second, so neither is required: a pass 2
    # that sent none fails the count above when it is most of the load, as with a memory trace. Section F checks a pass 1.
    check(two_pass_numbers == sorted(two_pass_numbers), f"none of pass 1 after pass 2 (passes {sorted(set(two_pass_numbers))})")
late = later_notes(p, 3)
check(not late, f"no notification after the response ({late[:2]})")
memory_session = opened.get("session_id") or ""

section("B. a memory query reports the allocations scanned, through call_tool, with a number token")
seconds, msg, notes = call(p, 3, "call_tool", {"toolset_name": "trace-memory", "tool_name": "trace_memory_timeline", "arguments": {
    "tag_filter": "", "include_heaps": True, "include_allocs": True}}, token=7)
need(isinstance(tool_json(msg).get("total_samples"), int), f"the memory timeline answered ({str(tool_json(msg))[:160]})")
info(f"trace_memory_timeline: {seconds:.1f} s, {len(notes)} notifications")
if not too_short("the query", seconds, notes, INTERVAL + 0.5) and check_notes("trace_memory_timeline", notes, 7, seconds):
    check(all("total" not in n and re.match(r"^Memory query: [\d.]+( million)? allocations scanned$", n.get("message", ""))
              for _, n in notes),
          f"each says how many allocations the query scanned, with no total ({[n.get('message') for _, n in notes][:2]})")
late = later_notes(p, 2)
check(not late, f"no notification after the response ({late[:2]})")

section("C. trace_export_stream reports the bytes written, through call_tool")
seconds, msg, notes = call(p, 4, "call_tool", {"toolset_name": "trace-export", "tool_name": "trace_export_stream", "arguments": {
    "logger": "CpuProfiler", "output_path": EXPORT_PATH}}, token="export-c")
exported = tool_json(msg)
need(exported.get("status") == "ok", f"the export succeeded ({str(exported)[:160]})")
delete_file(EXPORT_PATH)
info(f"trace_export_stream: {seconds:.1f} s, {exported.get('bytes_written')} bytes, {len(notes)} notifications")
if not notes and not exported.get("bytes_written"):
    info("skipped: the export wrote nothing, so it had nothing to report; set UIMCP_TEST_MEMORY_TRACE to a trace with "
         "CPU scopes")
elif not too_short("the export", seconds, notes, INTERVAL + 0.5) and check_notes("trace_export_stream", notes, "export-c", seconds):
    check(all("total" not in n and 0 < n.get("progress", 0) <= exported.get("bytes_written", 0)
              and re.match(rf"^Export: {BYTES} written, \d+ records?$", n.get("message", "")) for _, n in notes),
          f"each says how much the export wrote, as bytes up to the result's bytes_written, with no total "
          f"({[n.get('message') for _, n in notes][:2]})")
late = later_notes(p, 2)
check(not late, f"no notification after the response ({late[:2]})")
p.tool(5, "call_tool", {"toolset_name": "trace-session", "tool_name": "trace_close", "arguments": {"session_id": memory_session}}, timeout=60)

section("D. a call without a token, or with one that is neither a string nor a number, gets no notification")
seconds, msg, notes = call(p, 6, "trace_open", {"file_path": MEMORY_TRACE})
plain = tool_json(msg)
need(plain.get("status") == "ok", f"the trace opened ({str(plain)[:160]})")
plain_open_seconds = seconds
check(not notes and not later_notes(p, 1), f"trace_open without a token: none, in {seconds:.1f} s ({notes[:1]})")
seconds, msg, notes = call(p, 7, "trace_open", {"file_path": MEMORY_TRACE}, token={"not": "a token"})
object_token = tool_json(msg)
check(object_token.get("status") == "ok" and not notes and not later_notes(p, 1),
      f"trace_open with an object as its token: opened, and none, in {seconds:.1f} s ({str(object_token)[:80]}, {notes[:1]})")
for rid, opened_session in ((8, plain), (9, object_token)):
    p.tool(rid, "call_tool", {"toolset_name": "trace-session", "tool_name": "trace_close",
                              "arguments": {"session_id": opened_session.get("session_id") or ""}}, timeout=60)

section("E. a cancelled call sends no more notifications")
first = None
if plain_open_seconds < LOAD_SECONDS:
    info(f"skipped: a load takes {plain_open_seconds:.1f} s, too short to report before its cancel; set "
         f"UIMCP_TEST_MEMORY_TRACE to a larger trace")
else:
    sent = p.request(10, "tools/call", {"name": "trace_open", "arguments": {"file_path": MEMORY_TRACE},
                                        "_meta": {"progressToken": "cancel-e"}})
    deadline = sent + plain_open_seconds
    while first is None and time.monotonic() < deadline:
        try:
            received, m = p.out.get(timeout=0.05)
        except queue.Empty:
            continue
        if m.get("method") == "notifications/progress":
            first = received
        else:
            p.others.append(m)
    check(first is not None, f"the load reported its progress, within the {plain_open_seconds:.1f} s a load takes")
if first is not None:
    cancelled = p.cancel(10)
    # The load goes on to its end, unanswered; a notification written before the cancel arrived may still come.
    after = []
    end = cancelled + plain_open_seconds + 2
    while time.monotonic() < end:
        try:
            received, m = p.out.get(timeout=0.05)
        except queue.Empty:
            continue
        after.append((received - cancelled, m))
    late = [(round(t, 2), m.get("params")) for t, m in after if m.get("method") == "notifications/progress" and t > 0.5]
    check(not late, f"none later than 0.5 s after the cancel, for the {plain_open_seconds + 2:.0f} s the load may still run "
                    f"({late[:2]})")
    check(not any(same_id(m.get("id"), 10) for _, m in after), "no response to the cancelled call")
p.close()
stop_daemons(STATE)

section("F. the server started with no arguments reports trace_open's one pass")
s = Proxy(env_for(STATE, "progress-single"), mode_args=())
need(s.rpc(1, "initialize", INIT, timeout=30), "the server answered initialize")
seconds, msg, notes = call(s, 2, "trace_open", {"file_path": MEMORY_TRACE}, token="single-f")
need(tool_json(msg).get("status") == "ok", f"the trace opened ({str(tool_json(msg))[:160]})")
info(f"trace_open: {seconds:.1f} s, {len(notes)} notifications")
if (not too_short("trace_open", seconds, notes, LOAD_SECONDS)
        and check_notes("trace_open (single process)", notes, "single-f", seconds, min_count=max(1, int(seconds / LOAD_SECONDS)))):
    check(all(n.get("total") == TRACE_BYTES and re.match(rf"^Analysis pass 1 of 1: {BYTES} of {BYTES} read$", n.get("message", ""))
              for _, n in notes),
          f"each has the file's size as the total, for its one pass ({[n.get('message') for _, n in notes][:1]}, "
          f"totals {sorted({n.get('total') for _, n in notes})})")
late = later_notes(s, 2)
check(not late, f"no notification after the response ({late[:2]})")
check(not [e for e in s.err if e.startswith("stdout (")], "stdout carried only JSON objects")
s.close()

report()
