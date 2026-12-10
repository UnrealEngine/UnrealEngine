// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Globalization;
using System.Net.Sockets;
using System.Text;
using EpicGames.Horde.Storage;
using Microsoft.Extensions.Logging;
using MongoDB.Bson;
using MongoDB.Bson.Serialization.Attributes;
using MongoDB.Driver;
using OpenTelemetry.Trace;
using StackExchange.Redis;

namespace HordeServer.Storage
{
	/// <summary>REST input; timestamps are converted to blob IDs and are not persisted.</summary>
#pragma warning disable CS1591 // Data-only request models use self-describing property names.
	public class GcRepairRange
	{
		public string? FromUtc { get; set; }
		public string? ToUtc { get; set; }
		public string? FromBlobId { get; set; }
		public string? ToBlobId { get; set; }
	}

	/// <summary>Inclusive start and exclusive end of an immutable historical range.</summary>
	public sealed record GcRepairResolvedRange(ObjectId StartId, ObjectId EndId);
#pragma warning restore CS1591

	internal sealed record GcRepairCreateOptions(
		GcRepairMode Mode,
		GcRepairReferenceFilter ReferenceFilter,
		GcRepairRange Range,
		IReadOnlyList<NamespaceId>? Namespaces,
		GcRepairTuning? Tuning,
		string? BlobPrefix = null);

	/// <summary>Lost an optimistic update race; discard the uncommitted prefix.</summary>
	public sealed class GcRepairStaleExecutionException : Exception;

	public sealed partial class StorageService
	{
		const int MaxGcRepairAdmissionBatchSize = 1000;
		const int MaxGcRepairReasonLength = 512;
		DateTime _nextGcRepairThrottleLogUtc;
		DateTime _nextGcRepairProgressLogUtc;
		static readonly TimeSpan s_gcRepairQueryTimeout = TimeSpan.FromSeconds(15);
		static readonly TimeSpan s_gcRepairPageBudget = TimeSpan.FromSeconds(60);
		[BsonIgnoreExtraElements]
		sealed class GcRepairBlobRecord
		{
			[BsonId]
			public ObjectId Id { get; set; }
			[BsonElement("ns")]
			public NamespaceId NamespaceId { get; set; }
			[BsonElement("blob")]
			public string Path { get; set; } = String.Empty;
			[BsonElement("shd")]
			public bool Shadow { get; set; }
			[BsonElement("len")]
			public long Length { get; set; }
		}

		sealed record GcRepairEvaluation(GcRepairBlobRecord Blob, GcRepairCounters Counters)
		{
			public bool IsCandidate => Counters.Eligible > 0 && Counters.NamedRefExcluded == 0 && Counters.IncomingImportExcluded == 0;
		}

		sealed class GcRepairBatchDelta
		{
			public GcRepairCounters Counters { get; } = new GcRepairCounters();
			public List<GcRepairBlobRecord> Candidates { get; } = new List<GcRepairBlobRecord>();
		}

		/// <summary>Resolves dates or IDs to a historical range, excluding the watermark and grace period.</summary>
		public async Task<GcRepairResolvedRange> ResolveGcRepairRangeAsync(GcRepairRange range, CancellationToken cancellationToken)
		{
			ArgumentNullException.ThrowIfNull(range);
			bool timestamps = range.FromUtc != null || range.ToUtc != null;
			bool ids = range.FromBlobId != null || range.ToBlobId != null;
			if (timestamps == ids)
			{
				throw new GcRepairValidationException("Specify exactly one timestamp range or ObjectId range.");
			}
			ObjectId limit = await GetGcRepairEndAsync(_clock.UtcNow, cancellationToken);
			ObjectId start;
			ObjectId end;
			if (timestamps)
			{
				if (range.FromUtc == null)
				{
					throw new GcRepairValidationException("fromUtc is required.");
				}
				start = CreateMinimumObjectId(ParseWholeSecondTimestamp(range.FromUtc, "fromUtc"));
				end = range.ToUtc == null ? limit : CreateMinimumObjectId(ParseWholeSecondTimestamp(range.ToUtc, "toUtc"));
			}
			else if (!ObjectId.TryParse(range.FromBlobId, out start) || !ObjectId.TryParse(range.ToBlobId, out end))
			{
				throw new GcRepairValidationException("fromBlobId and toBlobId must both be 24-character hexadecimal ObjectIds.");
			}
			if (start >= end || end > limit)
			{
				throw new GcRepairValidationException($"The range must be nonempty and end at or before {limit}, excluding the live GC watermark and grace period.");
			}
			return new GcRepairResolvedRange(start, end);
		}

		async Task<ObjectId> GetGcRepairEndAsync(DateTime createdAtUtc, CancellationToken cancellationToken)
		{
			using CancellationTokenSource query = CreateQueryCancellation(cancellationToken);
			BsonDocument? state = await _mongoService.Database.GetCollection<BsonDocument>("SingletonsV2")
				.WithReadPreference(ReadPreference.Primary)
				.Find(new BsonDocument("_id", "gc-state"), new FindOptions { MaxTime = s_gcRepairQueryTimeout })
				.FirstOrDefaultAsync(query.Token);
			ObjectId watermark = state == null || state.GetValue("Reset", false).AsBoolean
				? ObjectId.Empty : state.GetValue("LastImportBlobInfoId", ObjectId.Empty).AsObjectId;
			ObjectId grace = CreateMinimumObjectId(createdAtUtc - s_gcGracePeriod);
			return watermark < grace ? watermark : grace;
		}

		internal async Task<GcRepairRunDocument> CreateGcRepairRunAsync(GcRepairCreateOptions options, CancellationToken cancellationToken)
		{
			if (options.Mode is not GcRepairMode.Report and not GcRepairMode.Enqueue || !Enum.IsDefined(options.ReferenceFilter))
			{
				throw new GcRepairValidationException("Mode or reference filter is invalid.");
			}
			List<NamespaceId>? namespaces = options.Namespaces?.Distinct().ToList();
			if (namespaces != null && (namespaces.Count == 0 || namespaces.Count != options.Namespaces!.Count || namespaces.Count > GcRepairRunCollection.MaxNamespaceEntries))
			{
				throw new GcRepairValidationException("namespaces must be nonempty, unique, and within the namespace limit.");
			}
			if (!IsValidGcRepairPrefix(options.BlobPrefix, namespaces))
			{
				throw new GcRepairValidationException("blobPrefix must be a nonempty valid Unicode folder prefix ending in /, at most 1024 UTF-8 bytes, without NULs, and requires exactly one namespace.");
			}
			GcRepairResolvedRange range = await ResolveGcRepairRangeAsync(options.Range, cancellationToken);
			GcRepairRunDocument run = new GcRepairRunDocument
			{
				RunId = ObjectId.GenerateNewId(_clock.UtcNow),
				CreatedAtUtc = _clock.UtcNow,
				UpdatedAtUtc = _clock.UtcNow,
				Mode = options.Mode,
				ReferenceFilter = options.ReferenceFilter,
				StartId = range.StartId,
				EndId = range.EndId,
				NamespaceFilter = namespaces,
				BlobPrefix = options.BlobPrefix,
				Status = GcRepairRunStatus.Queued,
				Tuning = ValidateGcRepairTuning(options.Tuning ?? _storageConfig.CurrentValue.GcRepairDefaults),
			};
			ValidateGcRepairRunConfiguration(run, _storageConfig.CurrentValue);
			await _gcRepairRuns.CreateAsync(run, cancellationToken);
			_logger.LogInformation("Created storage GC repair run {RunId} in {Mode} mode with prefix {BlobPrefix}", run.RunId, run.Mode, TruncateGcRepairText(run.BlobPrefix ?? String.Empty, MaxGcRepairReasonLength));
			return run;
		}

		internal Task<GcRepairRunDocument?> FindGcRepairRunAsync(ObjectId id, CancellationToken cancellationToken)
			=> _gcRepairRuns.FindAsync(id, cancellationToken);

		internal Task<GcRepairRunDocument?> FindCurrentGcRepairRunAsync(CancellationToken cancellationToken)
			=> _gcRepairRuns.FindCurrentAsync(cancellationToken);

		internal Task<GcRepairRunDocument> PauseGcRepairRunAsync(ObjectId id, CancellationToken cancellationToken)
			=> SetGcRepairStatusAsync(id, GcRepairRunStatus.Paused, cancellationToken);

		internal Task<GcRepairRunDocument> ResumeGcRepairRunAsync(ObjectId id, CancellationToken cancellationToken)
			=> SetGcRepairStatusAsync(id, GcRepairRunStatus.Running, cancellationToken);

		internal Task<GcRepairRunDocument> CancelGcRepairRunAsync(ObjectId id, CancellationToken cancellationToken)
			=> SetGcRepairStatusAsync(id, GcRepairRunStatus.Cancelled, cancellationToken);

		async Task<GcRepairRunDocument> SetGcRepairStatusAsync(ObjectId id, GcRepairRunStatus status, CancellationToken cancellationToken)
		{
			while (true)
			{
				GcRepairRunDocument run = await GetGcRepairRunAsync(id, cancellationToken);
				if (GcRepairRunCollection.IsTerminal(run.Status))
				{
					return status == GcRepairRunStatus.Cancelled ? run : throw new GcRepairConflictException("The repair run is terminal.");
				}
				if (status == GcRepairRunStatus.Running)
				{
					if (run.Status != GcRepairRunStatus.Paused)
					{
						throw new GcRepairConflictException("Only a paused repair run can be resumed.");
					}
					await ValidateGcRepairRunAsync(run, cancellationToken);
				}
				else if (run.Status == status)
				{
					return run;
				}
				ClearGcRepairWaits(run);
				if (status == GcRepairRunStatus.Running)
				{
					ClearGcRepairFailures(run);
				}
				run.Status = status;
				if (status == GcRepairRunStatus.Cancelled)
				{
					run.FinishedAtUtc = _clock.UtcNow;
				}
				if (await _gcRepairRuns.TryReplaceAsync(run, _clock.UtcNow, cancellationToken))
				{
					_logger.LogInformation("Changed storage GC repair run {RunId} to {Status}", id, status);
					return run;
				}
			}
		}

		internal async Task<GcRepairRunDocument> TuneGcRepairRunAsync(ObjectId id, GcRepairTuning settings, CancellationToken cancellationToken)
		{
			GcRepairTuning tuning = ValidateGcRepairTuning(settings);
			while (true)
			{
				GcRepairRunDocument run = await GetGcRepairRunAsync(id, cancellationToken);
				if (GcRepairRunCollection.IsTerminal(run.Status))
				{
					throw new GcRepairConflictException("A terminal repair run cannot be tuned.");
				}
				run.Tuning = tuning;
				if (run.Status != GcRepairRunStatus.Paused)
				{
					ClearGcRepairWaits(run);
					ClearGcRepairFailures(run);
				}
				if (await _gcRepairRuns.TryReplaceAsync(run, _clock.UtcNow, cancellationToken))
				{
					_logger.LogInformation("Updated storage GC repair run {RunId} tuning: rows/s {RowsPerSecond}, batch {BatchSize}, imports {ImportConcurrency}, entries/s {EntriesPerSecond}, queue ceiling {QueueCeiling}",
						id, tuning.MaxDocumentsPerSecond, tuning.BatchSize, tuning.ImportCheckConcurrency, tuning.MaxNewEntriesPerSecond, tuning.QueueCeiling);
					return run;
				}
			}
		}

		static GcRepairTuning ValidateGcRepairTuning(GcRepairTuning settings)
		{
			try
			{
				GcRepairTuning tuning = settings.Clone();
				tuning.Validate();
				return tuning;
			}
			catch (ArgumentException ex)
			{
				throw new GcRepairValidationException(ex.Message);
			}
		}

		async Task<GcRepairRunDocument> GetGcRepairRunAsync(ObjectId id, CancellationToken cancellationToken)
			=> await _gcRepairRuns.FindAsync(id, cancellationToken) ?? throw new KeyNotFoundException($"GC repair run '{id}' was not found.");

		internal async ValueTask TickGcRepairAsync(CancellationToken cancellationToken)
		{
			GcRepairRunDocument? run = await _gcRepairRuns.FindCurrentAsync(cancellationToken);
			if (run == null || GcRepairRunCollection.IsTerminal(run.Status))
			{
				return;
			}
			if (!TryValidateGcRepairPersistedState(run))
			{
				_logger.LogError("Storage GC repair run {RunId} has invalid persisted state", run.RunId);
				await _gcRepairRuns.FailInvalidAsync(run, "Invalid persisted state; see server log.", _clock.UtcNow, cancellationToken);
				return;
			}
			if (run.Status == GcRepairRunStatus.Paused || run.NextRetryAtUtc > _clock.UtcNow)
			{
				return;
			}
			using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(StorageService)}.{nameof(TickGcRepairAsync)}");
			span.SetAttribute("RunId", run.RunId.ToString());
			span.SetAttribute("Mode", run.Mode.ToString());
			int pages = 0;
			bool failed = false;
			try
			{
				await ValidateGcRepairRunAsync(run, cancellationToken);
				run.Status = GcRepairRunStatus.Running;
				ClearGcRepairWaits(run);
				await ReplaceGcRepairRunAsync(run, cancellationToken);
				Stopwatch elapsed = Stopwatch.StartNew();
				DateTime started = _clock.UtcNow;
				// Finish the current page on a normal slice boundary. Per-call deadlines, the page budget and host cancellation still apply.
				while (elapsed.Elapsed < TimeSpan.FromSeconds(30))
				{
					DateTime now = _clock.UtcNow > started + elapsed.Elapsed ? _clock.UtcNow : started + elapsed.Elapsed;
					TimeSpan delay = (run.NextRetryAtUtc ?? now) - now;
					if (delay > TimeSpan.FromMilliseconds(500))
					{
						return;
					}
					if (delay > TimeSpan.Zero)
					{
						await Task.Delay(delay, cancellationToken);
					}
					await CheckGcRepairControlAsync(run, cancellationToken);
					pages++;
					if (!await ProcessGcRepairPageAsync(run, cancellationToken))
					{
						return;
					}
				}
			}
			catch (GcRepairStaleExecutionException)
			{
				// Redis publication may have succeeded. Never apply stale counters; replay the uncommitted prefix.
				span.SetAttribute("Stale", true);
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				throw;
			}
			catch (Exception ex)
			{
				failed = true;
				span.SetAttribute("Error", ex.GetType().Name);
				span.SetStatus(Status.Error);
				await HandleGcRepairFailureAsync(run.RunId, ex, cancellationToken);
			}
			finally
			{
				span.SetAttribute("Pages", pages);
				// After a failure the stored run is updated rather than this copy, so its status would be stale.
				if (!failed)
				{
					span.SetAttribute("Status", run.Status.ToString());
					span.SetAttribute("Reason", run.Reason ?? String.Empty);
				}
				if (GetGcRepairProgress(run) is double progress)
				{
					span.SetAttribute("Progress", progress);
				}
			}
		}

		/// <summary>
		/// Fraction of its id range a repair run has scanned, from the timestamps of its range and last checkpoint. Null for runs over a path prefix.
		/// </summary>
		internal static double? GetGcRepairProgress(GcRepairRunDocument run)
		{
			if (run.BlobPrefix != null)
			{
				return null;
			}
			if (run.Status == GcRepairRunStatus.Completed)
			{
				return 1.0;
			}
			double totalSecs = (run.EndId.CreationTime - run.StartId.CreationTime).TotalSeconds;
			if (run.LastCompletedBlobId is not ObjectId lastId || totalSecs <= 0.0)
			{
				return 0.0;
			}
			return Math.Clamp((lastId.CreationTime - run.StartId.CreationTime).TotalSeconds / totalSecs, 0.0, 1.0);
		}

		async Task HandleGcRepairFailureAsync(ObjectId runId, Exception ex, CancellationToken cancellationToken)
		{
			// Update the stored run, not the in-memory one: a write that timed out on the client may still have been applied,
			// and only the stored counters match what was committed. If the run was paused or stopped meanwhile, that wins.
			GcRepairRunDocument? latest = await _gcRepairRuns.FindAsync(runId, cancellationToken);
			if (latest == null || latest.Status == GcRepairRunStatus.Paused || GcRepairRunCollection.IsTerminal(latest.Status))
			{
				_logger.LogInformation(ex, "Storage GC repair run {RunId} failed after it was stopped", runId);
				return;
			}

			StorageConfig config = _storageConfig.CurrentValue;
			DateTime now = _clock.UtcNow;
			int failures = latest.ConsecutiveFailures + 1;
			int maxFailures = config.GcRepairMaxConsecutiveFailures;
			latest.ConsecutiveFailures = failures;
			latest.LastFailureAtUtc = now;
			latest.LastFailure = TruncateGcRepairText(ex.Message, MaxGcRepairReasonLength);
			bool transient = IsTransientGcRepairFailure(ex, cancellationToken);
			if (transient && failures < maxFailures)
			{
				latest.NextRetryAtUtc = now + GetGcRepairRetryDelay(failures, config);
				latest.Reason = TruncateGcRepairText($"Retrying after transient failure {failures}/{maxFailures}: {ex.Message}", MaxGcRepairReasonLength);
				_logger.LogWarning(ex, "Storage GC repair run {RunId} hit transient failure {Attempt}/{Max}, retrying at {RetryAt}", runId, failures, maxFailures, latest.NextRetryAtUtc);
			}
			else
			{
				_logger.LogError(ex, "Pausing storage GC repair run {RunId} after failure {Failures} (transient: {Transient})", runId, failures, transient);
				ClearGcRepairWaits(latest);
				latest.Status = GcRepairRunStatus.Paused;
				latest.Reason = transient
					? TruncateGcRepairText($"Paused after {failures} consecutive transient failures: {ex.Message}", MaxGcRepairReasonLength)
					: latest.LastFailure;
			}
			// Losing this race is fine: the next tick reloads the run.
			await _gcRepairRuns.TryReplaceAsync(latest, now, cancellationToken);
		}

		static TimeSpan GetGcRepairRetryDelay(int failures, StorageConfig config)
		{
			double seconds = Math.Min(config.GcRepairRetryBaseDelaySecs * Math.Pow(2.0, Math.Min(failures - 1, 30)), config.GcRepairRetryMaxDelaySecs);
			return TimeSpan.FromSeconds(seconds * (0.8 + (0.4 * Random.Shared.NextDouble())));
		}

		/// <summary>
		/// Whether a failure is a timeout or connection error that may succeed on retry. Anything unrecognized is not
		/// transient, so it pauses the run.
		/// </summary>
		internal static bool IsTransientGcRepairFailure(Exception ex, CancellationToken hostToken)
		{
			switch (ex)
			{
				case AggregateException aggregate:
					return aggregate.InnerExceptions.Count > 0 && aggregate.InnerExceptions.All(x => IsTransientGcRepairFailure(x, hostToken));
				case OperationCanceledException:
					// Host shutdown is not a failure; any other cancellation is one of our own deadlines.
					return !hostToken.IsCancellationRequested;
				case TimeoutException or MongoExecutionTimeoutException or MongoConnectionException or MongoNotPrimaryException
					or MongoNodeIsRecoveringException or MongoConnectionPoolPausedException or RedisConnectionException or IOException or SocketException:
					return true;
				default:
					return ex.InnerException != null && IsTransientGcRepairFailure(ex.InnerException, hostToken);
			}
		}

		async Task CheckGcRepairControlAsync(GcRepairRunDocument run, CancellationToken cancellationToken)
		{
			GcRepairRunDocument? latest = await _gcRepairRuns.FindAsync(run.RunId, cancellationToken);
			if (latest == null || latest.Revision != run.Revision || latest.Status != GcRepairRunStatus.Running)
			{
				throw new GcRepairStaleExecutionException();
			}
			await ValidateGcRepairRunAsync(run, cancellationToken);
		}

		async Task<bool> ProcessGcRepairPageAsync(GcRepairRunDocument run, CancellationToken cancellationToken)
		{
			try
			{
				return await ProcessGcRepairPageInternalAsync(run, cancellationToken);
			}
			catch (GcRepairStaleExecutionException)
			{
				_gcMetrics.RecordRepairPage("stale");
				throw;
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				throw;
			}
			catch
			{
				_gcMetrics.RecordRepairPage("failed");
				throw;
			}
		}

		async Task<bool> ProcessGcRepairPageInternalAsync(GcRepairRunDocument run, CancellationToken cancellationToken)
		{
			// Reserve this read's row budget durably before starting it, including failed/replayed queries.
			if (run.Tuning.MaxDocumentsPerSecond > 0)
			{
				run.NextRetryAtUtc = _clock.UtcNow + TimeSpan.FromSeconds((double)run.Tuning.BatchSize / run.Tuning.MaxDocumentsPerSecond);
				run.Reason = "Document pacing.";
				await ReplaceGcRepairRunAsync(run, cancellationToken);
			}
			List<GcRepairBlobRecord> page = await ReadGcRepairRecordsAsync(run, cancellationToken);
			if (page.Count == 0)
			{
				CompleteGcRepairRun(run, _clock.UtcNow);
				await ReplaceGcRepairRunAsync(run, cancellationToken);
				_gcMetrics.RecordRepairPage("empty");
				_logger.LogInformation("Completed storage GC repair run {RunId}; GC workers drain independently", run.RunId);
				return false;
			}

			Stopwatch pageTimer = Stopwatch.StartNew();
			List<GcRepairEvaluation> evaluations = await EvaluateGcRepairPageAsync(run, page, cancellationToken);
			for (int offset = 0; offset < page.Count;)
			{
				await CheckGcRepairControlAsync(run, cancellationToken);
				NamespaceId ns = page[offset].NamespaceId;
				GcRepairCounters namespaceCounters = FindOrAddNamespaceSummary(run, ns).Counters;
				// Queue capacity limits candidates, not the raw rows we can checkpoint together.
				int count = evaluations.Skip(offset).TakeWhile(x => x.Blob.NamespaceId == ns).Count();
				GcRepairBatchDelta delta = GetGcRepairDelta(evaluations.GetRange(offset, count));
				GcRepairAdmissionResult? admission = run.Mode == GcRepairMode.Enqueue ? await AdmitGcRepairBatchAsync(run, ns, delta, cancellationToken) : null;
				if (admission is { Throttled: true, Throttle: GcRepairAdmissionThrottle.Queue })
				{
					int capacity = GetGcRepairQueueCeiling(run.Tuning, _storageConfig.CurrentValue);
					int headroom = (int)Math.Clamp(capacity - admission.QueueDepth, 0, count);
					if (headroom > 0 && delta.Candidates.Count > headroom)
					{
						GcRepairBlobRecord end = delta.Candidates[headroom - 1];
						count = page.IndexOf(end, offset, count) - offset + 1;
						delta = GetGcRepairDelta(evaluations.GetRange(offset, count));
						admission = await AdmitGcRepairBatchAsync(run, ns, delta, cancellationToken);
					}
				}
				if (admission is { Throttled: true })
				{
					int excludedCount = evaluations.Skip(offset).Take(count).TakeWhile(x => !x.IsCandidate).Count();
					if (excludedCount > 0)
					{
						// Even a full queue must not hold back the raw rows preceding its first candidate.
						count = excludedCount;
						delta = GetGcRepairDelta(evaluations.GetRange(offset, count));
						admission = null;
					}
				}
				if (admission is { Throttled: true })
				{
					DateTime retryAt = _clock.UtcNow + admission.RetryAfter;
					if (run.NextRetryAtUtc == null || retryAt > run.NextRetryAtUtc)
					{
						run.NextRetryAtUtc = retryAt;
					}
					run.Reason = $"{admission.Throttle} admission throttle for namespace '{ns}'.";
					if (_clock.UtcNow >= _nextGcRepairThrottleLogUtc)
					{
						_logger.LogInformation("Storage GC repair run {RunId} throttled by {Throttle} for namespace {NamespaceId}; queue depth {QueueDepth}, retry at {RetryAt}",
							run.RunId, admission.Throttle, ns, admission.QueueDepth, run.NextRetryAtUtc);
						_nextGcRepairThrottleLogUtc = _clock.UtcNow + TimeSpan.FromMinutes(1);
					}
					await ReplaceGcRepairRunAsync(run, cancellationToken);
					_gcMetrics.RecordRepairThrottled(ns, admission.Throttle);
					_gcMetrics.RecordRepairPage("throttled");
					return false;
				}
				namespaceCounters.Add(delta.Counters);
				if (run.BlobPrefix == null)
				{
					run.LastCompletedBlobId = page[offset + count - 1].Id;
				}
				else
				{
					run.LastCompletedBlobPath = page[offset + count - 1].Path;
				}
				run.Reason = null;
				ClearGcRepairFailures(run);
				await ReplaceGcRepairRunAsync(run, cancellationToken);
				// Recorded only once the checkpoint is stored: a stale execution throws above, and its counters are replayed later.
				_gcMetrics.RecordRepairCheckpoint(ns, delta.Counters.Examined, delta.Counters.Enqueued, delta.Counters.EnqueuedBytes);
				offset += count;
				if (offset < page.Count && pageTimer.Elapsed > s_gcRepairPageBudget)
				{
					// Every segment ends in a checkpoint, so a slow page can stop here and continue on the next tick.
					_logger.LogDebug("Storage GC repair run {RunId} stopped a slow page after {RowCount} of {PageCount} rows", run.RunId, offset, page.Count);
					_gcMetrics.RecordRepairPage("slow_stop");
					return false;
				}
			}
			_gcMetrics.RecordRepairPage("completed");
			if (_clock.UtcNow >= _nextGcRepairProgressLogUtc)
			{
				// Rate limited, so a run's progress reaches the server log without a line per page.
				GcRepairCounters totals = run.Totals;
				_logger.LogInformation("Storage GC repair run {RunId} progress {Progress:P1}: {Examined} examined, {Eligible} eligible, {Enqueued} enqueued ({EnqueuedBytes} bytes); last path {LastCompletedBlobPath}, last id {LastCompletedBlobId}",
					run.RunId, GetGcRepairProgress(run), totals.Examined, totals.Eligible, totals.Enqueued, totals.EnqueuedBytes,
					TruncateGcRepairText(run.LastCompletedBlobPath ?? String.Empty, MaxGcRepairReasonLength), run.LastCompletedBlobId);
				_nextGcRepairProgressLogUtc = _clock.UtcNow + TimeSpan.FromMinutes(1);
			}
			else
			{
				_logger.LogDebug("Storage GC repair run {RunId} completed page of {RowCount} rows; prefix {BlobPrefix}, last path {LastCompletedBlobPath}, last id {LastCompletedBlobId}",
					run.RunId, page.Count, TruncateGcRepairText(run.BlobPrefix ?? String.Empty, MaxGcRepairReasonLength),
					TruncateGcRepairText(run.LastCompletedBlobPath ?? String.Empty, MaxGcRepairReasonLength), run.LastCompletedBlobId);
			}
			return true;
		}

		static GcRepairBatchDelta GetGcRepairDelta(List<GcRepairEvaluation> evaluations)
		{
			GcRepairBatchDelta delta = new GcRepairBatchDelta();
			foreach (GcRepairEvaluation evaluation in evaluations)
			{
				delta.Counters.Add(evaluation.Counters);
				if (evaluation.IsCandidate)
				{
					delta.Candidates.Add(evaluation.Blob);
				}
			}
			return delta;
		}

		async Task<List<GcRepairBlobRecord>> ReadGcRepairRecordsAsync(GcRepairRunDocument run, CancellationToken cancellationToken)
		{
			FilterDefinitionBuilder<BlobInfo> builder = Builders<BlobInfo>.Filter;
			FilterDefinition<BlobInfo> filter;
			if (run.BlobPrefix is string prefix)
			{
				// Under simple binary ordering, replacing the final slash with 0 gives the exact exclusive end.
				// Age and metadata predicates must be applied after the bounded raw page has been fetched.
				filter = builder.Eq(x => x.NamespaceId, run.NamespaceFilter![0]) &
					builder.Gte(x => x.Path, prefix) & builder.Lt(x => x.Path, prefix[..^1] + "0");
				if (run.LastCompletedBlobPath is string lastPath)
				{
					filter &= builder.Gt(x => x.Path, lastPath);
				}
			}
			else
			{
				filter = builder.Gte(x => x.Id, run.StartId) & builder.Lt(x => x.Id, run.EndId);
				if (run.LastCompletedBlobId is ObjectId lastId)
				{
					filter &= builder.Gt(x => x.Id, lastId);
				}
			}
			BsonDocument projection = new BsonDocument { { "_id", 1 }, { "ns", 1 }, { "blob", 1 }, { "shd", 1 }, { "len", 1 } };
			using CancellationTokenSource query = CreateQueryCancellation(cancellationToken);
			if (run.BlobPrefix != null)
			{
				// Find preserves index ordering on the deployed database; aggregation adds a blocking sort.
				return await _blobCollection.WithReadPreference(ReadPreference.Secondary)
					.Find(filter, new FindOptions { Hint = "ns_1_blob_1", MaxTime = s_gcRepairQueryTimeout })
					.Sort(new BsonDocument("blob", 1))
					.Limit(run.Tuning.BatchSize)
					.Project(new BsonDocumentProjectionDefinition<BlobInfo, GcRepairBlobRecord>(projection))
					.ToListAsync(query.Token);
			}
			return await _blobCollection.WithReadPreference(ReadPreference.Secondary)
				.Aggregate(new AggregateOptions { Hint = "_id_", MaxTime = s_gcRepairQueryTimeout })
				.Match(filter)
				.Sort(new BsonDocument("_id", 1))
				.Limit(run.Tuning.BatchSize)
				.Project(new BsonDocumentProjectionDefinition<BlobInfo, GcRepairBlobRecord>(projection))
				.ToListAsync(query.Token);
		}

		async Task<List<GcRepairEvaluation>> EvaluateGcRepairPageAsync(GcRepairRunDocument run, List<GcRepairBlobRecord> page, CancellationToken cancellationToken)
		{
			StorageConfig config = _storageConfig.CurrentValue;
			Dictionary<NamespaceId, bool> available = page.Select(x => x.NamespaceId).Distinct()
				.ToDictionary(x => x, x => config.TryGetNamespace(x, out _) && TryCreateBackend(config, x) != null);
			List<GcRepairEvaluation> evaluations = new List<GcRepairEvaluation>();
			foreach (GcRepairBlobRecord blob in page)
			{
				GcRepairCounters counters = new GcRepairCounters { Examined = 1 };
				if (run.NamespaceFilter != null && !run.NamespaceFilter.Contains(blob.NamespaceId))
				{
					counters.OutsideNamespaceSelection = 1;
				}
				else if (blob.Id < run.StartId || blob.Id >= run.EndId)
				{
					counters.OutsideAgeRange = 1;
				}
				else if (available[blob.NamespaceId] && !blob.Shadow && blob.Length >= 0)
				{
					counters.Eligible = 1;
					counters.EligibleBytes = blob.Length;
				}
				else
				{
					counters.IneligibleMetadata = 1;
				}
				evaluations.Add(new GcRepairEvaluation(blob, counters));
			}
			List<GcRepairEvaluation> eligible = evaluations.Where(x => x.Counters.Eligible > 0).ToList();
			if (run.ReferenceFilter == GcRepairReferenceFilter.ImportsAndRefs && eligible.Count > 0)
			{
				using CancellationTokenSource query = CreateQueryCancellation(cancellationToken);
				using IAsyncCursor<ObjectId> cursor = await _refCollection.WithReadPreference(ReadPreference.Secondary).DistinctAsync(
					x => x.TargetBlobId, Builders<RefInfo>.Filter.In(x => x.TargetBlobId, eligible.Select(x => x.Blob.Id)),
					new DistinctOptions { MaxTime = s_gcRepairQueryTimeout }, query.Token);
				HashSet<ObjectId> namedRefs = (await cursor.ToListAsync(query.Token)).ToHashSet();
				ParallelOptions parallel = new ParallelOptions { MaxDegreeOfParallelism = run.Tuning.ImportCheckConcurrency, CancellationToken = cancellationToken };
				await Parallel.ForEachAsync(eligible, parallel, async (item, token) =>
				{
					if (namedRefs.Contains(item.Blob.Id))
					{
						item.Counters.NamedRefExcluded = 1;
						return;
					}
					using CancellationTokenSource importQuery = CreateQueryCancellation(token);
					if (await _blobCollection.WithReadPreference(ReadPreference.Secondary)
						.Find(GetIncomingImportFilter(item.Blob.Id), new FindOptions { MaxTime = s_gcRepairQueryTimeout })
						.Limit(1).AnyAsync(importQuery.Token))
					{
						item.Counters.IncomingImportExcluded = 1;
					}
				});
			}
			return evaluations;
		}

		async Task<GcRepairAdmissionResult?> AdmitGcRepairBatchAsync(GcRepairRunDocument run, NamespaceId namespaceId, GcRepairBatchDelta delta, CancellationToken cancellationToken)
		{
			if (delta.Candidates.Count == 0)
			{
				return null;
			}
			if (!IsGcRepairNamespaceAdmissible(run, namespaceId))
			{
				throw new GcRepairConflictException($"Namespace '{namespaceId}' no longer has an available storage backend.");
			}

			// Candidates were discovered from a possibly stale replica. Confirm identity and eligibility on the primary
			// before publishing; the GC worker performs the authoritative reference check before any deletion.
			HashSet<ObjectId> offeredIds = delta.Candidates.Select(x => x.Id).ToHashSet();
			using CancellationTokenSource queryCancellation = CreateQueryCancellation(cancellationToken);
			List<GcRepairBlobRecord> current = await _primaryBlobCollection
				.Find(
					Builders<BlobInfo>.Filter.In(x => x.Id, offeredIds),
					new FindOptions { MaxTime = s_gcRepairQueryTimeout })
				.Project(x => new GcRepairBlobRecord
				{
					Id = x.Id,
					NamespaceId = x.NamespaceId,
					Path = x.Path,
					Shadow = x.Shadow,
					Length = x.Length,
				})
				.ToListAsync(queryCancellation.Token);
			Dictionary<ObjectId, GcRepairBlobRecord> currentById = current.ToDictionary(x => x.Id);
			List<GcRepairBlobRecord> admitted = new List<GcRepairBlobRecord>();
			foreach (GcRepairBlobRecord original in delta.Candidates)
			{
				if (!currentById.TryGetValue(original.Id, out GcRepairBlobRecord? latest) ||
					latest.NamespaceId != namespaceId ||
					!String.Equals(latest.Path, original.Path, StringComparison.Ordinal) ||
					latest.Shadow ||
					latest.Length < 0)
				{
					continue;
				}
				admitted.Add(latest);
			}
			if (admitted.Count == 0)
			{
				return null;
			}

			// Publication cannot be rolled back, so recheck control state and configuration immediately before it.
			await CheckGcRepairControlAsync(run, cancellationToken);
			if (!IsGcRepairNamespaceAdmissible(run, namespaceId))
			{
				throw new GcRepairConflictException($"Namespace '{namespaceId}' no longer has an available storage backend.");
			}
			int ceiling = GetGcRepairQueueCeiling(run.Tuning, _storageConfig.CurrentValue);
			if (ceiling == 0)
			{
				return new GcRepairAdmissionResult(true, GcRepairAdmissionThrottle.Capacity, TimeSpan.FromSeconds(30), 0);
			}

			GcRepairAdmissionResult result = await AdmitGcRepairCandidatesAsync(
				namespaceId, admitted.Select(x => x.Id).ToArray(), ceiling,
				run.Tuning.MaxNewEntriesPerSecond, run.Tuning.BatchSize, cancellationToken);

			if (!result.Throttled)
			{
				delta.Counters.Enqueued = admitted.Count;
				delta.Counters.EnqueuedBytes = admitted.Sum(x => x.Length);
			}
			return result;
		}

		bool IsGcRepairNamespaceAdmissible(GcRepairRunDocument run, NamespaceId namespaceId)
		{
			StorageConfig config = _storageConfig.CurrentValue;
			ValidateGcRepairRunConfiguration(run, config);
			return config.TryGetNamespace(namespaceId, out _) && TryCreateBackend(config, namespaceId) != null;
		}

		static void CompleteGcRepairRun(GcRepairRunDocument run, DateTime utcNow)
		{
			ClearGcRepairWaits(run);
			ClearGcRepairFailures(run);
			run.Status = GcRepairRunStatus.Completed;
			run.FinishedAtUtc = utcNow;
		}

		async Task ReplaceGcRepairRunAsync(GcRepairRunDocument run, CancellationToken cancellationToken)
		{
			if (!await _gcRepairRuns.TryReplaceAsync(run, _clock.UtcNow, cancellationToken))
			{
				throw new GcRepairStaleExecutionException();
			}
		}

		static bool IsValidGcRepairPrefix(string? prefix, IReadOnlyList<NamespaceId>? namespaces)
			=> prefix == null || (namespaces?.Count == 1 && prefix.EndsWith('/') &&
				IsValidGcRepairPath(prefix) && Encoding.UTF8.GetByteCount(prefix) <= 1024);

		static bool IsValidGcRepairPath(string path)
		{
			if (path.Contains('\0', StringComparison.Ordinal))
			{
				return false;
			}
			try
			{
				_ = new UTF8Encoding(false, true).GetByteCount(path);
				return true;
			}
			catch (EncoderFallbackException)
			{
				return false;
			}
		}

		static bool TryValidateGcRepairPersistedState(GcRepairRunDocument run)
		{
			if (run.Status is not GcRepairRunStatus.Queued and not GcRepairRunStatus.Running and not GcRepairRunStatus.Paused ||
				run.FinishedAtUtc != null || run.Mode is not GcRepairMode.Report and not GcRepairMode.Enqueue ||
				!Enum.IsDefined(run.ReferenceFilter) || run.Tuning == null || run.Namespaces == null ||
				run.NamespaceFilter is { Count: 0 } || run.NamespaceFilter?.Count > GcRepairRunCollection.MaxNamespaceEntries ||
				!IsValidGcRepairPrefix(run.BlobPrefix, run.NamespaceFilter) ||
				(run.BlobPrefix == null ? run.LastCompletedBlobPath != null :
					run.LastCompletedBlobId != null || (run.LastCompletedBlobPath is string path &&
						(!IsValidGcRepairPath(path) || !path.StartsWith(run.BlobPrefix, StringComparison.Ordinal)))) ||
				run.StartId >= run.EndId || run.ConsecutiveFailures < 0 ||
				(run.LastCompletedBlobId is ObjectId last && (last < run.StartId || last >= run.EndId)))
			{
				return false;
			}
			try
			{
				run.Tuning.Validate();
				return true;
			}
			catch (ArgumentException)
			{
				return false;
			}
		}

		async Task ValidateGcRepairRunAsync(GcRepairRunDocument run, CancellationToken cancellationToken)
		{
			ValidateGcRepairRunConfiguration(run, _storageConfig.CurrentValue);
			if (run.EndId > await GetGcRepairEndAsync(run.CreatedAtUtc, cancellationToken))
			{
				throw new GcRepairConflictException("The repair range overlaps the live GC watermark or grace period.");
			}
		}

		static void ClearGcRepairWaits(GcRepairRunDocument run)
		{
			run.NextRetryAtUtc = null;
			run.Reason = null;
		}

		static void ClearGcRepairFailures(GcRepairRunDocument run)
		{
			run.ConsecutiveFailures = 0;
			run.LastFailureAtUtc = null;
			run.LastFailure = null;
		}

		void ValidateGcRepairRunConfiguration(GcRepairRunDocument run, StorageConfig config)
		{
			if (!config.EnableGcRepair || (run.Mode == GcRepairMode.Enqueue && (!config.EnableGc || config.EnableGcVerification)))
			{
				throw new GcRepairConflictException("GC repair is disabled or GC is not configured for enqueue operation.");
			}
			foreach (NamespaceId ns in run.NamespaceFilter ?? [])
			{
				if (!config.TryGetNamespace(ns, out _) || (run.Mode == GcRepairMode.Enqueue && TryCreateBackend(config, ns) == null))
				{
					throw new GcRepairConflictException($"Selected namespace '{ns}' is not available.");
				}
			}
		}

		static int GetGcRepairQueueCeiling(GcRepairTuning tuning, StorageConfig config)
			=> (int)Math.Clamp(Math.Min((long)tuning.QueueCeiling, Math.Max(0L, config.GcQueueLimit)), 0, Int32.MaxValue);

		static GcRepairNamespaceSummary FindOrAddNamespaceSummary(GcRepairRunDocument run, NamespaceId namespaceId)
		{
			GcRepairNamespaceSummary? summary = run.Namespaces.FirstOrDefault(x => x.NamespaceId == namespaceId);
			if (summary == null)
			{
				if (run.Namespaces.Count >= GcRepairRunCollection.MaxNamespaceEntries)
				{
					throw new GcRepairConflictException("The repair run exceeded the supported namespace-state capacity.");
				}
				summary = new GcRepairNamespaceSummary { NamespaceId = namespaceId };
				run.Namespaces.Add(summary);
			}
			return summary;
		}

		static string TruncateGcRepairText(string value, int maxLength)
			=> value.Length <= maxLength ? value : value[..maxLength];

		static FilterDefinition<BlobInfo> GetIncomingImportFilter(ObjectId blobInfoId)
			=> Builders<BlobInfo>.Filter.AnyEq(x => x.Imports, blobInfoId);

		static FilterDefinition<RefInfo> GetIncomingRefFilter(ObjectId blobInfoId)
			=> Builders<RefInfo>.Filter.Eq(x => x.TargetBlobId, blobInfoId);

		static CancellationTokenSource CreateQueryCancellation(CancellationToken cancellationToken)
		{
			CancellationTokenSource source = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			source.CancelAfter(s_gcRepairQueryTimeout);
			return source;
		}

		static DateTime ParseWholeSecondTimestamp(string value, string name)
		{
			string[] formats = ["yyyy-MM-dd'T'HH:mm:ss'Z'", "yyyy-MM-dd'T'HH:mm:sszzz"];
			if (!DateTimeOffset.TryParseExact(value, formats, CultureInfo.InvariantCulture, DateTimeStyles.AssumeUniversal | DateTimeStyles.AdjustToUniversal, out DateTimeOffset result))
			{
				throw new GcRepairValidationException($"{name} must be an ISO 8601 timestamp with whole seconds and an explicit offset.");
			}
			DateTime utc = result.UtcDateTime;
			_ = CreateMinimumObjectId(utc);
			return utc;
		}

		/// <summary>
		/// Smallest ObjectId for the given UTC second: the 4-byte timestamp followed by zero bytes. Generated ids for
		/// the same second sort at or after this value, so it is an exact half-open boundary.
		/// </summary>
		internal static ObjectId CreateMinimumObjectId(DateTime utc)
		{
			if (utc.Kind != DateTimeKind.Utc)
			{
				utc = utc.ToUniversalTime();
			}
			long unixSeconds = new DateTimeOffset(utc).ToUnixTimeSeconds();
			if (unixSeconds < 0 || unixSeconds > UInt32.MaxValue)
			{
				throw new GcRepairValidationException("Timestamp is outside the range supported by Mongo ObjectId.");
			}
			return ObjectId.Parse($"{unixSeconds:x8}0000000000000000");
		}
	}
}
