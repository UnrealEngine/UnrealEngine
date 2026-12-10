// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Diagnostics.Metrics;
using EpicGames.Core;
using EpicGames.Horde.Storage;

namespace HordeServer.Storage
{
	/// <summary>
	/// Source of an entry published to a namespace's GC check queue
	/// </summary>
	internal enum GcQueueSource
	{
		/// <summary>New blobs whose grace period has elapsed</summary>
		Ingestion,
		/// <summary>Children of a deleted blob</summary>
		Cascade,
		/// <summary>Targets displaced by a ref or alias mutation</summary>
		Mutation,
		/// <summary>Blobs deferred while the namespace was paused</summary>
		Requeue,
		/// <summary>Candidates admitted by a GC repair run</summary>
		Repair,
	}

	/// <summary>
	/// Shared GC state, read by one instance at a time and reported through gauges
	/// </summary>
	internal sealed record GcMetricsSnapshot(DateTime TimeUtc, IReadOnlyDictionary<NamespaceId, long> QueueDepths, double? IngestionLagSecs, long QueueLimit, GcRepairRunStatus? RepairStatus, int? RepairQueueCeiling, double? RepairProgress);

	/// <summary>
	/// OpenTelemetry instruments for storage garbage collection. Counters are recorded by the instance doing the work. Gauges come from a
	/// snapshot taken by one instance at a time and are only reported while it is recent; several instances may report, so aggregate them with max.
	/// Datadog lowercases tag values, so enum names are used as they are.
	/// </summary>
	sealed class GcMetrics
	{
		/// <summary>
		/// How long a snapshot is reported after it was taken: one and a half times the snapshot ticker interval
		/// </summary>
		public static TimeSpan SnapshotLifetime { get; } = TimeSpan.FromSeconds(90.0);

		static readonly string[] s_enqueueOperations = ["publish", "defer", "requeue", "child_cascade", "post_commit_handoff"];
		static readonly string[] s_repairThrottleReasons = ["Queue", "TotalRate", "Capacity"];

		readonly IClock _clock;
		readonly ConcurrentDictionary<NamespaceId, bool> _initializedNamespaces = new ConcurrentDictionary<NamespaceId, bool>();
		GcMetricsSnapshot? _snapshot;

		readonly Counter<long> _blobsDeleted;
		readonly Counter<long> _bytesFreed;
		readonly Counter<long> _blobsIngested;
		readonly Counter<long> _objectDeleteFailures;
		readonly Counter<long> _enqueueFailures;
		readonly Counter<long> _refsExpired;
		readonly Counter<long> _tickThrottleEvents;
		readonly Counter<double> _ingestionBlockedTime;
		readonly Counter<long> _queuePublished;
		readonly Counter<long> _queueChecked;
		readonly Counter<long> _queueRemoved;
		readonly Counter<long> _sweepErrors;
		readonly Histogram<double> _reachabilityCheckDuration;
		readonly Histogram<double> _batchPhaseDuration;
		readonly Histogram<double> _sweepDuration;
		readonly Counter<long> _repairThrottled;
		readonly Counter<long> _repairPages;
		readonly Counter<long> _repairExamined;
		readonly Counter<long> _repairEnqueued;
		readonly Counter<long> _repairEnqueuedBytes;

		/// <summary>
		/// Constructor
		/// </summary>
		public GcMetrics(Meter meter, IClock clock)
		{
			_clock = clock;

			_blobsDeleted = meter.CreateCounter<long>("horde.gc.blobs.deleted", description: "Blobs deleted by GC.");
			_bytesFreed = meter.CreateCounter<long>("horde.gc.bytes.freed", unit: "By", description: "Size of blobs deleted by GC. Unmeasured blobs count as zero.");
			_blobsIngested = meter.CreateCounter<long>("horde.gc.blobs.ingested", description: "Blobs ingested for GC after their grace period.");
			_objectDeleteFailures = meter.CreateCounter<long>("horde.gc.object.delete.failures", description: "Objects GC failed to delete.");
			_enqueueFailures = meter.CreateCounter<long>("horde.gc.enqueue.failures", description: "Failed GC queue operations, by operation.");
			_refsExpired = meter.CreateCounter<long>("horde.gc.refs.expired", description: "Expired refs removed.");
			_tickThrottleEvents = meter.CreateCounter<long>("horde.gc.tick.throttle.events", description: "Ingestion polls that found a queue above the GC queue limit.");
			_ingestionBlockedTime = meter.CreateCounter<double>("horde.gc.ingestion.blocked.time", unit: "s", description: "Time ingestion waited for a queue to drop below the GC queue limit.");
			_queuePublished = meter.CreateCounter<long>("horde.gc.queue.published", description: "Entries published to a GC queue, by source and kind (new or republished).");
			_queueChecked = meter.CreateCounter<long>("horde.gc.queue.checked", description: "Completed reachability checks, by result.");
			_queueRemoved = meter.CreateCounter<long>("horde.gc.queue.removed", description: "Entries removed from a GC queue after their check.");
			_sweepErrors = meter.CreateCounter<long>("horde.gc.sweep.errors", description: "Failed GC sweeps.");
			_reachabilityCheckDuration = meter.CreateHistogram<double>("horde.gc.reachability.check.duration", unit: "ms", description: "Reachability check duration. Batches are divided evenly between entries.");
			_batchPhaseDuration = meter.CreateHistogram<double>("horde.gc.batch.phase.duration", unit: "s", description: "Duration of each phase of a GC batch.");
			_sweepDuration = meter.CreateHistogram<double>("horde.gc.sweep.duration", unit: "s", description: "GC sweep duration, by outcome.");
			_repairThrottled = meter.CreateCounter<long>("horde.gc.repair.admission.throttled", description: "GC repair batches refused admission, by reason.");
			_repairPages = meter.CreateCounter<long>("horde.gc.repair.pages", description: "GC repair pages, by outcome.");
			_repairExamined = meter.CreateCounter<long>("horde.gc.repair.examined", description: "Blob documents examined by GC repair.");
			_repairEnqueued = meter.CreateCounter<long>("horde.gc.repair.enqueued", description: "Blobs GC repair admitted to the queue.");
			_repairEnqueuedBytes = meter.CreateCounter<long>("horde.gc.repair.enqueued.bytes", unit: "By", description: "Size of blobs GC repair admitted to the queue.");

			meter.CreateObservableGauge("horde.gc.queue.depth", ObserveQueueDepths, description: "Entries in each GC queue.");
			meter.CreateObservableGauge("horde.gc.queue.limit", () => Observe(x => x.QueueLimit), description: "Configured GC queue limit.");
			meter.CreateObservableGauge("horde.gc.ingestion.lag", () => Observe(x => x.IngestionLagSecs), unit: "s", description: "Age of the newest blob ingested for GC.");
			meter.CreateObservableGauge("horde.gc.repair.queue_ceiling", () => Observe(x => x.RepairQueueCeiling), description: "Queue depth above which the active GC repair run is throttled.");
			meter.CreateObservableGauge("horde.gc.repair.progress", () => Observe(x => x.RepairProgress), description: "Estimated fraction of its range the current GC repair run has scanned.");
			meter.CreateObservableGauge("horde.gc.repair.status", ObserveRepairStatus, description: "1 for the current GC repair run's status, 0 for the others.");

			_repairPages.Add(0, Tag("outcome", "failed"));
			_repairPages.Add(0, Tag("outcome", "stale"));
		}

		static KeyValuePair<string, object?> Tag(string key, object value)
			=> new KeyValuePair<string, object?>(key, value.ToString());

		static KeyValuePair<string, object?> NamespaceTag(NamespaceId namespaceId)
			=> Tag("namespace", namespaceId);

		/// <summary>
		/// Records zero for the series of rare events, so they exist from the start. A consumer computing rates or deltas from cumulative
		/// values needs an earlier point; without one, it loses the first event of a series that appears later in the process's life.
		/// </summary>
		public void InitializeNamespaces(IEnumerable<NamespaceId> namespaceIds)
		{
			foreach (NamespaceId namespaceId in namespaceIds)
			{
				if (_initializedNamespaces.TryAdd(namespaceId, true))
				{
					_objectDeleteFailures.Add(0, NamespaceTag(namespaceId));
					_sweepErrors.Add(0, NamespaceTag(namespaceId));
					foreach (string operation in s_enqueueOperations)
					{
						_enqueueFailures.Add(0, NamespaceTag(namespaceId), Tag("operation", operation));
					}
					foreach (string reason in s_repairThrottleReasons)
					{
						_repairThrottled.Add(0, NamespaceTag(namespaceId), Tag("reason", reason));
					}
				}
			}
		}

		public void RecordDeleted(NamespaceId namespaceId, long count, long bytes)
		{
			_blobsDeleted.Add(count, NamespaceTag(namespaceId));
			_bytesFreed.Add(bytes, NamespaceTag(namespaceId));
		}

		public void RecordIngested(NamespaceId namespaceId, long count) => _blobsIngested.Add(count, NamespaceTag(namespaceId));
		public void RecordObjectDeleteFailures(NamespaceId namespaceId, long count) => _objectDeleteFailures.Add(count, NamespaceTag(namespaceId));
		public void RecordRefsExpired(NamespaceId namespaceId, long count) => _refsExpired.Add(count, NamespaceTag(namespaceId));
		public void RecordThrottleEvent(NamespaceId namespaceId) => _tickThrottleEvents.Add(1, NamespaceTag(namespaceId));
		public void RecordIngestionBlockedTime(NamespaceId namespaceId, TimeSpan time) => _ingestionBlockedTime.Add(time.TotalSeconds, NamespaceTag(namespaceId));
		public void RecordSweep(NamespaceId namespaceId, string outcome, TimeSpan duration) => _sweepDuration.Record(duration.TotalSeconds, NamespaceTag(namespaceId), Tag("outcome", outcome));
		public void RecordSweepError(NamespaceId namespaceId) => _sweepErrors.Add(1, NamespaceTag(namespaceId));
		public void RecordBatchPhase(NamespaceId namespaceId, string phase, TimeSpan duration) => _batchPhaseDuration.Record(duration.TotalSeconds, NamespaceTag(namespaceId), Tag("phase", phase));
		public void RecordRepairThrottled(NamespaceId namespaceId, object reason) => _repairThrottled.Add(1, NamespaceTag(namespaceId), Tag("reason", reason));
		public void RecordRepairPage(string outcome) => _repairPages.Add(1, Tag("outcome", outcome));

		/// <summary>
		/// Records a failed GC queue operation. Spaces and dashes become underscores, as Datadog would otherwise normalize them.
		/// </summary>
		public void RecordEnqueueFailure(NamespaceId namespaceId, string operation)
			=> _enqueueFailures.Add(1, NamespaceTag(namespaceId), Tag("operation", operation.Replace(' ', '_').Replace('-', '_')));

		public void RecordPublished(NamespaceId namespaceId, GcQueueSource source, long newCount, long republishedCount)
		{
			if (newCount > 0)
			{
				_queuePublished.Add(newCount, NamespaceTag(namespaceId), Tag("source", source), Tag("kind", "new"));
			}
			if (republishedCount > 0)
			{
				_queuePublished.Add(republishedCount, NamespaceTag(namespaceId), Tag("source", source), Tag("kind", "republished"));
			}
		}

		/// <summary>
		/// Records completed reachability checks. Result is deleted, referenced, already_gone or verify_only.
		/// </summary>
		public void RecordChecked(NamespaceId namespaceId, string result, long count = 1)
		{
			if (count > 0)
			{
				_queueChecked.Add(count, NamespaceTag(namespaceId), Tag("result", result));
			}
		}

		public void RecordRemoved(NamespaceId namespaceId, long count)
		{
			if (count > 0)
			{
				_queueRemoved.Add(count, NamespaceTag(namespaceId));
			}
		}

		/// <summary>
		/// Records the duration of reachability checks, once per entry
		/// </summary>
		public void RecordReachabilityCheck(NamespaceId namespaceId, double durationMs, int count = 1)
		{
			for (int idx = 0; idx < count; idx++)
			{
				_reachabilityCheckDuration.Record(durationMs, NamespaceTag(namespaceId));
			}
		}

		public void RecordRepairCheckpoint(NamespaceId namespaceId, long examined, long enqueued, long enqueuedBytes)
		{
			_repairExamined.Add(examined, NamespaceTag(namespaceId));
			_repairEnqueued.Add(enqueued, NamespaceTag(namespaceId));
			_repairEnqueuedBytes.Add(enqueuedBytes, NamespaceTag(namespaceId));
		}

		public void SetSnapshot(GcMetricsSnapshot snapshot) => _snapshot = snapshot;

		GcMetricsSnapshot? GetCurrentSnapshot()
		{
			GcMetricsSnapshot? snapshot = _snapshot;
			return (snapshot != null && _clock.UtcNow - snapshot.TimeUtc <= SnapshotLifetime) ? snapshot : null;
		}

		IEnumerable<Measurement<long>> ObserveQueueDepths()
			=> GetCurrentSnapshot()?.QueueDepths.Select(x => new Measurement<long>(x.Value, NamespaceTag(x.Key))).ToArray() ?? [];

		IEnumerable<Measurement<double>> Observe(Func<GcMetricsSnapshot, double?> selector)
			=> GetCurrentSnapshot() is GcMetricsSnapshot snapshot && selector(snapshot) is double value ? [new Measurement<double>(value)] : [];

		IEnumerable<Measurement<int>> ObserveRepairStatus()
		{
			GcRepairRunStatus? status = GetCurrentSnapshot()?.RepairStatus;
			if (status == null)
			{
				return [];
			}
			return Enum.GetValues<GcRepairRunStatus>().Select(x => new Measurement<int>(x == status ? 1 : 0, Tag("status", x))).ToArray();
		}
	}
}
