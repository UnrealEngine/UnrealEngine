"""The trace-verse tools: the registry (list_toolsets, describe_toolset, and trace_open's include_verse) and the answers
without a trace; then, on a real server capture, what holds for any capture, so expected values come from the same run,
not from one workload. trace_open counts the Verse samples, also without include_verse; trace_verse_summary's rows come
by time and add up (sample counts, exclusive within inclusive, the maximum within the total, the average times the
count); trace_verse_timeline counts the same samples; the call tree of the function with the most time matches its
summary row, and its callers and callees carry file and definition_line; of a name with several rows, the call tree
shows the one with the most time and lists the others by time, and file and definition_line pick each row;
trace_verse_lines comes by time, counts every bytecode sample and names summary rows; the call tree's errors on the
capture. Exact values are checked on the synthetic Verse traces of test_synthetic_traces.py. The capture sections need
UIMCP_TEST_VERSE_TRACE, a server trace captured with the verse channel. Any platform."""
import collections
import itertools

from common import (VERSE_TRACE, Proxy, check, env_for, fresh_state, have_trace, info, need, report, require_exe,
                    section, tool_json)

require_exe()

# session_id is added by the registry to every tool that works on a trace.
VERSE_PARAMETERS = {
    "trace_verse_summary": {"start_time": "number", "end_time": "number", "top_n": "integer", "sort_by": "string",
                            "filter": "string", "session_id": "string"},
    "trace_verse_calltree": {"function_name": "string", "file": "string", "definition_line": "integer",
                             "start_time": "number", "end_time": "number", "top_n": "integer", "session_id": "string"},
    "trace_verse_timeline": {"start_time": "number", "end_time": "number", "bin_seconds": "number",
                             "session_id": "string"},
    "trace_verse_lines": {"start_time": "number", "end_time": "number", "top_n": "integer", "function_name": "string",
                          "session_id": "string"},
}
# The arguments each tool requires, with a value to call it with; the others require none.
VERSE_REQUIRED = {"trace_verse_calltree": {"function_name": "OnBegin"}}
SORT_BY = {"total_inclusive", "total_exclusive", "max_inclusive", "count"}
ALL_ROWS = 1_000_000
# Every time in the answers is rounded to 0.001 ms. Two times summed from the same spans in another order can round one
# step apart, and two rounded times can differ by a hair more than a step as floats.
STEP_MS = 0.001
FLOAT_SLACK_MS = 1e-9
# Each call tree builds a butterfly over the whole Verse timeline (about 4 s at 8 million samples), so each shared-name
# check calls it this many times at most.
SHARED_NAME_CALLS = 5


def verse(tool, arguments):
    """A trace-verse tool through call_tool: (its JSON result or {"error": ...}, isError)."""
    msg = p.tool(next(rids), "call_tool", {"toolset_name": "trace-verse", "tool_name": tool, "arguments": arguments},
                 timeout=600)
    result = msg.get("result") if isinstance(msg, dict) else None
    return tool_json(msg), isinstance(result, dict) and bool(result.get("isError"))


def identity(row, name_key="name"):
    """(name, file, definition line) of a summary row, call-tree answer or entry, or line row."""
    return (row.get(name_key), row.get("file"), row.get("definition_line")) if isinstance(row, dict) else None


def within_a_step(a, b):
    """Two times the tools compute from the same spans: equal, or one rounding step apart."""
    return isinstance(a, (int, float)) and isinstance(b, (int, float)) and abs(a - b) <= STEP_MS + FLOAT_SLACK_MS


def calltree_arguments(row):
    return {"function_name": row["name"], "file": row["file"], "definition_line": row["definition_line"]}


section("registry: list_toolsets lists trace-verse, which needs include_verse; describe_toolset trace-verse has the four "
        "tools with their parameters, types and required parameters, and trace_verse_summary's four sort_by values; "
        "trace_open has the boolean include_verse")
state = fresh_state("verse_tools_registry")
rids = itertools.count(1)
p = Proxy(env_for(state, "verse-tools-registry"), mode_args=())
listed = p.tool(next(rids), "list_toolsets", {}) or {}
listed_result = listed.get("result")
catalog = ((listed_result if isinstance(listed_result, dict) else {}).get("content") or [{}])[0].get("text", "")
need(catalog, f"the server starts and list_toolsets answers ({str(listed)[:100]})")
verse_line = next((line for line in catalog.splitlines() if line.startswith("- trace-verse:")), "")
check("include_verse=true" in verse_line,
      f"list_toolsets lists trace-verse, which names include_verse=true ({verse_line[:160]})")
described = p.tool_result(next(rids), "describe_toolset", {"toolset_name": "trace-verse"})
described = described if isinstance(described, dict) else {}
check(set(described) == set(VERSE_PARAMETERS), f"describe_toolset trace-verse: the four tools ({sorted(described)})")
schemas = {tool: described.get(tool, {}).get("inputSchema", {}) for tool in VERSE_PARAMETERS}
for tool, parameters in VERSE_PARAMETERS.items():
    types = {name: value.get("type") for name, value in schemas[tool].get("properties", {}).items()}
    # A schema leaves out an empty required list.
    required = schemas[tool].get("required") or []
    check(types == parameters and required == list(VERSE_REQUIRED.get(tool, {})),
          f"{tool}: its parameters and their types ({types}), requiring {required}")
sort_by = schemas["trace_verse_summary"].get("properties", {}).get("sort_by", {})
check(set(sort_by.get("enum") or []) == SORT_BY,
      f"trace_verse_summary's sort_by takes {sorted(SORT_BY)} ({sort_by.get('enum')})")
tools = ((p.rpc(next(rids), "tools/list", {}) or {}).get("result") or {}).get("tools", [])
open_schema = next((tool.get("inputSchema", {}) for tool in tools if tool.get("name") == "trace_open"), {})
include_verse = open_schema.get("properties", {}).get("include_verse")
check(isinstance(include_verse, dict) and include_verse.get("type") == "boolean",
      f"tools/list: trace_open has include_verse, a boolean ({include_verse})")

section("no trace: before any trace_open, the trace-verse tools say that no trace is loaded")
for tool in sorted(VERSE_PARAMETERS):
    answer, is_error = verse(tool, VERSE_REQUIRED.get(tool, {}))
    check(is_error and "No trace loaded" in str(answer.get("error")),
          f"{tool}: no trace loaded ({str(answer)[:120]}, isError {is_error})")
p.close()

if not have_trace(VERSE_TRACE):
    info("skipped: the capture sections; set UIMCP_TEST_VERSE_TRACE to a server trace captured with the verse channel")
    report()

state = fresh_state("verse_tools")
p = Proxy(env_for(state, "verse-tools"), mode_args=())

section("trace_open: without include_verse, the answer counts the Verse samples and the trace-verse tools ask for "
        "include_verse; with it, has_verse_data and the same count")
opened = p.tool_result(next(rids), "trace_open", {"file_path": VERSE_TRACE}, timeout=900)
present = opened.get("verse_samples_present") if isinstance(opened, dict) else None
need(isinstance(present, int) and present > 0 and "include_verse=true" in str(opened.get("verse_hint")),
     f"trace_open: verse_samples_present and a verse_hint; the trace must have Verse samples ({str(opened)[:300]})")
answer, is_error = verse("trace_verse_summary", {})
check(is_error and "opened without Verse analysis" in str(answer.get("error")),
      f"trace_verse_summary: the error to open the trace with include_verse ({str(answer)[:200]}, isError {is_error})")
# Frees the analysis without Verse data before the second analysis of the same trace.
p.tool_result(next(rids), "call_tool", {"toolset_name": "trace-session", "tool_name": "trace_close", "arguments": {}})
opened = p.tool_result(next(rids), "trace_open", {"file_path": VERSE_TRACE, "include_verse": True}, timeout=900)
need(isinstance(opened, dict) and opened.get("has_verse_data") is True,
     f"trace_open with include_verse: has_verse_data true ({str(opened)[:300]})")
sample_count = opened.get("verse_sample_count")
check(sample_count == present, f"verse_sample_count {sample_count}, the verse_samples_present of the first open ({present})")

section("trace_verse_summary: rows by time; the sample counts add up, and every row's times and counts are consistent")
summary, _ = verse("trace_verse_summary", {"top_n": ALL_ROWS})
functions = summary.get("functions")
need(isinstance(functions, list) and functions, f"trace_verse_summary lists functions ({str(summary)[:300]})")
check(summary.get("sample_count") == sample_count
      and summary.get("sample_count") == summary.get("bytecode_samples", 0) + summary.get("native_samples", 0),
      f"sample_count {summary.get('sample_count')}: trace_open's, and bytecode {summary.get('bytecode_samples')} plus "
      f"native {summary.get('native_samples')}")
check(summary.get("function_count") == summary.get("returned") == len(functions),
      f"function_count {summary.get('function_count')} and returned {summary.get('returned')}: every row "
      f"({len(functions)})")
totals = [row["total_inclusive_ms"] for row in functions]
check(all(a >= b for a, b in zip(totals, totals[1:])), f"rows by inclusive time, most first ({totals[:10]}...)")
bad = [row for row in functions
       if not (isinstance(row.get("file"), str) and isinstance(row.get("definition_line"), int)
               and row["definition_line"] >= 0 and isinstance(row.get("count"), int) and row["count"] >= 1)]
check(not bad, f"each row: a file string, a definition line >= 0, a count >= 1 ({len(bad)} do not: {str(bad[:3])[:300]})")
slack = STEP_MS + FLOAT_SLACK_MS
bad = [row for row in functions
       if not (0 <= row["total_exclusive_ms"] <= row["total_inclusive_ms"] + slack
               and row["max_inclusive_ms"] <= row["total_inclusive_ms"] + slack)]
check(not bad, f"each row: 0 <= exclusive <= inclusive, max <= total ({len(bad)} do not: {str(bad[:3])[:300]})")
# The average is rounded too: times the count, it is off by half a step per call.
bad = [row for row in functions
       if not (abs(row["avg_inclusive_ms"] * row["count"] - row["total_inclusive_ms"])
               <= STEP_MS / 2 * (row["count"] + 1) + FLOAT_SLACK_MS)]
check(not bad, f"each row: average * count = total within its rounding ({len(bad)} do not: {str(bad[:3])[:300]})")
row_bytecode = sum(row["bytecode_samples"] for row in functions)
row_native = sum(row["native_samples"] for row in functions)
check(row_bytecode <= summary.get("bytecode_samples", 0) and row_native <= summary.get("native_samples", 0),
      f"the rows' own samples, bytecode {row_bytecode} and native {row_native}, within the trace's "
      f"{summary.get('bytecode_samples')} and {summary.get('native_samples')}")

section("trace_verse_timeline: the windows count the summary's samples")
timeline, _ = verse("trace_verse_timeline", {})
bins = timeline.get("bins")
check(isinstance(bins, list) and bins and timeline.get("sample_count") == summary.get("sample_count")
      and sum(b.get("samples", 0) for b in bins) == timeline.get("sample_count")
      and all(b.get("samples") == b.get("bytecode", 0) + b.get("native", 0) for b in bins),
      f"sample_count {timeline.get('sample_count')}, the summary's, in {len(bins) if isinstance(bins, list) else 0} "
      f"windows of bytecode plus native samples ({str(timeline)[:300]})")

section("trace_verse_calltree: the function with the most time matches its summary row; its callers and callees carry "
        "file and definition_line")
top = functions[0]
tree, _ = verse("trace_verse_calltree", calltree_arguments(top))
check(identity(tree, "function") == identity(top) and within_a_step(tree.get("inclusive_ms"), top["total_inclusive_ms"])
      and within_a_step(tree.get("exclusive_ms"), top["total_exclusive_ms"])
      and (tree.get("bytecode_samples"), tree.get("native_samples")) == (top["bytecode_samples"], top["native_samples"]),
      f"{identity(top)}: the summary row's inclusive {top['total_inclusive_ms']} and exclusive "
      f"{top['total_exclusive_ms']} ms, bytecode {top['bytecode_samples']} and native {top['native_samples']} samples "
      f"({str(tree)[:400]})")
# The function with the most time is shown with or without file and line; only its candidates show them narrowing. A
# row with line 0 (a native, a compiler-generated procedure) has "" and 0, which narrow nothing.
candidates = tree.get("candidates") if isinstance(tree.get("candidates"), list) else []
check(top["definition_line"] == 0 or (candidates and all(identity(c) == identity(top) for c in candidates)),
      f"{identity(top)}: file and definition_line leave only candidates with its name, file and line "
      f"({str([identity(c) for c in candidates])[:300]})")
entries = (tree.get("callers") or []) + (tree.get("callees") or [])
if entries:
    check(all(isinstance(e.get("file"), str) and isinstance(e.get("definition_line"), int) for e in entries),
          f"its {len(entries)} callers and callees have a file and a definition_line ({str(entries[:3])[:300]})")
else:
    info("skipped: the file and line of callers and callees: the function with the most time has none")

section("trace_verse_calltree: of a name with more than one row, the name alone shows the row with the most time and "
        "lists the others by time; file and definition_line pick each row")
# Rows come by time, so each name's rows do too, and the names come by their row with the most time.
by_name = collections.defaultdict(list)
for row in functions:
    by_name[row["name"]].append(row)
# file and definition_line pick one row only when no other row has the same name, file and line: two paths outside the
# package can end in the same file name, and an older runtime gives every function "" and 0. Names with such rows are
# left out of the checks by name, and those rows out of the checks by file and line; so is any row with line 0 (natives,
# compiler-generated procedures), since "" and 0 narrow nothing.
identity_counts = collections.Counter(identity(row) for row in functions)
shared = {name: rows for name, rows in by_name.items()
          if len(rows) > 1 and all(identity_counts[identity(row)] == 1 for row in rows)}
if not shared:
    info("skipped: the checks by name: no name has more than one row, each with a name, file and line of its own (a "
         "runtime before file and line, or no closures or same-named methods)")
checked_by_name, refused = 0, []
for name, rows in shared.items():
    if checked_by_name == SHARED_NAME_CALLS:
        break
    tree, is_error = verse("trace_verse_calltree", {"function_name": name, "top_n": len(rows)})
    error = str(tree.get("error")) if is_error else ""
    if " a call tree compares." in error:
        # The name has more functions, counting those declared without samples, than the call tree compares; the
        # server refuses it before building a call tree, so it doesn't count against SHARED_NAME_CALLS.
        refused.append(name)
        continue
    checked_by_name += 1
    candidates = tree.get("candidates") if isinstance(tree.get("candidates"), list) else []
    got = [(identity(c), c.get("inclusive_ms", -1)) for c in candidates]
    expected = [(identity(row), row["total_inclusive_ms"]) for row in rows]
    times = [time for _, time in got]
    # Rows with the same time can come in either order, so each candidate is matched to its row by identity.
    candidate_times = dict(got)
    check(candidates and identity(tree, "function") == identity(candidates[0])
          and tree.get("candidate_count", 0) >= len(rows) and all(a >= b for a, b in zip(times, times[1:]))
          and set(candidate_times) == {identity(row) for row in rows}
          and all(within_a_step(candidate_times[identity(row)], row["total_inclusive_ms"]) for row in rows),
          f"{name}: its row with the most time shown, its {len(rows)} rows as the candidates, by time "
          f"(shown {identity(tree, 'function')}, candidate_count {tree.get('candidate_count')}, candidates "
          f"{str(got)[:300]}, rows {str(expected)[:300]}{', ' + error[:200] if error else ''})")
if refused:
    info(f"skipped: by name, {len(refused)} names with more functions than a call tree compares ("
         f"{', '.join(refused[:10])})")
# The function with the most time was checked by file and line above.
eligible = [row for row in functions[1:]
            if len(by_name[row["name"]]) > 1 and row["definition_line"] > 0 and identity_counts[identity(row)] == 1]
if not eligible:
    info("skipped: the checks by file and line: no row of a shared name, other than the one with the most time, has a "
         "line and a name, file and line of its own")
for row in eligible[:SHARED_NAME_CALLS]:
    tree, _ = verse("trace_verse_calltree", calltree_arguments(row))
    # A function declared without samples can have the same name, file and line: every candidate has the row's.
    candidates = tree.get("candidates")
    check(identity(tree, "function") == identity(row) and isinstance(candidates, list) and candidates
          and all(identity(c) == identity(row) for c in candidates)
          and within_a_step(tree.get("inclusive_ms"), row["total_inclusive_ms"]),
          f"{identity(row)}: picked by file and line, with its row's {row['total_inclusive_ms']} ms ({str(tree)[:300]})")
info(f"{sum(len(rows) > 1 for rows in by_name.values())} names with more than one row, {len(shared)} checkable, "
     f"{checked_by_name} checked by name; {min(len(eligible), SHARED_NAME_CALLS)} of {len(eligible)} rows checked by "
     f"file and line")

section("trace_verse_lines: lines by time; every bytecode sample has a line, every line belongs to a summary row, and "
        "the lines' native samples and time are within the trace's")
lines_answer, _ = verse("trace_verse_lines", {"top_n": ALL_ROWS})
line_rows = lines_answer.get("lines") if isinstance(lines_answer.get("lines"), list) else []
known = {identity(row) for row in functions}
check(line_rows and lines_answer.get("line_count") == len(line_rows)
      and all(identity(row, "function") in known for row in line_rows),
      f"{len(line_rows)} lines, each of a summary row "
      f"({str({k: v for k, v in lines_answer.items() if k != 'lines'})[:300]})")
line_times = [row.get("time_ms", -1) for row in line_rows]
check(all(a >= b for a, b in zip(line_times, line_times[1:])), f"lines by time, most first ({line_times[:10]}...)")
# Both tools count the bytecode samples under a function; only native samples with the line of their call have one.
check(lines_answer.get("bytecode_samples") == row_bytecode
      and lines_answer.get("native_samples", 0) <= summary.get("native_samples", 0),
      f"bytecode samples {lines_answer.get('bytecode_samples')}, the rows' {row_bytecode}; native "
      f"{lines_answer.get('native_samples')} within the summary's {summary.get('native_samples')}")
total_exclusive = sum(row["total_exclusive_ms"] for row in functions)
line_total = sum(line_times)
# One rounded time per line and per function.
check(line_total <= total_exclusive + STEP_MS / 2 * (len(line_rows) + len(functions)) + FLOAT_SLACK_MS,
      f"the lines' time, {line_total:.3f} ms, within the functions' own time, {total_exclusive:.3f} ms")

section("trace_verse_calltree: the errors for a name and a file that match nothing, on a capture")
# Their exact wording is checked on the synthetic trace.
tree, is_error = verse("trace_verse_calltree", {"function_name": "UIMCPTestNoSuchVerseFunction"})
error = str(tree.get("error"))
check(is_error and "No Verse function matches" in error and "'UIMCPTestNoSuchVerseFunction'" in error,
      f"an unknown name ({str(tree)[:200]}, isError {is_error})")
tree, is_error = verse("trace_verse_calltree", {"function_name": top["name"], "file": "uimcp-no-such-file.verse"})
error = str(tree.get("error"))
check(is_error and f"'{top['name']}'" in error and "none with file 'uimcp-no-such-file.verse'" in error,
      f"a file that matches nothing ({str(tree)[:200]}, isError {is_error})")
p.close()

report()
