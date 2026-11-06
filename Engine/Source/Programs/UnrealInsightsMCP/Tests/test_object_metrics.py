"""trace_object_metrics (toolset trace-objects): a UObject snapshot's metrics, as the editor's Snapshot Metrics window
shows them. The tool in describe_toolset, its parameters, and the trace-objects and include_objects texts that name the
metrics; snapshot_id and filter checked before anything else (snapshot_id a whole JSON number: a string, a boolean, an
array, a fraction or infinity is -32602; filter a JSON string; also with no trace loaded); the no-trace,
no-object-analysis and no-snapshot errors.
On a snapshot trace: the answer, snapshot and metric keys; the collection status with its metrics_collection_id and
collection_reason; each metric's unit and value type; the five computed Snapshot.* values, once each, against each other
and against trace_object_overview; the order (name prefix, then name, without case); the note; display_info, once per
metric, against the metrics and against BaseUnrealInsightsMetrics.ini; filter, a substring of the name in any case;
snapshot_id, one snapshot or all of them, and an unknown id (also one past the uint32 range, which must not wrap to
snapshot 0) an error that lists the ids; session_id picks the snapshot trace when another trace is current.
Expected values come from the same run, not from one trace. The snapshot sections need UIMCP_TEST_OBJECTS_TRACE, a UEFN
memory snapshot (a trace with a UObject snapshot, ideally taken with its metrics collection); the no-snapshot section
needs UIMCP_TEST_TRACE, a trace with no UObject snapshot. Any platform."""
import copy
import itertools
import json
import os
import re
from pathlib import Path

from common import (EXE, OBJECTS_TRACE, SMALL_TRACE, Proxy, check, env_for, fresh_state, have_trace, info, need,
                    report, require_exe, section, tool_json)

require_exe()

UNITS = ("count", "bytes", "enum", "text", "seconds")
STATUSES = ("found", "none", "not_found")
COMPUTED = {"Snapshot.ObjectCount": "count", "Snapshot.CaptureSeconds": "seconds", "Snapshot.EstimatedSystem": "bytes",
            "Snapshot.EstimatedVideo": "bytes", "Snapshot.EstimatedTotal": "bytes"}
ANSWER_KEYS = {"snapshot_count", "returned", "filter", "has_display_info", "snapshots", "display_info"}
SNAPSHOT_KEYS = {"snapshot_id", "snapshot_time_seconds", "metrics_collection_id", "collection_status", "metrics"}
METRIC_KEYS = {"name", "value", "unit", "enum_name", "computed"}
DISPLAY_INFO_KEYS = {"label", "description", "enum_names"}
OBJECT_TOOLS = {"trace_object_overview", "trace_object_classes", "trace_object_instances", "trace_object_metrics"}
UINT32_MAX = 2**32 - 1
METRICS_INI = Path("Config") / "BaseUnrealInsightsMetrics.ini"


def objects_tool(proxy, rid, tool_name, arguments):
    """A trace-objects tool through call_tool (the tool-search default): (the response, its JSON result or
    {"error": ...}, isError)."""
    msg = proxy.tool(rid, "call_tool", {"toolset_name": "trace-objects", "tool_name": tool_name,
                                        "arguments": arguments}, timeout=120)
    return msg, tool_json(msg), bool(msg and msg.get("result", {}).get("isError"))


def object_metrics(proxy, rid, arguments):
    """trace_object_metrics through call_tool: as objects_tool."""
    return objects_tool(proxy, rid, "trace_object_metrics", arguments)


def object_metrics_text(proxy, rid, arguments_text):
    """object_metrics, with the arguments given as JSON text, for the tokens json.dumps does not write (nan, inf,
    1e9999): the response."""
    text = json.dumps({"jsonrpc": "2.0", "id": rid, "method": "tools/call",
                       "params": {"name": "call_tool", "arguments": {"toolset_name": "trace-objects",
                                                                    "tool_name": "trace_object_metrics",
                                                                    "arguments": "ARGS"}}})
    proxy.proc.stdin.write((text.replace('"ARGS"', arguments_text) + "\n").encode())
    proxy.proc.stdin.flush()
    response = proxy.wait_for(rid, 120)
    return response[1] if response else None


def protocol_error_code(msg):
    """The JSON-RPC error code of a response; None for a result or no response."""
    error = msg.get("error") if isinstance(msg, dict) else None
    return error.get("code") if isinstance(error, dict) else None


def result_text(msg):
    """The text of a tools/call result; "" for no result."""
    try:
        return msg["result"]["content"][0]["text"]
    except (KeyError, IndexError, TypeError):
        return ""


def duplicate_keys(text):
    """The keys that an object of the JSON text has more than once (json.loads keeps only the last one)."""
    found = []

    def pairs_hook(pairs):
        names = [key for key, _ in pairs]
        found.extend(sorted({key for key in names if names.count(key) > 1}))
        return dict(pairs)

    try:
        json.loads(text, object_pairs_hook=pairs_hook)
    except ValueError:
        return ["(not JSON)"]
    return found


def open_trace(proxy, rid, path, include_objects):
    """trace_open path, with include_objects true or not given: its answer; a status that is not ok fails the test."""
    arguments = {"file_path": path, "include_objects": True} if include_objects else {"file_path": path}
    opened = proxy.tool_result(rid, "trace_open", arguments, timeout=300)
    need(isinstance(opened, dict) and opened.get("status") == "ok",
         f"trace_open {os.path.basename(path)} {'with' if include_objects else 'without'} include_objects "
         f"({str(opened)[:100]})")
    return opened


def is_integer(value):
    return isinstance(value, int) and not isinstance(value, bool)


def is_number(value):
    return isinstance(value, (int, float)) and not isinstance(value, bool)


def has_decimals(value, decimals):
    """value has at most decimals decimals, as the server rounds it."""
    scaled = value * 10 ** decimals
    return abs(scaled - round(scaled)) < 1e-6


def sort_key(name):
    """The order of the Snapshot Metrics window's full view: the name prefix (up to the first dot), then the name, each
    without case. Metric names are ASCII, where this is the server's comparison."""
    return name.split(".", 1)[0].lower(), name.lower()


def metric_problems(metric):
    """What is wrong with the keys, unit and value of one metric entry: [] when nothing is."""
    problems = []
    unit, value = metric.get("unit"), metric.get("value")
    if not {"name", "value", "unit"} <= set(metric) <= METRIC_KEYS:
        problems.append(f"keys {sorted(metric)}")
    if not isinstance(metric.get("name"), str) or not metric.get("name"):
        problems.append("no name")
    if unit not in UNITS:
        problems.append(f"unit {unit!r}")
    elif unit == "text" and not isinstance(value, str):
        problems.append(f"text value {value!r}")
    elif unit == "seconds" and not (is_number(value) and has_decimals(value, 3)):
        problems.append(f"seconds value {value!r}, not a number with at most 3 decimals")
    elif unit in ("count", "bytes", "enum") and not is_integer(value):
        problems.append(f"{unit} value {value!r}, not an integer")
    if "enum_name" in metric and (unit != "enum" or not isinstance(metric["enum_name"], str)
                                  or not metric["enum_name"]):
        problems.append(f"enum_name {metric['enum_name']!r} on a {unit} metric")
    if "computed" in metric and metric["computed"] is not True:
        problems.append(f"computed {metric['computed']!r}")
    return problems


def snapshot_problems(snapshot):
    """What is wrong with the keys and fields of one snapshot entry and its metrics: [] when nothing is."""
    problems = []
    status = snapshot.get("collection_status")
    expected = SNAPSHOT_KEYS | ({"collection_reason"} if status == "found" else set())
    if set(snapshot) != expected:
        problems.append(f"keys {sorted(snapshot)} (expected {sorted(expected)})")
    if status not in STATUSES:
        problems.append(f"collection_status {status!r}")
    if not is_integer(snapshot.get("snapshot_id")) or snapshot["snapshot_id"] < 0:
        problems.append(f"snapshot_id {snapshot.get('snapshot_id')!r}")
    time = snapshot.get("snapshot_time_seconds")
    if not (is_number(time) and time >= 0 and has_decimals(time, 2)):
        problems.append(f"snapshot_time_seconds {time!r}, not a number of 0 or more with at most 2 decimals")
    # The runtime numbers collections from 1: a snapshot names collection 0 exactly when it was traced without one.
    collection_id = snapshot.get("metrics_collection_id")
    if not is_integer(collection_id) or collection_id < 0 or (collection_id == 0) != (status == "none"):
        problems.append(f"metrics_collection_id {collection_id!r} with collection_status {status!r}")
    if status == "found" and not isinstance(snapshot.get("collection_reason"), str):
        problems.append(f"collection_reason {snapshot.get('collection_reason')!r}")
    metrics = snapshot.get("metrics")
    if not isinstance(metrics, list):
        return problems + [f"metrics {str(metrics)[:60]}, not a list"]
    for metric in metrics:
        problems += [f"{metric.get('name')}: {problem}" for problem in metric_problems(metric)]
    return problems


def check_note(answer, what):
    """The note: present exactly when a listed snapshot has no collection or the display info is missing, and saying
    which of these it is."""
    statuses = {snapshot.get("collection_status") for snapshot in answer.get("snapshots", [])}
    note = answer.get("note")
    reasons = {"collection_status none": "none" in statuses, "collection_status not_found": "not_found" in statuses,
               "UnrealInsightsMetrics.ini": answer.get("has_display_info") is False}
    if not any(reasons.values()):
        check("note" not in answer, f"{what}: no note, as every collection was found and display info loaded ({note})")
        return
    wrong = [phrase for phrase, expected in reasons.items() if isinstance(note, str) and (phrase in note) != expected]
    check(isinstance(note, str) and not wrong,
          f"{what}: a note naming exactly {[phrase for phrase, expected in reasons.items() if expected]} "
          f"(wrong: {wrong}, note {note!r})")


def expected_display_info(full_display_info, snapshots):
    """The display_info of an answer listing snapshots: the entries of the full answer for the names they list."""
    names = {metric.get("name") for snapshot in snapshots for metric in snapshot.get("metrics", [])}
    return {name: entry for name, entry in full_display_info.items() if name in names}


def engine_dir_of(exe):
    """The Engine folder whose config the executable reads: the nearest parent named Engine with Config/BaseEngine.ini
    (Engine/Restricted/NotForLicensees/Config has one too, which is not the engine's); None outside an engine tree."""
    for parent in Path(exe).resolve().parents:
        if parent.name.lower() == "engine" and (parent / "Config" / "BaseEngine.ini").is_file():
            return parent
    return None


INI_TEXT_FIELD = r'(?<![A-Za-z]){key}=(?:NSLOCTEXT\(\s*"[^"\\]*"\s*,\s*"[^"\\]*"\s*,\s*|INVTEXT\(\s*)?"([^"\\]*)"'


def ini_display_info(path):
    """The display info of a metrics ini, by metric name, as the server reads it: the +Metric= lines of
    [Insights.Metrics], later non-empty fields winning, entries without any field left out. A line this parser does not
    read as the server does (an escape, a string table, an array operator other than +) drops its name from the result,
    so that name is not compared; a line that removes or clears entries gives an empty result, nothing compared."""
    result, unreadable = {}, set()
    in_section = False
    for line in path.read_text(encoding="utf-8-sig").splitlines():
        line = line.strip()
        if line.startswith("["):
            in_section = line == "[Insights.Metrics]"
            continue
        if not in_section or "Metric=" not in line or line.startswith(";"):
            continue
        if line.startswith(("!", "-")):
            return {}
        name_match = re.search(r'\(\s*Name="([^"]*)"', line)
        name = name_match.group(1).strip() if name_match else ""
        if not name:
            continue
        if not line.startswith("+Metric=(") or "\\" in line or "LOCTABLE" in line:
            unreadable.add(name)
            continue
        entry = result.setdefault(name, {})
        for key in ("Label", "Description"):
            match = re.search(INI_TEXT_FIELD.format(key=key), line)
            if match and match.group(1):
                entry[key.lower()] = match.group(1)
        enum_match = re.search(r'EnumNames="([^"]*)"', line)
        if enum_match and enum_match.group(1).strip():
            entry["enum_names"] = [enum_name.strip() for enum_name in enum_match.group(1).strip().split("|")]
    return {name: entry for name, entry in result.items() if entry and name not in unreadable}


section("registry: list_toolsets names the metrics in the trace-objects text; describe_toolset trace-objects has "
        "trace_object_metrics next to the other object tools, with snapshot_id (integer), filter (string) and the "
        "registry's session_id; its description names include_objects=true, display_info and collection_status; the "
        "include_objects text of trace_open names the metrics")
state = fresh_state("object_metrics_registry")
p = Proxy(env_for(state, "object-metrics-registry"), mode_args=())
listed = p.tool(1, "list_toolsets", {}) or {}
catalog = (listed.get("result", {}).get("content") or [{}])[0].get("text", "")
need(catalog, f"the server starts and list_toolsets answers ({str(listed)[:100]})")
objects_line = next((line for line in catalog.splitlines() if line.startswith("- trace-objects:")), "")
check("metrics" in objects_line, f"the trace-objects toolset text names the metrics ({objects_line[:160]})")
described = p.tool_result(2, "describe_toolset", {"toolset_name": "trace-objects"})
described = described if isinstance(described, dict) else {}
check(OBJECT_TOOLS <= set(described),
      f"describe_toolset trace-objects has {sorted(OBJECT_TOOLS)} ({sorted(described)})")
tool = described.get("trace_object_metrics", {})
properties = tool.get("inputSchema", {}).get("properties", {})
check(set(properties) == {"snapshot_id", "filter", "session_id"},
      f"trace_object_metrics parameters: snapshot_id, filter and the registry's session_id ({sorted(properties)})")
check(properties.get("snapshot_id", {}).get("type") == "integer",
      f"snapshot_id is an integer ({properties.get('snapshot_id')})")
check(properties.get("filter", {}).get("type") == "string", f"filter is a string ({properties.get('filter')})")
description = tool.get("description", "")
missing = [phrase for phrase in ("include_objects=true", "display_info", "collection_status")
           if phrase not in description]
check(not missing, f"the trace_object_metrics description names include_objects=true, display_info and "
      f"collection_status (missing: {missing})")
tools = ((p.rpc(3, "tools/list", {}) or {}).get("result") or {}).get("tools", [])
open_schema = next((entry.get("inputSchema", {}) for entry in tools if entry.get("name") == "trace_open"), {})
include_objects = open_schema.get("properties", {}).get("include_objects", {})
check("metrics" in include_objects.get("description", ""),
      f"trace_open: the include_objects text names the metrics ({str(include_objects)[:160]})")

section("no trace: snapshot_id and filter are checked before the trace, so a snapshot_id that is not a whole JSON "
        "number (also infinity) and a filter that is not a string are -32602; whole numbers (also negative, null, 2.0, "
        "2^52 + 1, past the uint32 range), a filter, an empty one and a null one reach the no-trace error")
rids = itertools.count(4)
for arguments, what in (({"snapshot_id": "0"}, "a numeric string"), ({"snapshot_id": True}, "a boolean"),
                        ({"snapshot_id": 0.5}, "a fraction"), ({"snapshot_id": -0.5}, "a negative fraction"),
                        ({"snapshot_id": [0]}, "an array"), ({"snapshot_id": {"id": 0}}, "an object"),
                        ({"filter": True}, "a boolean filter"), ({"filter": 1}, "a numeric filter"),
                        ({"filter": ["GPU."]}, "an array filter"), ({"filter": {"name": "GPU."}}, "an object filter")):
    msg, _, _ = object_metrics(p, next(rids), arguments)
    check(protocol_error_code(msg) == -32602, f"{what} {arguments}: -32602 ({str(msg)[:120]})")
# The engine's reader makes infinity of inf and of 1e9999, past the double range.
for token in ("nan", "inf", "1e9999", "-1e9999"):
    msg = object_metrics_text(p, next(rids), '{"snapshot_id": %s}' % token)
    check(protocol_error_code(msg) == -32602, f"snapshot_id {token}: -32602 ({str(msg)[:120]})")
for arguments in ({}, {"snapshot_id": None}, {"snapshot_id": -1}, {"snapshot_id": 0}, {"snapshot_id": 2.0},
                  {"snapshot_id": 2**52 + 1}, {"snapshot_id": 2**32}, {"snapshot_id": 1e300}, {"filter": "GPU."},
                  {"filter": ""}, {"filter": None}):
    msg, no_trace, is_error = object_metrics(p, next(rids), arguments)
    check(protocol_error_code(msg) is None and is_error and "No trace loaded" in no_trace.get("error", ""),
          f"{arguments}: no trace loaded ({str(no_trace)[:120]}, isError {is_error})")
p.close()

if not have_trace(SMALL_TRACE):
    info("skipped: the trace without a UObject snapshot; set UIMCP_TEST_TRACE to a trace with no UObject snapshot")
else:
    section("no snapshot: a trace opened without include_objects is the include_objects=true error, after the "
            "argument check; opened with it, a trace with no UObject snapshot is the no-snapshot error")
    state = fresh_state("object_metrics_no_snapshot")
    rids = itertools.count(1)
    p = Proxy(env_for(state, "object-metrics-no-snapshot"), mode_args=())
    open_trace(p, next(rids), SMALL_TRACE, False)
    _, not_analyzed, is_error = object_metrics(p, next(rids), {})
    check(is_error and "include_objects=true" in not_analyzed.get("error", ""),
          f"without include_objects: an error that asks for include_objects=true ({str(not_analyzed)[:120]}, "
          f"isError {is_error})")
    msg, _, _ = object_metrics(p, next(rids), {"snapshot_id": "0"})
    check(protocol_error_code(msg) == -32602,
          f"snapshot_id a string: -32602 before the include_objects check ({str(msg)[:120]})")
    msg, _, _ = object_metrics(p, next(rids), {"filter": True})
    check(protocol_error_code(msg) == -32602,
          f"filter a boolean: -32602 before the include_objects check ({str(msg)[:120]})")
    flagged = open_trace(p, next(rids), SMALL_TRACE, True)
    if flagged.get("has_object_data") is True:
        info("skipped: the no-snapshot error, UIMCP_TEST_TRACE has a UObject snapshot; this section needs one without")
    else:
        _, no_snapshot, is_error = object_metrics(p, next(rids), {})
        check(is_error and "no UObject snapshot" in no_snapshot.get("error", ""),
              f"with include_objects, no snapshot: the no-snapshot error ({str(no_snapshot)[:120]}, "
              f"isError {is_error})")
    p.close()

if not have_trace(OBJECTS_TRACE):
    info("skipped: the sections with a snapshot (answer keys, computed values, overview, order, collections, note, "
         "display info, ini, filter, snapshot_id, session_id); set UIMCP_TEST_OBJECTS_TRACE to a UEFN memory snapshot")
else:
    section("snapshots: the answer keys, note only with something to say, no key twice; snapshot_count and returned "
            "the overview's snapshot count; each snapshot's keys, its id once, the collection status with "
            "metrics_collection_id 0 exactly for none and collection_reason exactly for found; each metric's keys, "
            "unit and value type")
    state = fresh_state("object_metrics_snapshot")
    rids = itertools.count(1)
    p = Proxy(env_for(state, "object-metrics-snapshot"), mode_args=())
    opened = open_trace(p, next(rids), OBJECTS_TRACE, True)
    need(opened.get("has_object_data") is True,
         f"UIMCP_TEST_OBJECTS_TRACE has a UObject snapshot (has_object_data {opened.get('has_object_data')})")
    _, overview, is_error = objects_tool(p, next(rids), "trace_object_overview", {})
    need(not is_error and is_integer(overview.get("snapshot_count")),
         f"trace_object_overview answers ({str(overview)[:120]})")
    msg, whole, is_error = object_metrics(p, next(rids), {})
    need(not is_error and isinstance(whole.get("snapshots"), list) and isinstance(whole.get("display_info"), dict),
         f"trace_object_metrics with no argument answers ({str(whole)[:120]})")
    snapshots = whole["snapshots"]
    display_info = whole["display_info"]
    info(f"{len(snapshots)} snapshots, collection status {[s.get('collection_status') for s in snapshots]}, "
         f"has_display_info {whole.get('has_display_info')}, {len(display_info)} display_info entries")
    expected_keys = ANSWER_KEYS | ({"note"} if "note" in whole else set())
    check(set(whole) == expected_keys, f"the answer keys ({sorted(whole)})")
    check(whole.get("filter") == "" and isinstance(whole.get("has_display_info"), bool),
          f"filter \"\", has_display_info a boolean ({whole.get('filter')!r}, {whole.get('has_display_info')!r})")
    check(whole.get("snapshot_count") == overview["snapshot_count"] == whole.get("returned") == len(snapshots),
          f"snapshot_count {whole.get('snapshot_count')} = returned {whole.get('returned')} = "
          f"{len(snapshots)} snapshots listed = trace_object_overview snapshot_count {overview['snapshot_count']}")
    duplicates = duplicate_keys(result_text(msg))
    check(not duplicates, f"no key twice in an object of the answer, display_info included (twice: {duplicates})")
    ids = [snapshot.get("snapshot_id") for snapshot in snapshots]
    check(len(set(ids)) == len(ids), f"no snapshot_id twice ({ids})")
    for snapshot in snapshots:
        problems = snapshot_problems(snapshot)
        check(not problems, f"snapshot {snapshot.get('snapshot_id')}: keys, status and metrics ({problems[:5]})")
    need(not [snapshot for snapshot in snapshots if not isinstance(snapshot.get("metrics"), list)],
         "every snapshot has a list of metrics")

    section("computed values: each snapshot lists each of the five Snapshot.* values once, computed, with its unit; "
            "no other metric is computed; no name twice without case (a computed value replaces a traced one); "
            "Snapshot.EstimatedTotal = EstimatedSystem + EstimatedVideo; Snapshot.CaptureSeconds 0 or more")
    computed_by_snapshot = []
    for snapshot in snapshots:
        sid = snapshot["snapshot_id"]
        names = [metric["name"] for metric in snapshot["metrics"]]
        folded = [name.lower() for name in names]
        twice = sorted({name for name in folded if folded.count(name) > 1})
        check(not twice, f"snapshot {sid}: no name twice without case (twice: {twice})")
        computed = {metric["name"]: metric for metric in snapshot["metrics"] if metric.get("computed")}
        computed_by_snapshot.append(computed)
        check(set(computed) == set(COMPUTED), f"snapshot {sid}: the computed metrics are the five Snapshot.* values "
              f"({sorted(computed)})")
        wrong_units = {name: metric.get("unit") for name, metric in computed.items()
                       if metric.get("unit") != COMPUTED.get(name)}
        check(not wrong_units, f"snapshot {sid}: the computed units (wrong: {wrong_units})")
        value = {name: computed.get(name, {}).get("value") for name in COMPUTED}
        if all(is_number(value[name]) for name in COMPUTED):
            estimated = value["Snapshot.EstimatedSystem"] + value["Snapshot.EstimatedVideo"]
            check(value["Snapshot.EstimatedTotal"] == estimated,
                  f"snapshot {sid}: EstimatedTotal {value['Snapshot.EstimatedTotal']} = EstimatedSystem "
                  f"{value['Snapshot.EstimatedSystem']} + EstimatedVideo {value['Snapshot.EstimatedVideo']}")
            check(value["Snapshot.CaptureSeconds"] >= 0 and value["Snapshot.ObjectCount"] >= 0,
                  f"snapshot {sid}: CaptureSeconds {value['Snapshot.CaptureSeconds']} and ObjectCount "
                  f"{value['Snapshot.ObjectCount']} 0 or more")

    section("overview: Snapshot.ObjectCount, EstimatedSystem and EstimatedVideo add up over the snapshots to the "
            "object count and the system and video memory of trace_object_overview (both sum the objects of each "
            "snapshot); the last snapshot's time is the overview's")
    for name, key in (("Snapshot.ObjectCount", "object_count"),
                      ("Snapshot.EstimatedSystem", "total_system_memory_bytes"),
                      ("Snapshot.EstimatedVideo", "total_video_memory_bytes")):
        values = [computed.get(name, {}).get("value") for computed in computed_by_snapshot]
        total = sum(values) if all(is_integer(value) for value in values) else None
        check(total is not None and total == overview.get(key),
              f"the sum of {name} {total} ({values}) = trace_object_overview {key} {overview.get(key)}")
    last_time = snapshots[-1].get("snapshot_time_seconds")
    check(last_time == overview.get("snapshot_time_seconds"),
          f"the last snapshot's snapshot_time_seconds {last_time} = trace_object_overview snapshot_time_seconds "
          f"{overview.get('snapshot_time_seconds')}")

    section("order: each snapshot's metrics by name prefix (up to the first dot), then by name, without case, as the "
            "Snapshot Metrics window's full view")
    for snapshot in snapshots:
        keys = [sort_key(metric["name"]) for metric in snapshot["metrics"]]
        unordered = [(a[1], b[1]) for a, b in zip(keys, keys[1:]) if a > b]
        check(not unordered, f"snapshot {snapshot['snapshot_id']}: in order ({len(keys)} metrics, out of order: "
              f"{unordered[:3]})")

    section("collections: a snapshot whose collection was found lists metrics traced with it besides the computed "
            "ones; the note names a missing collection and missing display info, and nothing else")
    found = [snapshot for snapshot in snapshots if snapshot.get("collection_status") == "found"]
    if not found:
        info("skipped: the traced metrics, no snapshot of UIMCP_TEST_OBJECTS_TRACE has a metrics collection")
    else:
        traced = {snapshot["snapshot_id"]: len([m for m in snapshot["metrics"] if not m.get("computed")])
                  for snapshot in found}
        info(f"traced metrics per snapshot with a collection: {traced}")
        check(any(traced.values()), f"a snapshot with a collection lists traced metrics ({traced})")
    for snapshot in snapshots:
        if snapshot.get("collection_status") != "found":
            others = [m.get("name") for m in snapshot["metrics"] if not m.get("computed")]
            check(not others, f"snapshot {snapshot['snapshot_id']}, collection {snapshot.get('collection_status')}: "
                  f"only the Snapshot.* values (also: {others[:5]})")
    check_note(whole, "no argument")

    section("display info: entries only for listed metrics, each with a label, description or enum_names, enum_names "
            "only for an enum metric; each enum_name is the display_info name at the metric's value, and present "
            "whenever there is one; no entry and no enum_name without display info")
    units = {metric["name"]: metric.get("unit") for snapshot in snapshots for metric in snapshot["metrics"]}
    unlisted = sorted(set(display_info) - set(units))
    check(not unlisted, f"display_info only for listed metrics (unlisted: {unlisted[:5]})")
    bad = []
    for name, entry in display_info.items():
        fields_ok = (isinstance(entry, dict) and entry and set(entry) <= DISPLAY_INFO_KEYS
                     and all(isinstance(entry[key], str) and entry[key]
                             for key in ("label", "description") if key in entry)
                     and ("enum_names" not in entry or (isinstance(entry["enum_names"], list) and entry["enum_names"]
                                                        and all(isinstance(e, str) for e in entry["enum_names"])
                                                        and units.get(name) == "enum")))
        if not fields_ok:
            bad.append(name)
    check(not bad, f"each display_info entry: label and description non-empty strings, enum_names a list of strings "
          f"for an enum metric only (not: {bad[:5]})")
    if whole.get("has_display_info") is False:
        enum_named = [m["name"] for s in snapshots for m in s["metrics"] if "enum_name" in m]
        check(not display_info and not enum_named,
              f"no display info: display_info empty ({len(display_info)}) and no enum_name ({enum_named[:5]})")
    wrong = []
    for snapshot in snapshots:
        for metric in snapshot["metrics"]:
            if metric.get("unit") != "enum":
                continue
            names = (display_info.get(metric["name"]) or {}).get("enum_names") or []
            value = metric.get("value")
            expected = names[value] if is_integer(value) and 0 <= value < len(names) and names[value] else None
            if metric.get("enum_name") != expected:
                wrong.append((snapshot["snapshot_id"], metric["name"], value, metric.get("enum_name"), expected))
    check(not wrong, f"each enum metric: enum_name = its display_info name at its value, when that is not empty "
          f"(wrong: {wrong[:3]})")

    section("ini: an executable in an engine tree reads that engine's BaseUnrealInsightsMetrics.ini, so "
            "has_display_info is true and every listed metric with an entry there has that label, description and "
            "enum names (enum names for an enum metric only)")
    engine_dir = engine_dir_of(EXE)
    ini_path = engine_dir / METRICS_INI if engine_dir else None
    ini_entries = ini_display_info(ini_path) if ini_path and ini_path.is_file() else {}
    if not ini_entries:
        info(f"skipped: no {METRICS_INI} entries this test can read in the engine of {EXE} ({engine_dir})")
    else:
        info(f"{len(ini_entries)} entries read from {ini_path}")
        check(whole.get("has_display_info") is True, f"has_display_info true with {ini_path} "
              f"({whole.get('has_display_info')}, note {whole.get('note')!r})")
        compared = sorted(name for name in units if name in ini_entries)
        differ = []
        for name in compared:
            expected = dict(ini_entries[name])
            if units[name] != "enum":
                expected.pop("enum_names", None)
            # An entry left with no field is not written at all.
            if display_info.get(name) != (expected or None):
                differ.append((name, display_info.get(name), expected))
        check(compared and not differ, f"{len(compared)} listed metrics with an ini entry: display_info is that entry "
              f"(differ: {[entry[0] for entry in differ[:5]]}{', first ' + str(differ[0])[:200] if differ else ''})")

    section("filter: a substring of the metric name in any case; each snapshot keeps the metrics that match, in "
            "order, and is listed also when none does; display_info keeps the entries of those metrics; the filter "
            "is echoed; an empty or null filter is no filter, and one that is not a string is -32602")
    traced_names = [m["name"] for s in snapshots for m in s["metrics"] if not m.get("computed")]
    filters = ["snapshot.", "SNAPSHOT.ESTIMATED", "estimatedtotal", "no metric has this name"]
    if traced_names:
        filters += [traced_names[0].split(".", 1)[0].swapcase(), traced_names[-1][1:-1]]
    for name_filter in filters:
        _, filtered, is_error = object_metrics(p, next(rids), {"filter": name_filter})
        expected = copy.deepcopy(whole)
        expected["filter"] = name_filter
        for snapshot in expected["snapshots"]:
            snapshot["metrics"] = [m for m in snapshot["metrics"] if name_filter.lower() in m["name"].lower()]
        expected["display_info"] = expected_display_info(display_info, expected["snapshots"])
        kept = [len(snapshot["metrics"]) for snapshot in expected["snapshots"]]
        check(not is_error and filtered == expected,
              f"filter {name_filter!r}: the full answer with the matching metrics ({kept} per snapshot) and their "
              f"display_info (isError {is_error}, {str(filtered)[:100] if filtered != expected else 'equal'})")
    for arguments in ({"filter": ""}, {"filter": None}):
        _, unfiltered, is_error = object_metrics(p, next(rids), arguments)
        check(not is_error and unfiltered == whole, f"{arguments}: the answer with no filter (isError {is_error})")
    msg, _, _ = object_metrics(p, next(rids), {"filter": ["snapshot."]})
    check(protocol_error_code(msg) == -32602, f"filter an array with a trace loaded: -32602 ({str(msg)[:120]})")

    section("snapshot_id: an id gives that snapshot alone, as listed in the full answer; -1, null and no argument give "
            "every snapshot; 2.0 is 2; with a filter, its matching metrics")
    picked = ids[:3] + ids[-1:] if len(ids) > 3 else ids
    for sid in picked:
        _, single, is_error = object_metrics(p, next(rids), {"snapshot_id": sid})
        entry = next(snapshot for snapshot in snapshots if snapshot["snapshot_id"] == sid)
        same = (not is_error and single.get("snapshots") == [entry] and single.get("returned") == 1
                and single.get("snapshot_count") == whole.get("snapshot_count")
                and single.get("has_display_info") == whole.get("has_display_info")
                and single.get("display_info") == expected_display_info(display_info, [entry]))
        check(same, f"snapshot_id {sid}: that snapshot alone, snapshot_count {whole.get('snapshot_count')}, its "
              f"display_info (isError {is_error}, {str(single)[:120] if not same else 'equal'})")
        check_note(single, f"snapshot_id {sid}")
        _, as_float, _ = object_metrics(p, next(rids), {"snapshot_id": float(sid)})
        check(as_float == single, f"snapshot_id {float(sid)}: the answer of {sid}")
    for arguments in ({"snapshot_id": -1}, {"snapshot_id": -7.0}, {"snapshot_id": None}):
        _, every, is_error = object_metrics(p, next(rids), arguments)
        check(not is_error and every == whole, f"{arguments}: every snapshot, the answer with no argument "
              f"(isError {is_error})")
    _, combined, is_error = object_metrics(p, next(rids), {"snapshot_id": ids[-1], "filter": "snapshot.estimated"})
    names = [m.get("name") for snapshot in combined.get("snapshots", []) for m in snapshot.get("metrics", [])]
    check(not is_error and combined.get("returned") == 1 and combined["snapshots"][0].get("snapshot_id") == ids[-1]
          and names == ["Snapshot.EstimatedSystem", "Snapshot.EstimatedTotal", "Snapshot.EstimatedVideo"],
          f"snapshot_id {ids[-1]} and filter snapshot.estimated: the three estimates of that snapshot, in order "
          f"({names}, isError {is_error})")

    section("unknown snapshot_id: an error that lists the trace's snapshot ids, for the next id, the uint32 maximum "
            "and values past it (2^32 must not wrap to snapshot 0, 2^52 + 1 is a whole number); a fraction or "
            "infinity is still -32602")
    # 2^32 + the last id would wrap to the last snapshot, as 2^32 would to snapshot 0.
    for sid in (max(ids) + 1, UINT32_MAX, 2**32, 2**32 + ids[-1], 2**52 + 1, 1e300):
        _, unknown, is_error = object_metrics(p, next(rids), {"snapshot_id": sid})
        # A -32602 comes back as the JSON-RPC error object.
        error = str(unknown.get("error", ""))
        listed_ids = error.rsplit(":", 1)[-1].replace(" ", "").split(",") if ":" in error else []
        check(is_error and "No snapshot with that snapshot_id" in error and listed_ids == [str(i) for i in ids],
              f"snapshot_id {sid}: the unknown-id error listing {ids} ({error[:160]}, isError {is_error})")
    msg, _, _ = object_metrics(p, next(rids), {"snapshot_id": 0.25})
    check(protocol_error_code(msg) == -32602, f"snapshot_id 0.25 with a trace loaded: -32602 ({str(msg)[:120]})")
    msg = object_metrics_text(p, next(rids), '{"snapshot_id": 1e9999}')
    check(protocol_error_code(msg) == -32602, f"snapshot_id 1e9999 with a trace loaded: -32602 ({str(msg)[:120]})")

    section("session_id: with the snapshot trace opened again without include_objects (now the current trace), "
            "trace_object_metrics asks for include_objects=true, and with the first trace's session_id gives its "
            "answer")
    plain = open_trace(p, next(rids), OBJECTS_TRACE, False)
    check(plain.get("session_id") != opened.get("session_id"),
          f"a second session ({plain.get('session_id')}, first {opened.get('session_id')})")
    _, not_analyzed, is_error = object_metrics(p, next(rids), {})
    check(is_error and "include_objects=true" in not_analyzed.get("error", ""),
          f"the current trace, opened without include_objects: the include_objects=true error "
          f"({str(not_analyzed)[:120]}, isError {is_error})")
    _, by_id, is_error = object_metrics(p, next(rids), {"session_id": opened.get("session_id")})
    check(not is_error and by_id == whole, f"session_id {opened.get('session_id')}: the answer of the snapshot trace "
          f"(isError {is_error})")
    p.close()

report()
