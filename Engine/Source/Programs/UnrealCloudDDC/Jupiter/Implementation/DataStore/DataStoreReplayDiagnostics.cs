// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using Microsoft.Extensions.Logging;

namespace Jupiter.DataStore;

internal enum DataStoreReplayStage
{
	Queue, Fence, Enumeration, KeyLock, Admission, Comparison, PayloadWait, ReadAdmission, ReadIo, Publication, Fold, Packing,
}

/// <summary>Per-pass totals. Nested stages overlap; shared read costs describe the operation a caller joined.</summary>
internal sealed class DataStoreReplayDiagnostics
{
	private static readonly Histogram<double> s_stages = DataStoreTelemetry.Meter.CreateHistogram<double>(
		"datastore.replay.stage.duration", "ms", "Per-pass stage totals; admission includes comparison, and payload wait includes shared admission and I/O.");
	private static readonly Counter<long> s_records = DataStoreTelemetry.Meter.CreateCounter<long>(
		"datastore.replay.records", description: "Replay record/comparison totals by result; comparisons may retry a moved payload.");
	private static readonly Counter<long> s_requests = DataStoreTelemetry.Meter.CreateCounter<long>(
		"datastore.replay.requests", description: "Requests represented by replay batches, including coalesced requests.");
	private static readonly Counter<long> s_passes = DataStoreTelemetry.Meter.CreateCounter<long>("datastore.replay.passes");
	private static readonly UpDownCounter<long> s_active = DataStoreTelemetry.Meter.CreateUpDownCounter<long>("datastore.replay.active");
	private static readonly string[] s_stageNames = ["queue", "fence", "enumeration", "key_lock", "admission", "comparison", "payload_wait", "read_admission", "read_io", "publication", "fold", "packing"];
	private readonly long[] _ticks = new long[s_stageNames.Length];
	private readonly TagList _tags;
	private readonly long _started = Stopwatch.GetTimestamp();
	internal long Entries { get; set; }
	internal long Applied { get; set; }
	internal long Comparisons { get; set; }
	internal long FilterMismatches { get; set; }
	internal long ResidentComparisons { get; set; }
	internal long PayloadMatches { get; set; }
	internal long CacheHits { get; set; }
	internal long CacheMisses { get; set; }
	internal long CacheRecheckHits { get; set; }
	internal long SharedReads { get; set; }
	internal long DiskReadResults { get; set; }
	internal long Revalidations { get; set; }
	internal DataStoreSegmentId? StartSegment { get; set; }
	internal DataStoreSegmentId? LastSegment { get; set; }
	internal string Outcome { get; set; } = "error";

	internal DataStoreReplayDiagnostics(TableType table, KeyspaceId keyspace, DataStoreReplayBatch batch)
	{
		_tags = new TagList { { "datastore.table_type", table.ToString() }, { "datastore.keyspace", keyspace.ToString() } };
		_ticks[(int)DataStoreReplayStage.Queue] = _started - batch.QueuedAt;
		s_active.Add(1, _tags);
	}

	internal Timing Measure(DataStoreReplayStage stage) => new(this, stage);
	internal void Add(DataStoreReplayStage stage, long ticks) => _ticks[(int)stage] += ticks;
	internal double Milliseconds(DataStoreReplayStage stage) => _ticks[(int)stage] * 1000.0 / Stopwatch.Frequency;

	internal void Report(ILogger logger, TableType table, KeyspaceId keyspace, string prefix, DataStoreReplayBatch batch)
	{
		s_active.Add(-1, _tags);
		TagList tags = _tags;
		tags.Add("datastore.replay.outcome", Outcome);
		s_passes.Add(1, tags);
		s_requests.Add(batch.Requests, tags);
		for (int i = 0; i < s_stageNames.Length; i++)
		{
			TagList stageTags = tags;
			stageTags.Add("datastore.replay.stage", s_stageNames[i]);
			s_stages.Record(_ticks[i] * 1000.0 / Stopwatch.Frequency, stageTags);
		}
		Count("enumerated", Entries);
		Count("applied", Applied);
		Count("comparison", Comparisons);
		Count("filter_mismatch", FilterMismatches);
		Count("resident_comparison", ResidentComparisons);
		Count("payload_match", PayloadMatches);
		Count("cache_hit", CacheHits);
		Count("cache_miss", CacheMisses);
		Count("cache_recheck_hit", CacheRecheckHits);
		Count("shared_read", SharedReads);
		Count("disk_read_result", DiskReadResults);
		Count("revalidation", Revalidations);
		double elapsedMs = Stopwatch.GetElapsedTime(_started).TotalMilliseconds;
		if (elapsedMs + Milliseconds(DataStoreReplayStage.Queue) >= 100 || Outcome != "success" || batch.Requests > 1)
		{
			logger.LogInformation("Incremental replay {Table} {Keyspace} {Prefix} batch {Generation}: {Outcome}, {Requests} requests, segment {AnnouncedSegment}, replay {StartSegment} through {LastSegment}, {Applied}/{Entries} entries applied in {ElapsedMs} ms; queue {QueueMs}, fence {FenceMs}, enumeration {EnumerationMs}, key lock {KeyLockMs}, admission {AdmissionMs}, comparison {ComparisonMs}, payload wait {PayloadWaitMs}, shared read admission {ReadAdmissionMs}, shared read I/O {ReadIoMs}, publication {PublicationMs}, fold scheduling {FoldMs}, packing {PackingMs} ms; {Comparisons} comparisons, {FilterMismatches} filtered, {ResidentComparisons} resident, {PayloadMatches} matches, {CacheHits} cache hits, {CacheMisses} cache misses, {CacheRecheckHits} cache recheck hits, {SharedReads} joined reads, {DiskReadResults} disk read results, {Revalidations} location retries",
				table, keyspace, prefix, batch.Generation, Outcome, batch.Requests, batch.Segment, StartSegment, LastSegment, Applied, Entries, elapsedMs,
				Milliseconds(DataStoreReplayStage.Queue), Milliseconds(DataStoreReplayStage.Fence), Milliseconds(DataStoreReplayStage.Enumeration), Milliseconds(DataStoreReplayStage.KeyLock),
				Milliseconds(DataStoreReplayStage.Admission), Milliseconds(DataStoreReplayStage.Comparison), Milliseconds(DataStoreReplayStage.PayloadWait),
				Milliseconds(DataStoreReplayStage.ReadAdmission), Milliseconds(DataStoreReplayStage.ReadIo), Milliseconds(DataStoreReplayStage.Publication),
				Milliseconds(DataStoreReplayStage.Fold), Milliseconds(DataStoreReplayStage.Packing), Comparisons, FilterMismatches, ResidentComparisons, PayloadMatches, CacheHits, CacheMisses, CacheRecheckHits, SharedReads, DiskReadResults, Revalidations);
		}

		void Count(string result, long value)
		{
			if (value != 0)
			{
				TagList countTags = tags;
				countTags.Add("datastore.replay.result", result);
				s_records.Add(value, countTags);
			}
		}
	}

	internal readonly struct Timing : IDisposable
	{
		private readonly DataStoreReplayDiagnostics? _diagnostics;
		private readonly DataStoreReplayStage _stage;
		private readonly long _started;
		internal Timing(DataStoreReplayDiagnostics diagnostics, DataStoreReplayStage stage)
		{
			_diagnostics = diagnostics;
			_stage = stage;
			_started = Stopwatch.GetTimestamp();
		}
		public void Dispose() => _diagnostics?.Add(_stage, Stopwatch.GetTimestamp() - _started);
	}
}
