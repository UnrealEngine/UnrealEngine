"""Analysis of data no capture has, from traces this script writes (trace_writer.py): a region's name, also in builds
without checks; the first counter, without samples, found by trace_counter_values; Counters and Stats counters with
ids of their own past 10,000 counters; a trace with more than 65,536 counters; Stats batches with a varint
longer than 10 bytes or an op the decoder does not know; trace_object_metrics on a snapshot without objects; the CSV
frame of a Frame scope that ends before its metadata event, in trace_csv_frames and the CLI's CsvFrames records;
trace_net_huge_object_breakdown at depths 1, 2 and past the deepest level. No trace file needed. Any platform."""
import itertools
import os

from common import (EXE, Proxy, check, env_for, fresh_state, info, json_lines, need, report, require_exe, run_exe,
                    section, tool_json)
from trace_writer import (ANSI_STRING, BOOL, INT64, UINT16, UINT32, UINT64, UINT8, UINT8_ARRAY, WIDE_STRING,
                          TraceWriter, varint, zigzag)

require_exe()

COUNTER_SPEC = [("Id", UINT16), ("Type", UINT8), ("DisplayHint", UINT8), ("Name", WIDE_STRING)]
COUNTER_SET_INT = [("Cycle", UINT64), ("Value", INT64), ("CounterId", UINT16)]
STATS_SPEC = [("Id", UINT32), ("Name", ANSI_STRING), ("Group", ANSI_STRING), ("IsFloatingPoint", BOOL)]
STATS_BATCH = [("Data", UINT8_ARRAY)]
STAT_SET_INTEGER, STAT_UNKNOWN_OP = 3, 6
CPU_EVENT_SPEC = [("Id", UINT32), ("Name", WIDE_STRING)]
CPU_METADATA = [("Id", UINT32), ("SpecId", UINT32), ("Metadata", UINT8_ARRAY)]
CPU_BATCH = [("Data", UINT8_ARRAY)]

# The Id of a Counters.Spec event is 16-bit: a trace's Counters channel has ids 1-65535.
TRACE_COUNTER_IDS = 65536


def declare_counters(trace):
    trace.declare("Counters", "Spec", COUNTER_SPEC)
    trace.declare("Counters", "SetValueInt", COUNTER_SET_INT)


def counter_spec(trace, trace_id, name):
    trace.event("Counters", "Spec", Id=trace_id, Name=name)


def stat_op(stat_id, op, seconds, trace, value=None):
    """One op of a Stats batch: id and op, the cycle (absolute, as the first op of a batch), the value."""
    data = varint((stat_id << 3) | op) + varint(trace.cycle(seconds))
    return data + (zigzag(value) if value is not None else b"")


def write_main_trace(path):
    """A region; 10,001 Counters counters (the first and the others but the last without samples); Stats counters, one
    after the counters with one sample, and three for the malformed batches."""
    with TraceWriter(path) as trace:
        trace.declare("Misc", "RegionBegin", [("Cycle", UINT64), ("RegionName", WIDE_STRING)])
        trace.declare("Misc", "RegionEnd", [("Cycle", UINT64), ("RegionName", WIDE_STRING)])
        trace.event("Misc", "RegionBegin", Cycle=trace.cycle(0.5), RegionName="SynthRegion")
        trace.event("Misc", "RegionEnd", Cycle=trace.cycle(0.75), RegionName="SynthRegion")

        declare_counters(trace)
        counter_spec(trace, 1, "SynthFirstCounter")
        for trace_id in range(2, 10001):
            counter_spec(trace, trace_id, f"SynthCounter{trace_id:05}")
        counter_spec(trace, 10001, "SynthLastCounter")
        trace.event("Counters", "SetValueInt", Cycle=trace.cycle(1.0), Value=42, CounterId=10001)

        trace.declare("Stats", "Spec", STATS_SPEC)
        trace.declare("Stats", "EventBatch2", STATS_BATCH)
        for stat_id, name in ((1, "SynthStatAfterCounters"), (2, "SynthStatGood"), (3, "SynthStatOverlong"),
                              (4, "SynthStatUnknownOp")):
            trace.event("Stats", "Spec", Id=stat_id, Name=name, Group="Synth")
        trace.event("Stats", "EventBatch2", Data=stat_op(1, STAT_SET_INTEGER, 2.0, trace, 7))
        # The value of the second op is a varint of 11 bytes: the decoder must stop there, not shift by 70 bits.
        overlong = varint((3 << 3) | STAT_SET_INTEGER) + varint(trace.cycle(3.1)) + b"\x80" * 10 + b"\x01"
        trace.event("Stats", "EventBatch2", Data=stat_op(2, STAT_SET_INTEGER, 3.0, trace, 5) + overlong
                    + stat_op(2, STAT_SET_INTEGER, 3.2, trace, 6))
        # Op 6 is not defined: the rest of the batch cannot be read.
        trace.event("Stats", "EventBatch2", Data=stat_op(4, STAT_UNKNOWN_OP, 4.0, trace)
                    + stat_op(2, STAT_SET_INTEGER, 4.1, trace, 9))


def write_many_counters_trace(path):
    """All the counter ids a trace's Counters channel has (65,535), the first and the last with a sample, then two
    Stats counters with a sample: 65,537 counters, more than 16-bit ids hold."""
    with TraceWriter(path) as trace:
        declare_counters(trace)
        for trace_id in range(1, TRACE_COUNTER_IDS):
            counter_spec(trace, trace_id, f"SynthMany{trace_id:05}")
        trace.event("Counters", "SetValueInt", Cycle=trace.cycle(1.0), Value=1, CounterId=1)
        trace.event("Counters", "SetValueInt", Cycle=trace.cycle(1.5), Value=2, CounterId=TRACE_COUNTER_IDS - 1)
        trace.declare("Stats", "Spec", STATS_SPEC)
        trace.declare("Stats", "EventBatch2", STATS_BATCH)
        trace.event("Stats", "Spec", Id=1, Name="SynthManyStatA", Group="Synth")
        trace.event("Stats", "Spec", Id=2, Name="SynthManyStatB", Group="Synth")
        trace.event("Stats", "EventBatch2", Data=stat_op(1, STAT_SET_INTEGER, 2.0, trace, 3)
                    + stat_op(2, STAT_SET_INTEGER, 2.5, trace, 4))


def write_snapshot_trace(path):
    """An object snapshot without objects, and without a metrics collection."""
    with TraceWriter(path) as trace:
        trace.declare("CoreUObject", "BeginSnapshot", [("Cycle", UINT64), ("ObjectArrayNum", UINT32)])
        trace.declare("CoreUObject", "EndSnapshot", [("Cycle", UINT64), ("MetricsCollectionId", UINT32)])
        trace.event("CoreUObject", "BeginSnapshot", Cycle=trace.cycle(1.0))
        trace.event("CoreUObject", "EndSnapshot", Cycle=trace.cycle(1.5))


def cbor_uint(value):
    """A CBOR unsigned integer below 65536."""
    if value < 24:
        return bytes([value])
    if value < 256:
        return bytes([24, value])
    return bytes([25]) + value.to_bytes(2, "big")


def cpu_scope(trace, begin, end, metadata_id):
    """A CpuProfiler.EventBatchV3 payload with one scope that carries metadata: its begin (the cycle, shifted left by 2,
    with bit 0 set; then the metadata id, shifted left by 1, with bit 0 set) and its end (the cycle shifted left by 2).
    The cycles are absolute, which a cycle not below the last one is."""
    return (varint((trace.cycle(begin) << 2) | 1) + varint((metadata_id << 1) | 1)
            + varint(trace.cycle(end) << 2))


def write_csv_frames_trace(path):
    """Two Frame scopes with the CSV profiler's breadcrumb (the frame number and the CSV frame number, as two CBOR
    unsigned integers): the first ends before its CpuProfiler.Metadata event, the second comes after its own."""
    with TraceWriter(path) as trace:
        trace.declare("CpuProfiler", "EventSpec", CPU_EVENT_SPEC)
        trace.declare("CpuProfiler", "Metadata", CPU_METADATA)
        trace.declare("CpuProfiler", "EventBatchV3", CPU_BATCH)
        trace.event("CpuProfiler", "EventSpec", Id=1, Name="Frame")
        trace.event("CpuProfiler", "EventBatchV3", Data=cpu_scope(trace, 1.0, 1.5, 1))
        trace.event("CpuProfiler", "Metadata", Id=1, SpecId=1, Metadata=cbor_uint(100) + cbor_uint(7))
        trace.event("CpuProfiler", "Metadata", Id=2, SpecId=1, Metadata=cbor_uint(101) + cbor_uint(8))
        trace.event("CpuProfiler", "EventBatchV3", Data=cpu_scope(trace, 2.0, 2.5, 2))


def content_events(events):
    """A NetTrace.PacketContentEvent payload of (level, kind, id, start bit, end bit) events, in start order: per event
    its kind (0 an object id, 1 a name id), its nesting level, the id, the start as a delta from the previous start,
    and the length."""
    data, last_start = b"", 0
    for level, kind, ident, start, end in events:
        data += bytes([kind, level]) + varint(ident) + varint(start - last_start) + varint(end - start)
        last_start = start
    return data


def write_net_trace(path):
    """One outgoing packet of one connection that holds a reassembled huge object: HugeObjectState (level 0), the
    object (level 1), a component (level 2) and a property inside it (level 3)."""
    with TraceWriter(path) as trace:
        trace.declare("NetTrace", "InitEvent", [("Timestamp", UINT64), ("NetTraceVersion", UINT32),
                                                ("NetTraceReporterVersion", UINT32)])
        trace.declare("NetTrace", "NameEvent", [("NameId", UINT32), ("Name", ANSI_STRING)])
        trace.declare("NetTrace", "ConnectionCreatedEvent", [("GameInstanceId", UINT8), ("ConnectionId", UINT16)])
        trace.declare("NetTrace", "ObjectCreatedEvent", [("TypeId", UINT64), ("ObjectId", UINT64), ("NameId", UINT32),
                                                         ("GameInstanceId", UINT8)])
        trace.declare("NetTrace", "PacketContentEvent", [("ConnectionId", UINT16), ("GameInstanceId", UINT8),
                                                         ("PacketType", UINT8), ("Data", UINT8_ARRAY)])
        trace.declare("NetTrace", "PacketEvent", [("Timestamp", UINT64), ("PacketBits", UINT32),
                                                  ("SequenceNumber", UINT32), ("GameInstanceId", UINT8),
                                                  ("ConnectionId", UINT16), ("PacketType", UINT8)])
        trace.event("NetTrace", "InitEvent", Timestamp=trace.cycle(0.1), NetTraceVersion=6, NetTraceReporterVersion=1)
        for name_id, name in ((1, "HugeObjectState"), (2, "SynthVehicle"), (3, "SynthComponent"), (4, "SynthProperty")):
            trace.event("NetTrace", "NameEvent", NameId=name_id, Name=name)
        trace.event("NetTrace", "ConnectionCreatedEvent", GameInstanceId=1, ConnectionId=1)
        trace.event("NetTrace", "ObjectCreatedEvent", TypeId=1, ObjectId=7, NameId=2, GameInstanceId=1)
        trace.event("NetTrace", "PacketContentEvent", ConnectionId=1, GameInstanceId=1, PacketType=0,
                    Data=content_events([(0, 1, 1, 0, 1000), (1, 0, 7, 10, 900), (2, 1, 3, 20, 300),
                                         (3, 1, 4, 30, 100)]))
        trace.event("NetTrace", "PacketEvent", Timestamp=trace.cycle(1.0), PacketBits=1000, SequenceNumber=1,
                    GameInstanceId=1, ConnectionId=1, PacketType=0)


def open_trace(proxy, rid, path, **options):
    """trace_open path: its answer for a status ok, else None."""
    opened = proxy.tool_result(rid, "trace_open", {"file_path": path, **options}, timeout=300)
    ok = check(isinstance(opened, dict) and opened.get("status") == "ok",
               f"trace_open {os.path.basename(path)} ({str(opened)[:160]})")
    return opened if ok else None


def call(proxy, rid, toolset, tool, arguments):
    """A tool through call_tool: its JSON result, or {"error": ...}."""
    return tool_json(proxy.tool(rid, "call_tool", {"toolset_name": toolset, "tool_name": tool,
                                                    "arguments": arguments}, timeout=120))


def counter_values(proxy, rid, name):
    return call(proxy, rid, "trace-cpu", "trace_counter_values", {"counter_name": name})


def check_values(answer, name, values):
    """answer is the counter of that exact name with exactly those values."""
    check(isinstance(answer, dict) and answer.get("name") == name and answer.get("values") == values,
          f"{name}: values {values} ({str(answer)[:200]})")


def check_no_samples(answer, name):
    """answer is the no-samples error of the counter of that exact name."""
    error = answer.get("error", "") if isinstance(answer, dict) else ""
    check(isinstance(error, str) and f'Counter "{name}"' in error and "has no samples" in error,
          f"{name}: the no-samples error ({str(answer)[:200]})")


state = fresh_state("synthetic_traces")
os.makedirs(state, exist_ok=True)
main_trace = os.path.join(state, "synthetic_main.utrace")
many_trace = os.path.join(state, "synthetic_many_counters.utrace")
snapshot_trace = os.path.join(state, "synthetic_snapshot.utrace")
csv_frames_trace = os.path.join(state, "synthetic_csv_frames.utrace")
net_trace = os.path.join(state, "synthetic_net.utrace")
write_main_trace(main_trace)
write_many_counters_trace(many_trace)
write_snapshot_trace(snapshot_trace)
write_csv_frames_trace(csv_frames_trace)
write_net_trace(net_trace)
info(f"traces written: {os.path.getsize(main_trace)}, {os.path.getsize(many_trace)}, "
     f"{os.path.getsize(snapshot_trace)}, {os.path.getsize(csv_frames_trace)}, {os.path.getsize(net_trace)} bytes")

rids = itertools.count(1)
p = Proxy(env_for(state, "synthetic-traces"), mode_args=())
need(open_trace(p, next(rids), main_trace), "the main synthetic trace loads")

# A build without checks (Test, Shipping) does not evaluate the expression of a check(), so a name read inside one is
# lost there: the RegionBegin then opens no region of that name, and its RegionEnd makes one of no length.
section("regions: a region keeps the name of its RegionBegin event, also in builds without checks")
regions = call(p, next(rids), "trace-cpu", "trace_regions", {})
rows = regions.get("regions") if isinstance(regions, dict) else None
check(isinstance(rows, list) and [(r.get("name"), r.get("begin_s"), r.get("end_s")) for r in rows]
      == [("SynthRegion", 0.5, 0.75)],
      f"one region, SynthRegion from 0.5 to 0.75 s ({str(regions)[:200]})")

section("counter 0: trace_counter_values finds the first counter of a trace when it has no samples")
check_no_samples(counter_values(p, next(rids), "SynthFirstCounter"), "SynthFirstCounter")

section("counter ids: past 10,000 Counters counters, Stats counters still have ids of their own")
check_values(counter_values(p, next(rids), "SynthLastCounter"), "SynthLastCounter", [42.0])
check_values(counter_values(p, next(rids), "SynthStatAfterCounters"), "SynthStatAfterCounters", [7.0])

section("stats batches: a varint longer than 10 bytes, or an op the decoder does not know, ends the batch")
check_no_samples(counter_values(p, next(rids), "SynthStatOverlong"), "SynthStatOverlong")
check_no_samples(counter_values(p, next(rids), "SynthStatUnknownOp"), "SynthStatUnknownOp")
# 5 is before the overlong varint; 6 is after it, and 9 after the unknown op.
check_values(counter_values(p, next(rids), "SynthStatGood"), "SynthStatGood", [5.0])

# Counter ids are 32-bit: 16-bit ids would wrap at the second Stats counter, onto the first counter's id.
section("counter ids: a trace with more than 65,536 counters keeps them all")
opened = need(open_trace(p, next(rids), many_trace), "the trace with 65,537 counters loads")
check(opened.get("counter_count") == 65537, f"trace_open counts 65,537 counters ({opened.get('counter_count')})")
check_values(counter_values(p, next(rids), "SynthMany00001"), "SynthMany00001", [1.0])
check_no_samples(counter_values(p, next(rids), "SynthMany10001"), "SynthMany10001")
last = f"SynthMany{TRACE_COUNTER_IDS - 1:05}"
check_values(counter_values(p, next(rids), last), last, [2.0])
check_values(counter_values(p, next(rids), "SynthManyStatA"), "SynthManyStatA", [3.0])
check_values(counter_values(p, next(rids), "SynthManyStatB"), "SynthManyStatB", [4.0])

section("empty snapshot: trace_object_metrics answers for a snapshot without objects")
need(open_trace(p, next(rids), snapshot_trace, include_objects=True), "the snapshot trace loads with include_objects")
metrics = call(p, next(rids), "trace-objects", "trace_object_metrics", {})
snapshots = metrics.get("snapshots") if isinstance(metrics, dict) else None
check(isinstance(snapshots, list) and len(snapshots) == 1 and snapshots[0].get("snapshot_id") == 0
      and snapshots[0].get("collection_status") == "none",
      f"snapshot 0, with collection_status none ({str(metrics)[:200]})")

# Until its metadata event arrives, the analyzer names the scope "<unknown>" and gives it no payload.
section("csv frames: a Frame scope that ends before its metadata event still has its CSV frame")
need(open_trace(p, next(rids), csv_frames_trace, include_csv_frames=True),
     "the CSV frames trace loads with include_csv_frames")
frames = call(p, next(rids), "trace-cpu", "trace_csv_frames", {})
check(isinstance(frames, dict) and frames.get("times") == [1.0, 2.0] and frames.get("csv_frames") == [7, 8],
      f"trace_csv_frames: CSV frames 7 at 1 s and 8 at 2 s, in time order ({str(frames)[:200]})")

# The levels of net content events are 8-bit: the object's level plus a depth of 257 would wrap to 2, its components.
section("net: trace_net_huge_object_breakdown reports the depth asked for, also past the deepest level")
need(open_trace(p, next(rids), net_trace, include_net=True), "the net trace loads with include_net")
for depth, expected in ((1, ["SynthComponent"]), (2, ["SynthProperty"]), (257, [])):
    breakdown = call(p, next(rids), "trace-net", "trace_net_huge_object_breakdown", {"depth": depth})
    types = breakdown.get("types") if isinstance(breakdown, dict) else None
    found = ([(t.get("name"), [c.get("name") for c in t.get("components", [])]) for t in types]
             if isinstance(types, list) else None)
    check(found == [("SynthVehicle", expected)],
          f"depth {depth}: SynthVehicle with components {expected} ({str(breakdown)[:200]})")
p.close()
result = run_exe([EXE, csv_frames_trace, "-logger=CsvFrames"], timeout=120)
records = [(o.get("time_s"), o.get("csv_frame")) for o in json_lines(result.stdout)[0]
           if o.get("type") == "csv_frame_number"]
check(result.returncode == 0 and records == [(1.0, 7), (2.0, 8)],
      f"-logger=CsvFrames: the same two records, in time order (exit {result.returncode}, {records})")

report()
