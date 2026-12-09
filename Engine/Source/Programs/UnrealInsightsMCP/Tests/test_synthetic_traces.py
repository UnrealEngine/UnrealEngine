"""Analysis of data no capture has, from traces this script writes (trace_writer.py): a region's name, also in builds
without checks; the first counter, without samples, found by trace_counter_values; Counters and Stats counters with
ids of their own past 10,000 counters; a trace with more than 65,536 counters; Stats batches with a varint
longer than 10 bytes or an op the decoder does not know; Stats counter values from every op, in time order whatever
order their batches come in, and reset at each game frame; trace_timing_calltree's root scopes; trace_object_metrics
on a snapshot without objects; the inclusive sizes of a snapshot's objects, one whose outer is missing, and traced
totals compared with them (totals_check), in trace_object_overview and trace_object_instances; the CSV frame of a Frame scope that ends before its metadata event, in trace_csv_frames
and the CLI's CsvFrames records;
trace_net_huge_object_breakdown at depths 1, 2 and past the deepest level; trace_net_replication_breakdown's properties
and RPCs, and trace_net_waste's type and property poll stats; a GPU queue without GPU scopes, as a
-nullrhi run traces it, also with an end without its begin, and one with GPU work only in GPU frame 0 (which the
GPU tools leave out), before the first frame boundary and after one that ends the engine's frame 0, in trace_open
and the trace-gpu tools; GPU scopes before their queue's QueueSpec, on a queue without one (also next to work only in GPU frame 0) and in a
trace without any, in trace_open and the trace-gpu tools. No trace file needed. Any platform."""
import itertools
import os
import struct

from common import (EXE, Proxy, check, env_for, fresh_state, info, json_lines, need, report, require_exe, run_exe,
                    section, tool_json)
from trace_writer import (ANSI_STRING, BOOL, INT32, INT64, UINT16, UINT32, UINT64, UINT8, UINT8_ARRAY, WIDE_STRING,
                          TraceWriter, varint, zigzag)

require_exe()

COUNTER_SPEC = [("Id", UINT16), ("Type", UINT8), ("DisplayHint", UINT8), ("Name", WIDE_STRING)]
COUNTER_SET_INT = [("Cycle", UINT64), ("Value", INT64), ("CounterId", UINT16)]
STATS_SPEC = [("Id", UINT32), ("Name", ANSI_STRING), ("Group", ANSI_STRING), ("IsFloatingPoint", BOOL)]
STATS_BATCH = [("Data", UINT8_ARRAY)]
STAT_SET_INTEGER, STAT_UNKNOWN_OP = 3, 6
STAT_INCREMENT, STAT_DECREMENT, STAT_ADD_INTEGER, STAT_ADD_FLOAT, STAT_SET_FLOAT = 0, 1, 2, 4, 5
STATS_SPEC_CLEARED = STATS_SPEC + [("ShouldClearEveryFrame", BOOL)]
BEGIN_FRAME = [("Cycle", UINT64), ("FrameType", UINT8)]
GAME_FRAME, RENDERING_FRAME = 0, 1
CPU_EVENT_SPEC = [("Id", UINT32), ("Name", WIDE_STRING)]
CPU_METADATA = [("Id", UINT32), ("SpecId", UINT32), ("Metadata", UINT8_ARRAY)]
CPU_BATCH = [("Data", UINT8_ARRAY)]
SESSION2 = [("ConfigurationType", UINT8), ("TargetType", UINT8), ("Changelist", UINT32), ("Platform", ANSI_STRING),
            ("AppName", ANSI_STRING), ("ProjectName", WIDE_STRING), ("Branch", WIDE_STRING),
            ("BuildVersion", WIDE_STRING), ("CommandLine", WIDE_STRING)]
GPU_QUEUE_SPEC = [("QueueId", UINT32), ("TypeString", WIDE_STRING)]
GPU_FRAME_BOUNDARY = [("QueueId", UINT32), ("FrameNumber", UINT32)]
GPU_BEGIN_WORK = [("QueueId", UINT32), ("GPUTimestampTOP", UINT64), ("CPUTimestamp", UINT64)]
GPU_END_WORK = [("QueueId", UINT32), ("GPUTimestampBOP", UINT64)]
GPU_WAIT = [("QueueId", UINT32), ("StartTime", UINT64), ("EndTime", UINT64)]

# Frame boundaries (10 bytes each) that put a QueueSpec past the analysis engine's first read of a trace, 4 MiB: it
# passes the important events of each read before the others, so a QueueSpec in the same read as the work before it
# still reaches the analyzer first.
GPU_QUEUE_SPEC_PADDING = 500_000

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


def float_op(stat_id, op, seconds, trace, value):
    """One float op of a Stats batch: its value is a double, as the runtime writes it."""
    return varint((stat_id << 3) | op) + varint(trace.cycle(seconds)) + struct.pack("<d", value)


def scope_begin(trace, seconds, spec_id):
    """The begin of a CpuProfiler.EventBatchV3 scope without metadata: its cycle, then its spec id shifted left by 1."""
    return varint((trace.cycle(seconds) << 2) | 1) + varint(spec_id << 1)


def scope_end(trace, seconds):
    return varint(trace.cycle(seconds) << 2)


def write_ops_trace(path):
    """Stats counters changed by every op: one integer, one float, and one the runtime clears every game frame, with
    game and rendering frames; batches that come out of their ops' time order, as threads send them when their buffers
    fill: one after a later one, and one after game frames that started after its ops; an integer value past 2^53; a
    stat's first batch before its Stats.Spec, which says the runtime clears it every frame, with a game frame between
    them; and CPU scopes: SynthAlpha, the first timer (id 0), with its child SynthBeta, then SynthGamma, a root of its
    own. All events are on one thread, in the order written."""
    with TraceWriter(path) as trace:
        trace.declare("Misc", "BeginFrame", BEGIN_FRAME)
        trace.declare("Stats", "Spec", STATS_SPEC_CLEARED)
        trace.declare("Stats", "EventBatch2", STATS_BATCH)
        trace.declare("CpuProfiler", "EventSpec", CPU_EVENT_SPEC)
        trace.declare("CpuProfiler", "EventBatchV3", CPU_BATCH)
        trace.event("CpuProfiler", "EventSpec", Id=1, Name="SynthAlpha")
        trace.event("CpuProfiler", "EventSpec", Id=2, Name="SynthBeta")
        trace.event("CpuProfiler", "EventSpec", Id=3, Name="SynthGamma")
        trace.event("Stats", "Spec", Id=1, Name="SynthOpsInt", Group="Synth")
        trace.event("Stats", "Spec", Id=2, Name="SynthOpsFloat", Group="Synth", IsFloatingPoint=True)
        trace.event("Stats", "Spec", Id=3, Name="SynthOpsPerFrame", Group="Synth", ShouldClearEveryFrame=True)
        trace.event("Stats", "Spec", Id=4, Name="SynthOpsLate", Group="Synth", ShouldClearEveryFrame=True)
        trace.event("Stats", "Spec", Id=5, Name="SynthOpsOrder", Group="Synth")
        trace.event("Stats", "Spec", Id=6, Name="SynthOpsBig", Group="Synth")
        for seconds, op, value in ((1.0, STAT_SET_INTEGER, 10), (1.1, STAT_INCREMENT, None), (1.2, STAT_ADD_INTEGER, 5),
                                   (1.3, STAT_DECREMENT, None), (1.4, STAT_ADD_INTEGER, -20)):
            trace.event("Stats", "EventBatch2", Data=stat_op(1, op, seconds, trace, value))
        for seconds, op, value in ((1.0, STAT_SET_FLOAT, 1.5), (1.1, STAT_ADD_FLOAT, 2.25), (1.2, STAT_SET_FLOAT, 0.5)):
            trace.event("Stats", "EventBatch2", Data=float_op(2, op, seconds, trace, value))
        # The Add 5 of 1.1 comes before the Set 10 of 1.0 and the Add 1 of 1.2.
        trace.event("Stats", "EventBatch2", Data=stat_op(5, STAT_ADD_INTEGER, 1.1, trace, 5))
        trace.event("Stats", "EventBatch2", Data=stat_op(5, STAT_SET_INTEGER, 1.0, trace, 10)
                    + stat_op(5, STAT_ADD_INTEGER, 1.2, trace, 1))
        # 2^53 + 1, which a double rounds to 2^53, then -2^53: the value is 1.
        trace.event("Stats", "EventBatch2", Data=stat_op(6, STAT_SET_INTEGER, 1.0, trace, 2**53 + 1)
                    + stat_op(6, STAT_ADD_INTEGER, 1.1, trace, -2**53))
        trace.event("Misc", "BeginFrame", Cycle=trace.cycle(2.0), FrameType=GAME_FRAME)
        trace.event("Stats", "EventBatch2", Data=stat_op(3, STAT_INCREMENT, 2.1, trace))
        trace.event("Stats", "EventBatch2", Data=stat_op(3, STAT_ADD_INTEGER, 2.2, trace, 4))
        trace.event("Stats", "EventBatch2", Data=stat_op(7, STAT_INCREMENT, 2.1, trace))
        trace.event("Misc", "BeginFrame", Cycle=trace.cycle(2.5), FrameType=RENDERING_FRAME)
        trace.event("Stats", "EventBatch2", Data=stat_op(3, STAT_INCREMENT, 2.6, trace))
        trace.event("Misc", "BeginFrame", Cycle=trace.cycle(3.0), FrameType=GAME_FRAME)
        trace.event("Stats", "Spec", Id=7, Name="SynthOpsLateSpec", Group="Synth", ShouldClearEveryFrame=True)
        trace.event("Stats", "EventBatch2", Data=stat_op(3, STAT_INCREMENT, 3.1, trace))
        trace.event("Stats", "EventBatch2", Data=stat_op(7, STAT_INCREMENT, 3.1, trace))
        trace.event("Misc", "BeginFrame", Cycle=trace.cycle(4.0), FrameType=GAME_FRAME)
        # Ops of the frames that started at 2.0 and 3.0, after the frame of 4.0.
        trace.event("Stats", "EventBatch2", Data=stat_op(4, STAT_INCREMENT, 2.1, trace)
                    + stat_op(4, STAT_INCREMENT, 2.3, trace) + stat_op(4, STAT_ADD_INTEGER, 3.1, trace, 3))
        trace.event("CpuProfiler", "EventBatchV3", Data=scope_begin(trace, 5.0, 1) + scope_begin(trace, 5.2, 2)
                    + scope_end(trace, 5.5) + scope_end(trace, 6.0) + scope_begin(trace, 7.0, 3) + scope_end(trace, 7.5))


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


def write_object_snapshot_trace(path, traced_totals):
    """An object snapshot with objects, as a UEFN memory snapshot traces them: the classes and the package the analyzer
    validates (ids 0-5), the package /Game/Synth (20) with SynthAsset (8), its sub-object SynthSub (7, an id below its
    outer's) and SynthSub's own SynthLeaf (30), and SynthOrphan (10), whose outer (15) the walk skipped, with its inner
    SynthOrphanChild (11). With traced_totals, also the totals obj.TraceSnapshot totals traces: SynthAsset's holds 200 bytes
    of system memory of an inner the walk skipped, garbage."""
    object_spec = [("Id", UINT32), ("ClassId", UINT32), ("OuterId", UINT32), ("Flags", UINT32), ("NameAnsi", ANSI_STRING)]
    sizes = [("Id", UINT32), ("SystemMemoryBytes", UINT64), ("VideoMemoryBytes", UINT64)]
    no_outer = 0xFFFFFFFF
    with TraceWriter(path) as trace:
        trace.declare("CoreUObject", "BeginSnapshot", [("Cycle", UINT64), ("ObjectArrayNum", UINT32)])
        trace.declare("CoreUObject", "EndSnapshot", [("Cycle", UINT64), ("MetricsCollectionId", UINT32)])
        trace.declare("CoreUObject", "ObjectSpec", object_spec)
        trace.declare("CoreUObject", "ResourceSizeExtraSpec", sizes)
        trace.declare("CoreUObject", "TotalResourceSizeExtraSpec", sizes)
        trace.declare("CoreUObject", "FieldExtraSpec", [("Id", UINT32)])
        trace.declare("CoreUObject", "StructExtraSpec", [("Id", UINT32), ("SuperId", UINT32),
                                                          ("InheritanceSuperId", UINT32), ("StructureSize", INT32)])
        trace.declare("CoreUObject", "ClassExtraSpec", [("Id", UINT32)])
        trace.declare("CoreUObject", "PackageExtraSpec", [("Id", UINT32), ("PackageId", UINT64),
                                                           ("LocalFullPath", WIDE_STRING),
                                                           ("SourcePackageName", WIDE_STRING)])
        trace.event("CoreUObject", "BeginSnapshot", Cycle=trace.cycle(1.0), ObjectArrayNum=31)
        # (id, class id, outer id, name, system bytes, video bytes, traced system bytes, traced video bytes), in walk
        # order (ascending id), as each object's extra events follow its ObjectSpec.
        objects = [(class_id, 0, 5, name, 0, 0, None, None)
                   for class_id, name in enumerate(("Class", "Function", "Struct", "Field", "Package"))]
        objects += [(5, 4, no_outer, "/Script/CoreUObject", 0, 0, None, None),
                    (7, 3, 8, "SynthSub", 20, 0, 25, 7),
                    (8, 3, 20, "SynthAsset", 10, 100, 235, 107),
                    (10, 2, 15, "SynthOrphan", 50, 5, 57, 5),
                    (11, 2, 10, "SynthOrphanChild", 7, 0, 7, 0),
                    (20, 4, no_outer, "/Game/Synth", 1, 0, None, None),
                    (30, 1, 7, "SynthLeaf", 5, 7, 5, 7)]
        for object_id, class_id, outer_id, name, system, video, traced_system, traced_video in objects:
            trace.event("CoreUObject", "ObjectSpec", Id=object_id, ClassId=class_id, OuterId=outer_id, NameAnsi=name)
            if system or video:
                trace.event("CoreUObject", "ResourceSizeExtraSpec", Id=object_id, SystemMemoryBytes=system,
                            VideoMemoryBytes=video)
            if traced_totals and traced_system is not None:
                trace.event("CoreUObject", "TotalResourceSizeExtraSpec", Id=object_id,
                            SystemMemoryBytes=traced_system, VideoMemoryBytes=traced_video)
            if object_id < 5:
                trace.event("CoreUObject", "FieldExtraSpec", Id=object_id)
                trace.event("CoreUObject", "StructExtraSpec", Id=object_id, SuperId=no_outer,
                            InheritanceSuperId=no_outer)
                trace.event("CoreUObject", "ClassExtraSpec", Id=object_id)
            elif class_id == 4:
                trace.event("CoreUObject", "PackageExtraSpec", Id=object_id, LocalFullPath=name)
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


def write_net_replication_trace(path):
    """Two outgoing packets of one connection, in game frames 0 and 1. The first holds object SynthPawn (level 0) with
    properties Health (40 bits) and Ammo (80 bits) under SynthPawn_State, and RPC ServerFire (200 bits) with its
    RPCSize, FunctionLocator and FunctionParams. Frame 0 also has the Iris type stats of category SynthPawns and the
    poll count of Health; the second packet starts frame 1, which stores frame 0."""
    with TraceWriter(path) as trace:
        trace.declare("Misc", "BeginFrame", [("Cycle", UINT64), ("FrameType", UINT8)])
        trace.declare("Misc", "EndFrame", [("Cycle", UINT64), ("FrameType", UINT8)])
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
        trace.declare("NetTrace", "NetTypeStatsEvent", [("EngineFrameNumber", UINT64), ("NameId", UINT32),
                                                        ("PollCount", UINT32), ("PollWasteCount", UINT32),
                                                        ("WriteCount", UINT32), ("WriteWasteCount", UINT32),
                                                        ("WriteBits", UINT32), ("WriteWasteBits", UINT32),
                                                        ("GameInstanceId", UINT8)])
        trace.declare("NetTrace", "NetPropertyStatsEvent", [("Timestamp", UINT64), ("TypeNameId", UINT32),
                                                            ("StateNameId", UINT32), ("PropertyNameId", UINT32),
                                                            ("PollCount", UINT64), ("GameInstanceId", UINT8)])
        trace.event("Misc", "BeginFrame", Cycle=trace.cycle(0.05), FrameType=0)
        trace.event("NetTrace", "InitEvent", Timestamp=trace.cycle(0.1), NetTraceVersion=6, NetTraceReporterVersion=1)
        names = ("SynthPawn", "SynthPawn_State", "Health", "Ammo", "ServerFire", "RPCSize", "FunctionLocator",
                 "FunctionParams", "SynthPawns")
        for name_id, name in enumerate(names, 1):
            trace.event("NetTrace", "NameEvent", NameId=name_id, Name=name)
        trace.event("NetTrace", "ConnectionCreatedEvent", GameInstanceId=1, ConnectionId=1)
        trace.event("NetTrace", "ObjectCreatedEvent", TypeId=1, ObjectId=7, NameId=1, GameInstanceId=1)
        trace.event("NetTrace", "PacketContentEvent", ConnectionId=1, GameInstanceId=1, PacketType=0,
                    Data=content_events([(0, 0, 7, 0, 500), (1, 1, 2, 10, 200), (2, 1, 3, 20, 60), (2, 1, 4, 60, 140),
                                         (1, 1, 5, 200, 400), (2, 1, 6, 202, 216), (2, 1, 7, 216, 230),
                                         (2, 1, 8, 230, 400)]))
        trace.event("NetTrace", "PacketEvent", Timestamp=trace.cycle(1.0), PacketBits=500, SequenceNumber=1,
                    GameInstanceId=1, ConnectionId=1, PacketType=0)
        trace.event("NetTrace", "NetTypeStatsEvent", EngineFrameNumber=0, NameId=9, PollCount=10, PollWasteCount=4,
                    WriteCount=6, WriteWasteCount=2, WriteBits=800, WriteWasteBits=200, GameInstanceId=1)
        trace.event("NetTrace", "NetPropertyStatsEvent", Timestamp=trace.cycle(1.2), TypeNameId=9, StateNameId=2,
                    PropertyNameId=3, PollCount=9, GameInstanceId=1)
        trace.event("Misc", "EndFrame", Cycle=trace.cycle(1.5), FrameType=0)
        trace.event("Misc", "BeginFrame", Cycle=trace.cycle(1.5), FrameType=0)
        trace.event("NetTrace", "PacketEvent", Timestamp=trace.cycle(2.0), PacketBits=8, SequenceNumber=2,
                    GameInstanceId=1, ConnectionId=1, PacketType=0)
        trace.event("Misc", "EndFrame", Cycle=trace.cycle(2.5), FrameType=0)


def write_gpu_queue_trace(path, command_line, orphan_end=False, frame_zero_work=False):
    """The GPU data of a -nullrhi run: the null RHI declares one graphics queue, GPU0-Graphics0, and sends only its frame
    boundaries, no GPU work, wait or breadcrumb. The session's command line is command_line. With orphan_end, the trace
    starts inside a GpuWork scope: an end without its begin, which TraceServices' analyzer drops. With frame_zero_work,
    the boundaries start at 0, the engine's first frame, as in a trace from the engine's start: a GpuWork interval
    before the first boundary, and a GpuWait and a GpuWork interval after it, all in GPU frame 0."""
    with TraceWriter(path) as trace:
        trace.declare("Diagnostics", "Session2", SESSION2, important=True)
        trace.event("Diagnostics", "Session2", ConfigurationType=3, TargetType=1, Platform="Win64", AppName="SynthGame",
                    ProjectName="Synth", CommandLine=command_line)
        trace.declare("GpuProfiler", "Init", [("Version", UINT8)], important=True)
        trace.declare("GpuProfiler", "QueueSpec", GPU_QUEUE_SPEC, important=True)
        trace.declare("GpuProfiler", "EventFrameBoundary", GPU_FRAME_BOUNDARY)
        trace.event("GpuProfiler", "Init", Version=2)
        # The queue id holds the type (Graphics is 0), the GPU and the index: 0 is GPU0-Graphics0.
        trace.event("GpuProfiler", "QueueSpec", QueueId=0, TypeString="Graphics")
        trace.declare("GpuProfiler", "EventBeginWork", GPU_BEGIN_WORK)
        trace.declare("GpuProfiler", "EventEndWork", GPU_END_WORK)
        trace.declare("GpuProfiler", "EventWait", GPU_WAIT)

        def work(start, end):
            trace.event("GpuProfiler", "EventBeginWork", QueueId=0, GPUTimestampTOP=trace.cycle(start),
                        CPUTimestamp=trace.cycle(start))
            trace.event("GpuProfiler", "EventEndWork", QueueId=0, GPUTimestampBOP=trace.cycle(end))

        if orphan_end:
            trace.event("GpuProfiler", "EventEndWork", QueueId=0, GPUTimestampBOP=trace.cycle(0.010))
        if frame_zero_work:
            work(0.010, 0.012)
            trace.event("GpuProfiler", "EventFrameBoundary", QueueId=0, FrameNumber=0)
            trace.event("GpuProfiler", "EventWait", QueueId=0, StartTime=trace.cycle(0.012),
                        EndTime=trace.cycle(0.013))
            work(0.013, 0.015)
        for frame in range(1, 11):
            trace.event("GpuProfiler", "EventFrameBoundary", QueueId=0, FrameNumber=frame)


def write_gpu_queue_spec_trace(path, spec):
    """A GpuWork interval with no QueueSpec before it. With spec "late", on queue 0, GPU0-Graphics0, whose QueueSpec
    comes after GPU_QUEUE_SPEC_PADDING frame boundaries; with "other", on queue 1, which the trace never declares, next
    to queue 0 without GPU scopes; with "frame_zero", the same next to a GpuWork interval of queue 0 in its GPU frame 0,
    before its first frame boundary; with "none", on queue 1 of a trace without any QueueSpec."""
    with TraceWriter(path) as trace:
        trace.declare("GpuProfiler", "Init", [("Version", UINT8)], important=True)
        trace.declare("GpuProfiler", "QueueSpec", GPU_QUEUE_SPEC, important=True)
        trace.declare("GpuProfiler", "EventFrameBoundary", GPU_FRAME_BOUNDARY)
        trace.declare("GpuProfiler", "EventBeginWork", GPU_BEGIN_WORK)
        trace.declare("GpuProfiler", "EventEndWork", GPU_END_WORK)
        trace.event("GpuProfiler", "Init", Version=2)
        if spec in ("other", "frame_zero"):
            trace.event("GpuProfiler", "QueueSpec", QueueId=0, TypeString="Graphics")
        if spec == "frame_zero":
            trace.event("GpuProfiler", "EventBeginWork", QueueId=0, GPUTimestampTOP=trace.cycle(0.005),
                        CPUTimestamp=trace.cycle(0.005))
            trace.event("GpuProfiler", "EventEndWork", QueueId=0, GPUTimestampBOP=trace.cycle(0.007))
        queue = 0 if spec == "late" else 1
        trace.event("GpuProfiler", "EventFrameBoundary", QueueId=queue, FrameNumber=1)
        trace.event("GpuProfiler", "EventBeginWork", QueueId=queue, GPUTimestampTOP=trace.cycle(0.010),
                    CPUTimestamp=trace.cycle(0.010))
        trace.event("GpuProfiler", "EventEndWork", QueueId=queue, GPUTimestampBOP=trace.cycle(0.012))
        if spec == "late":
            for _ in range(GPU_QUEUE_SPEC_PADDING):
                trace.event("GpuProfiler", "EventFrameBoundary", QueueId=0, FrameNumber=1)
            trace.event("GpuProfiler", "QueueSpec", QueueId=0, TypeString="Graphics")
        for frame in range(2, 5):
            trace.event("GpuProfiler", "EventFrameBoundary", QueueId=0, FrameNumber=frame)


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


def check_samples(answer, name, times, values):
    """answer is the counter of that exact name with exactly those values, at those times (to the nanosecond)."""
    got = answer.get("times") if isinstance(answer, dict) else None
    got_times = [round(t, 9) for t in got] if isinstance(got, list) else got
    check(isinstance(answer, dict) and answer.get("name") == name and answer.get("values") == values
          and got_times == times, f"{name}: values {values} at {times} ({str(answer)[:300]})")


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
object_snapshot_trace = os.path.join(state, "synthetic_object_snapshot.utrace")
object_snapshot_quick_trace = os.path.join(state, "synthetic_object_snapshot_quick.utrace")
csv_frames_trace = os.path.join(state, "synthetic_csv_frames.utrace")
net_trace = os.path.join(state, "synthetic_net.utrace")
ops_trace = os.path.join(state, "synthetic_ops.utrace")
net_replication_trace = os.path.join(state, "synthetic_net_replication.utrace")
# The same GPU data, from a -nullrhi run, from a run without it, and with an end without its begin: (trace, its run,
# its command line, -nullrhi, an orphan end).
gpu_traces = ((os.path.join(state, "synthetic_gpu_nullrhi.utrace"), "a -nullrhi run",
               " -trace=default -nullrhi -unattended", True, False),
              (os.path.join(state, "synthetic_gpu_queue.utrace"), "a run without -nullrhi",
               " -trace=default -unattended", False, False),
              (os.path.join(state, "synthetic_gpu_orphan_end.utrace"), "a trace that starts inside a GpuWork scope",
               " -trace=default -unattended", False, True))
gpu_frame_zero_trace = os.path.join(state, "synthetic_gpu_frame_zero.utrace")
# GPU work the analyzer drops, as its queue has no QueueSpec yet: (trace, the case, the end of the warning, the
# QueueSpec: "late", "other", "frame_zero" or "none", as in write_gpu_queue_spec_trace).
gpu_queue_spec_traces = ((os.path.join(state, "synthetic_gpu_late_queue_spec.utrace"), "before their queue's QueueSpec",
                          "they came before their queue was declared (GPU0-Graphics0: 2)", "late"),
                         (os.path.join(state, "synthetic_gpu_undeclared_queue.utrace"), "on a queue without a QueueSpec",
                          "their queue is not declared in the trace (queue id 1: 2)", "other"),
                         (os.path.join(state, "synthetic_gpu_undeclared_queue_frame_zero.utrace"),
                          "on a queue without a QueueSpec, next to work only in GPU frame 0",
                          "their queue is not declared in the trace (queue id 1: 2)", "frame_zero"),
                         (os.path.join(state, "synthetic_gpu_no_queue_spec.utrace"), "in a trace without any QueueSpec",
                          "their queue is not declared in the trace (queue id 1: 2)", "none"))
write_main_trace(main_trace)
write_many_counters_trace(many_trace)
write_snapshot_trace(snapshot_trace)
write_object_snapshot_trace(object_snapshot_trace, traced_totals=True)
write_object_snapshot_trace(object_snapshot_quick_trace, traced_totals=False)
write_csv_frames_trace(csv_frames_trace)
write_net_trace(net_trace)
write_ops_trace(ops_trace)
write_net_replication_trace(net_replication_trace)
for gpu_trace, _, command_line, _, orphan_end in gpu_traces:
    write_gpu_queue_trace(gpu_trace, command_line, orphan_end=orphan_end)
write_gpu_queue_trace(gpu_frame_zero_trace, " -trace=default -unattended", frame_zero_work=True)
for gpu_trace, _, _, spec in gpu_queue_spec_traces:
    write_gpu_queue_spec_trace(gpu_trace, spec)
info(f"traces written: {os.path.getsize(main_trace)}, {os.path.getsize(many_trace)}, "
     f"{os.path.getsize(snapshot_trace)}, {os.path.getsize(csv_frames_trace)}, {os.path.getsize(net_trace)}, "
     f"{os.path.getsize(ops_trace)}, "
     f"{', '.join(str(os.path.getsize(trace[0])) for trace in gpu_traces)}, {os.path.getsize(gpu_frame_zero_trace)}, "
     f"{', '.join(str(os.path.getsize(trace[0])) for trace in gpu_queue_spec_traces)} bytes")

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

# Each object's inclusive size is its own plus its inners'. SynthOrphan's outer is missing, so it is a root. The traced
# totals match the inclusive sizes except SynthAsset's, which holds 200 bytes of an inner the walk skipped.
section("object snapshot: inclusive sizes, an object whose outer is missing, and traced totals compared with them")
need(open_trace(p, next(rids), object_snapshot_trace, include_objects=True),
     "the object snapshot trace loads with include_objects")
overview = call(p, next(rids), "trace-objects", "trace_object_overview", {})
overview = overview if isinstance(overview, dict) else {}
check(overview.get("has_total_memory_sizes") is True and overview.get("has_traced_total_memory_sizes") is True,
      f"inclusive sizes and traced totals ({str(overview)[:200]})")
check(overview.get("total_system_memory_bytes") == 93 and overview.get("total_video_memory_bytes") == 112,
      f"exclusive sums of 93 and 112 bytes ({overview.get('total_system_memory_bytes')}, "
      f"{overview.get('total_video_memory_bytes')})")
check(overview.get("outer_missing_object_count") == 1 and overview.get("outer_missing_system_bytes") == 57
      and overview.get("outer_missing_video_bytes") == 5,
      f"one object misses its outer: 57 and 5 bytes, its inner included ({str(overview)[:300]})")
checks = overview.get("totals_check")
first = checks[0] if isinstance(checks, list) and len(checks) == 1 and isinstance(checks[0], dict) else {}
check(first.get("snapshot_id") == 0 and first.get("compared_object_count") == 5
      and first.get("different_object_count") == 1 and first.get("traced_above_bytes") == 200
      and first.get("inclusive_above_bytes") == 0 and first.get("outer_missing_traced_bytes") == 62,
      f"totals_check: snapshot 0, 5 objects compared, one 200 bytes above, 62 outer-missing traced bytes "
      f"({str(checks)[:300]})")
classes = first.get("classes")
check(isinstance(classes, list) and len(classes) == 1 and classes[0].get("class_name") == "Field"
      and classes[0].get("compared_object_count") == 2 and classes[0].get("different_object_count") == 1
      and classes[0].get("traced_above_bytes") == 200 and classes[0].get("inclusive_above_bytes") == 0
      and classes[0].get("largest_differences")
      == [{"name": "SynthAsset", "system_difference_bytes": 200, "video_difference_bytes": 0}],
      f"totals_check: the difference is on SynthAsset, of class Field ({str(classes)[:300]})")
instances = call(p, next(rids), "trace-objects", "trace_object_instances", {"top_n": 0})
rows = {row.get("name"): row for row in instances.get("objects", [])} if isinstance(instances, dict) else {}
for name, system, video in (("SynthAsset", 35, 107), ("SynthSub", 25, 7), ("SynthLeaf", 5, 7),
                            ("SynthOrphan", 57, 5), ("/Game/Synth", 36, 107)):
    row = rows.get(name, {})
    check(row.get("inclusive_system_bytes") == system and row.get("inclusive_video_bytes") == video,
          f"trace_object_instances: {name} has inclusive sizes of {system} and {video} bytes ({str(row)[:200]})")

section("object snapshot without traced totals: inclusive sizes, and no totals_check")
need(open_trace(p, next(rids), object_snapshot_quick_trace, include_objects=True),
     "the object snapshot trace without traced totals loads with include_objects")
overview = call(p, next(rids), "trace-objects", "trace_object_overview", {})
overview = overview if isinstance(overview, dict) else {}
check(overview.get("has_total_memory_sizes") is True and overview.get("has_traced_total_memory_sizes") is False
      and "totals_check" not in overview,
      f"inclusive sizes, no traced totals and no totals_check ({str(overview)[:300]})")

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

section("net: trace_net_replication_breakdown groups property bits by object type and RPC bits by their target")
need(open_trace(p, next(rids), net_replication_trace, include_net=True), "the net replication trace loads with include_net")
breakdown = call(p, next(rids), "trace-net", "trace_net_replication_breakdown", {})


def owners(group):
    return ([(o.get("name"), [(m.get("name"), m.get("total_bytes")) for m in o.get("members", [])])
             for o in breakdown.get(group, [])] if isinstance(breakdown, dict) else None)


check(owners("object_types") == [("SynthPawn", [("Ammo", 10.0), ("Health", 5.0)])],
      f"object_types: SynthPawn with Ammo (10 bytes) and Health (5 bytes) ({str(breakdown)[:300]})")
check(owners("rpcs") == [("SynthPawn", [("ServerFire", 25.0)])], "rpcs: SynthPawn with ServerFire (25 bytes)")
check(breakdown.get("property_bytes") == 15.0 and breakdown.get("rpc_bytes") == 25.0,
      f"property_bytes 15 and rpc_bytes 25 ({breakdown.get('property_bytes')}, {breakdown.get('rpc_bytes')})")
filtered = call(p, next(rids), "trace-net", "trace_net_replication_breakdown", {"filter": "nothing"})
check(filtered.get("object_types") == [] and filtered.get("rpc_bytes") == 25.0,
      "a filter that matches no type lists none, and keeps the totals")

section("net: trace_net_waste reports the Iris type stats of the frames, with percentages, and a type's property polls")
waste = call(p, next(rids), "trace-net", "trace_net_waste", {"type": "synthpawns"})
waste_types = waste.get("types") if isinstance(waste, dict) else None
expected_type = {"name": "SynthPawns", "poll_count": 10, "poll_waste_count": 4, "write_count": 6,
                 "write_waste_count": 2, "write_bytes": 100, "write_waste_bytes": 25, "poll_waste_pct": 40.0,
                 "send_waste_pct": 33.3, "bandwidth_waste_pct": 25.0}
check(isinstance(waste_types, list) and len(waste_types) == 1 and waste_types[0] == expected_type
      and waste.get("totals", {}).get("poll_count") == 10,
      f"one type, SynthPawns, with its counts and percentages ({str(waste)[:400]})")
check(waste.get("scope") == "all_connections" and waste.get("connection_count") == 1 and waste.get("packet_count") == 2,
      "scope all_connections, over 1 connection and 2 packets")
check(waste.get("properties") == [{"state": "SynthPawn_State", "property": "Health", "poll_count": 9}],
      f"type synthpawns (any case): Health polled 9 times ({waste.get('properties')})")
unknown = call(p, next(rids), "trace-net", "trace_net_waste", {"type": "NoSuchType"})
check(unknown.get("properties") == [] and "properties_note" in unknown, "an unknown type has no properties, and a note")

# The queue is GPU data (has_gpu_data), but with no GPU time in it: each answer says so, with the same text.
for gpu_trace, run, _, nullrhi, _ in gpu_traces:
    section(f"gpu queues without GPU scopes, from {run}: trace_open warns, trace_gpu_overview answers gpu_data empty, "
            f"trace_gpu_queues and trace_gpu_frame_summary give the warning too; it names -nullrhi only for a -nullrhi "
            f"run")
    opened = need(open_trace(p, next(rids), gpu_trace, include_gpu=True), f"the GPU queue trace of {run} loads")
    warnings = opened.get("warnings")
    warning = warnings[0] if isinstance(warnings, list) and len(warnings) == 1 else ""
    check(opened.get("has_gpu_data") is True and "GPU0-Graphics0" in warning
          and "no GPU work, wait or breadcrumb scope" in warning and ("-nullrhi" in warning) == nullrhi,
          f"trace_open: has_gpu_data true, one warning, naming the queue{' and -nullrhi' if nullrhi else ''} "
          f"(has_gpu_data {opened.get('has_gpu_data')}, warnings {warnings})")
    overview = call(p, next(rids), "trace-gpu", "trace_gpu_overview", {})
    capabilities = overview.get("capabilities") if isinstance(overview, dict) else None
    check(isinstance(capabilities, dict) and overview.get("gpu_data") == "empty"
          and [capabilities.get(key) for key in ("gpu_work", "gpu_wait", "breadcrumbs")] == [False, False, False]
          and bool(warning) and overview.get("warnings") == [warning],
          f"trace_gpu_overview: gpu_data empty, no work, wait or breadcrumbs, the trace_open warning "
          f"({str(overview)[:300]})")
    queues = call(p, next(rids), "trace-gpu", "trace_gpu_queues", {})
    rows = queues.get("queues") if isinstance(queues, dict) else None
    check(isinstance(rows, list) and [(row.get("name"), row.get("work_count"), row.get("wait_ms")) for row in rows]
          == [("GPU0-Graphics0", 0, 0)] and bool(warning) and queues.get("warnings") == [warning],
          f"trace_gpu_queues: GPU0-Graphics0 with no work or wait, and the trace_open warning ({str(queues)[:300]})")
    summary = call(p, next(rids), "trace-gpu", "trace_gpu_frame_summary", {"budget_ms": 16.7})
    check(bool(warning) and isinstance(summary, dict) and summary.get("error") == warning,
          f"trace_gpu_frame_summary: the trace_open warning as its error ({str(summary)[:300]})")

# Frame 0 is left out (it is not one whole frame), so work only there leaves no GPU time; but the queue has GPU scopes,
# so the answers must not say it has none.
section("gpu work only in GPU frame 0, before the first frame boundary and after one that ends the engine's frame 0: "
        "trace_open warns that the trace has no GPU times because of it, not that it has no GPU scopes; "
        "trace_gpu_overview answers gpu_data available, trace_gpu_queues and trace_gpu_frame_summary give the warning "
        "too")
opened = need(open_trace(p, next(rids), gpu_frame_zero_trace, include_gpu=True), "the frame-0 GPU trace loads")
warnings = opened.get("warnings")
warning = warnings[0] if isinstance(warnings, list) and len(warnings) == 1 else ""
check(opened.get("has_gpu_data") is True and "3 work and wait intervals are in GPU frame 0" in warning
      and "or before its second when the trace starts with the engine" in warning
      and "no GPU work, wait or breadcrumb" not in warning,
      f"trace_open: has_gpu_data true, one warning, about the 3 intervals in frame 0 (has_gpu_data "
      f"{opened.get('has_gpu_data')}, warnings {warnings})")
overview = call(p, next(rids), "trace-gpu", "trace_gpu_overview", {})
capabilities = overview.get("capabilities") if isinstance(overview, dict) else None
check(isinstance(capabilities, dict) and overview.get("gpu_data") == "available"
      and [capabilities.get(key) for key in ("gpu_work", "gpu_wait", "breadcrumbs")] == [False, False, False]
      and bool(warning) and overview.get("warnings") == [warning],
      f"trace_gpu_overview: gpu_data available, no work, wait or breadcrumbs kept, the trace_open warning "
      f"({str(overview)[:300]})")
queues = call(p, next(rids), "trace-gpu", "trace_gpu_queues", {})
rows = queues.get("queues") if isinstance(queues, dict) else None
check(isinstance(rows, list) and [(row.get("name"), row.get("work_count"), row.get("wait_ms")) for row in rows]
      == [("GPU0-Graphics0", 0, 0)] and bool(warning) and queues.get("warnings") == [warning],
      f"trace_gpu_queues: GPU0-Graphics0 with no work or wait, and the trace_open warning ({str(queues)[:300]})")
summary = call(p, next(rids), "trace-gpu", "trace_gpu_frame_summary", {"budget_ms": 16.7})
check(bool(warning) and isinstance(summary, dict) and summary.get("error") == warning,
      f"trace_gpu_frame_summary: the trace_open warning as its error ({str(summary)[:300]})")

# The analyzer drops the GPU scopes of a queue it has no QueueSpec for (it gets no timeline for them); they are GPU
# scopes all the same, so the answers must not say the trace has none. No interval is kept, so a second warning says
# the trace has no GPU times, and does not blame frame 0 alone when it holds some. With no QueueSpec at all, the trace
# has no GPU queue: the overview answers gpu_data none, and the warnings come after the no-GPU-data one.
for gpu_trace, case, expected, spec in gpu_queue_spec_traces:
    has_queues = spec != "none"
    gpu_data = "available" if has_queues else "none"
    section(f"gpu scopes {case}: trace_open warns that they were dropped and that no interval was kept, not that the "
            f"trace has no GPU scopes; trace_gpu_overview answers gpu_data {gpu_data}, with the warnings"
            f"{'; trace_gpu_queues gives them too, and trace_gpu_frame_summary as its error' if has_queues else ''}")
    opened = need(open_trace(p, next(rids), gpu_trace, include_gpu=True), f"the GPU trace with work {case} loads")
    warnings = opened.get("warnings")
    dropped, no_kept = warnings if isinstance(warnings, list) and len(warnings) == 2 else ("", "")
    hint = " (its QueueSpec must be past the first 4 MiB the analysis engine reads)" if spec == "late" else ""
    check(opened.get("has_gpu_data") is has_queues
          and f"2 work, wait and breadcrumb begin and end events were dropped: {expected}" in dropped,
          f"trace_open: has_gpu_data {str(has_queues).lower()}, two warnings, the first that the 2 events were dropped: "
          f"{expected}{hint} (has_gpu_data {opened.get('has_gpu_data')}, warnings {warnings})")
    frame_zero = "1 work and wait intervals are in GPU frame 0" if spec == "frame_zero" else ""
    check(no_kept.startswith("GPU: the trace has no GPU times: no GPU work or wait interval was kept")
          and "GPU events were dropped while loading, as the GPU warnings before this one say" in no_kept
          and "all its" not in no_kept and (frame_zero in no_kept if frame_zero else "frame 0" not in no_kept),
          f"trace_open: the second warning, that no interval was kept and events were dropped"
          f"{', with the 1 interval in frame 0' if frame_zero else ''}, not that all are in frame 0 ({no_kept})")
    overview = call(p, next(rids), "trace-gpu", "trace_gpu_overview", {})
    got = overview.get("warnings") if isinstance(overview, dict) else None
    leading = [] if has_queues else ["This trace contains no GPU data."]
    check(isinstance(got, list) and overview.get("gpu_data") == gpu_data and bool(no_kept)
          and (has_queues or set(overview) == {"gpu_data", "warnings"})
          and len(got) == len(leading) + 2 and all(str(text).startswith(start) for text, start in zip(got, leading))
          and got[len(leading):] == warnings,
          f"trace_gpu_overview: gpu_data {gpu_data}, "
          f"{'the trace_open warnings' if has_queues else 'only the no-GPU-data warning, then the trace_open ones'} "
          f"({str(overview)[:400]})")
    if has_queues:
        queues = call(p, next(rids), "trace-gpu", "trace_gpu_queues", {})
        check(isinstance(queues, dict) and bool(no_kept) and queues.get("warnings") == warnings,
              f"trace_gpu_queues: the trace_open warnings ({str(queues)[:400]})")
        summary = call(p, next(rids), "trace-gpu", "trace_gpu_frame_summary", {"budget_ms": 16.7})
        check(isinstance(summary, dict) and bool(no_kept) and summary.get("error") == " ".join(warnings),
              f"trace_gpu_frame_summary: the trace_open warnings, joined, as its error ({str(summary)[:400]})")

section("stats ops: Increment, Decrement and Add change a Stats counter's value and Set replaces it, as Insights "
        "applies them: in time order, whatever order their batches come in, and an integer value as an int64")
need(open_trace(p, next(rids), ops_trace), "the synthetic ops trace loads")
check_values(counter_values(p, next(rids), "SynthOpsInt"), "SynthOpsInt", [10, 11, 16, 15, -5])
check_values(counter_values(p, next(rids), "SynthOpsFloat"), "SynthOpsFloat", [1.5, 3.75, 0.5])
check_samples(counter_values(p, next(rids), "SynthOpsOrder"), "SynthOpsOrder", [1.0, 1.1, 1.2], [10, 15, 16])
big = counter_values(p, next(rids), "SynthOpsBig")
big_values = big.get("values") if isinstance(big, dict) else None
check(isinstance(big_values, list) and len(big_values) == 2 and big_values[-1] == 1,
      f"SynthOpsBig: an integer stat keeps its value past 2^53: 2^53 + 1, then -2^53, gives 1 ({str(big)[:200]})")

section("stats reset every frame: a counter the runtime clears every frame starts each game frame at 0, not each rendering frame")
check_samples(counter_values(p, next(rids), "SynthOpsPerFrame"), "SynthOpsPerFrame", [2.1, 2.2, 2.6, 3.0, 3.1, 4.0],
              [1, 5, 6, 0, 1, 0])
check_samples(counter_values(p, next(rids), "SynthOpsLate"), "SynthOpsLate", [2.1, 2.3, 3.0, 3.1, 4.0], [1, 2, 0, 3, 0])
check_samples(counter_values(p, next(rids), "SynthOpsLateSpec"), "SynthOpsLateSpec", [2.1, 3.0, 3.1, 4.0], [1, 0, 1, 0])

section("calltree roots: the first timer (id 0) is no root, and a root scope is no callee of it")


def calltree(name):
    """trace_timing_calltree of a timer, both directions: (caller names, callee names), each sorted."""
    tree = call(p, next(rids), "trace-cpu", "trace_timing_calltree", {"timer_name": name, "direction": "both"})
    tree = tree if isinstance(tree, dict) else {}
    return (sorted(c.get("name") for c in tree.get("callers", [])),
            sorted(c.get("name") for c in tree.get("callees", [])), str(tree)[:300])


callers, callees, answer = calltree("SynthAlpha")
check(callers == ["<root>"] and callees == ["SynthBeta"],
      f"SynthAlpha, timer 0: called from the root, calls SynthBeta only, not itself or SynthGamma ({answer})")
callers, callees, answer = calltree("SynthBeta")
check(callers == ["SynthAlpha"] and callees == [], f"SynthBeta: called from SynthAlpha, not from the root ({answer})")
callers, callees, answer = calltree("SynthGamma")
check(callers == ["<root>"] and callees == [], f"SynthGamma: called from the root ({answer})")
p.close()
result = run_exe([EXE, csv_frames_trace, "-logger=CsvFrames"], timeout=120)
records = [(o.get("time_s"), o.get("csv_frame")) for o in json_lines(result.stdout)[0]
           if o.get("type") == "csv_frame_number"]
check(result.returncode == 0 and records == [(1.0, 7), (2.0, 8)],
      f"-logger=CsvFrames: the same two records, in time order (exit {result.returncode}, {records})")

report()
