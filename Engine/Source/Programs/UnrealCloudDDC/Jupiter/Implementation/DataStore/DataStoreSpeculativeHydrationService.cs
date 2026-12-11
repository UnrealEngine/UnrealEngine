// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;

namespace Jupiter.DataStore;

public readonly record struct SpeculativeHydrationSelection(bool PreReady, bool PostReady);

public readonly record struct SpeculativeHydrationCandidate(TableType Type, KeyspaceId Keyspace, string Bucket, SpeculativeHydrationPhase Phase);

/// <summary>
/// Selects and hydrates DataStore partitions in the pre-ready and post-ready phases. The phases deliberately share
/// one executor so their failure handling, single-flight behavior and telemetry cannot drift apart.
/// </summary>
public sealed class DataStoreSpeculativeHydrationService : IHostedService, IAsyncDisposable
{
	private readonly IServiceProvider _provider;
	private IDataStoreTableService Tables => _provider.GetRequiredService<IDataStoreTableService>();
	private readonly ILogger<DataStoreSpeculativeHydrationService> _logger;
	private readonly Tracer _tracer;
	private readonly SpeculativeHydrationSettings _settings;
	private readonly ConcurrentQueue<SpeculativeHydrationCandidate> _postReady = new();
	private readonly ConcurrentDictionary<string, byte> _matchedAllowListEntries = new(StringComparer.Ordinal);
	private readonly SemaphoreSlim _preReadyLimiter;
	// Admission and the drain signal are guarded together so shutdown joins every accepted call.
	private readonly Lock _preReadyLock = new();
	private int _preReadyCount;
	private TaskCompletionSource? _preReadyDrained;
	private readonly CancellationTokenSource _stopping = new();
	private readonly TaskCompletionSource _applicationStarted = new(TaskCreationOptions.RunContinuationsAsynchronously);
	private readonly CancellationTokenRegistration _startedRegistration;
	private readonly Counter<long> _selected;
	private readonly UpDownCounter<long> _pending;
	private readonly UpDownCounter<long> _active;
	private readonly Counter<long> _completed;
	private readonly Counter<long> _failures;
	private readonly Histogram<double> _duration;
	private readonly Histogram<double> _postReadyTotalDuration;
	private Task? _postReadyTask;
	private bool _disposed;
	internal Task PostReadyCompletion => _postReadyTask ?? Task.CompletedTask;

	public DataStoreSpeculativeHydrationService(IServiceProvider provider, IOptionsMonitor<DataStoreSettings> settings, IHostApplicationLifetime lifetime,
		ILogger<DataStoreSpeculativeHydrationService> logger, Tracer tracer)
	{
		_provider = provider;
		_logger = logger;
		_tracer = tracer;
		_settings = settings.CurrentValue.SpeculativeHydration;
		_preReadyLimiter = new SemaphoreSlim(NormalizeConcurrency(_settings.PreReady.MaxConcurrency));
		_startedRegistration = lifetime.ApplicationStarted.Register(() => _applicationStarted.TrySetResult());

		_selected = DataStoreTelemetry.Meter.CreateCounter<long>("datastore.speculative_hydration.selected", description: "Partitions selected for speculative hydration.");
		_pending = DataStoreTelemetry.Meter.CreateUpDownCounter<long>("datastore.speculative_hydration.pending", description: "Selected partitions waiting to begin speculative hydration.");
		_active = DataStoreTelemetry.Meter.CreateUpDownCounter<long>("datastore.speculative_hydration.active", description: "Partitions currently performing speculative hydration.");
		_completed = DataStoreTelemetry.Meter.CreateCounter<long>("datastore.speculative_hydration.completed", description: "Completed speculative hydration attempts, including skips and failures.");
		_failures = DataStoreTelemetry.Meter.CreateCounter<long>("datastore.speculative_hydration.failures", description: "Speculative hydration attempts that failed and left the partition cold.");
		_duration = DataStoreTelemetry.Meter.CreateHistogram<double>("datastore.speculative_hydration.duration", unit: "ms", description: "Duration of one speculative partition hydration attempt.");
		_postReadyTotalDuration = DataStoreTelemetry.Meter.CreateHistogram<double>("datastore.speculative_hydration.post_ready.total_duration", unit: "ms", description: "Time from application readiness until all queued post-ready hydrations finish.");
	}

	public SpeculativeHydrationSelection SelectPhases(TableType type, KeyspaceId keyspace, string bucket)
	{
		if (!Tables.IsLocal(type))
		{
			return default;
		}
		SpeculativeHydrationSelection selection = SelectPhases(type, keyspace, bucket, _settings);
		if (type == TableType.Ref && _settings.Enabled)
		{
			RecordMatchingAllowListEntries(SpeculativeHydrationPhase.PreReady, _settings.PreReady, keyspace, bucket);
			RecordMatchingAllowListEntries(SpeculativeHydrationPhase.PostReady, _settings.PostReady, keyspace, bucket);
		}
		return selection;
	}

	public static SpeculativeHydrationSelection SelectPhases(TableType type, KeyspaceId keyspace, string bucket, SpeculativeHydrationSettings settings)
	{
		if (type != TableType.Ref)
		{
			// Blob and Cid have a small, fixed shard count and retain their existing mandatory pre-ready behavior.
			return new SpeculativeHydrationSelection(PreReady: true, PostReady: false);
		}

		if (!settings.Enabled)
		{
			return default;
		}

		return new SpeculativeHydrationSelection(
			settings.PreReady.Selects(keyspace, bucket),
			settings.PostReady.Selects(keyspace, bucket));
	}

	public bool ProtectsFromDehydration(TableType type, KeyspaceId keyspace, string bucket)
	{
		SpeculativeHydrationSelection selection = SelectPhases(type, keyspace, bucket);
		return selection.PreReady || selection.PostReady;
	}

	private void RecordMatchingAllowListEntries(SpeculativeHydrationPhase phase, SpeculativeHydrationPhaseSettings phaseSettings, KeyspaceId keyspace, string bucket)
	{
		if (phaseSettings.Mode != SpeculativeHydrationMode.AllowList)
		{
			return;
		}

		for (int index = 0; index < phaseSettings.AllowList.Count; index++)
		{
			if (phaseSettings.AllowList[index].Matches(keyspace, bucket))
			{
				_matchedAllowListEntries.TryAdd($"{phase}:{index}", 0);
			}
		}
	}

	public void WarnAboutUnmatchedAllowListEntries()
	{
		if (!_settings.Enabled || !Tables.IsLocal(TableType.Ref))
		{
			return;
		}
		WarnAboutUnmatchedAllowListEntries(SpeculativeHydrationPhase.PreReady, _settings.PreReady);
		WarnAboutUnmatchedAllowListEntries(SpeculativeHydrationPhase.PostReady, _settings.PostReady);
	}

	private void WarnAboutUnmatchedAllowListEntries(SpeculativeHydrationPhase phase, SpeculativeHydrationPhaseSettings phaseSettings)
	{
		if (phaseSettings.Mode != SpeculativeHydrationMode.AllowList)
		{
			return;
		}
		for (int index = 0; index < phaseSettings.AllowList.Count; index++)
		{
			if (!_matchedAllowListEntries.ContainsKey($"{phase}:{index}"))
			{
				SpeculativeHydrationPartition selector = phaseSettings.AllowList[index];
				_logger.LogWarning("The {Phase} speculative hydration allow-list entry {Namespace}/{Bucket} matched no discovered Ref partition", PhaseName(phase), selector.Namespace, selector.Bucket);
			}
		}
	}

	public async Task<bool> HydratePreReadyAsync(TableType type, KeyspaceId keyspace, string bucket, CancellationToken cancellationToken)
	{
		lock (_preReadyLock)
		{
			if (_preReadyDrained != null)
			{
				return false;
			}
			_preReadyCount++;
		}
		try
		{
			using CancellationTokenSource admission = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken, _stopping.Token);
			return await HydratePreReadyCoreAsync(type, keyspace, bucket, admission.Token);
		}
		finally
		{
			lock (_preReadyLock)
			{
				_preReadyCount--;
				if (_preReadyCount == 0)
				{
					_preReadyDrained?.TrySetResult();
				}
			}
		}
	}

	private async Task<bool> HydratePreReadyCoreAsync(TableType type, KeyspaceId keyspace, string bucket, CancellationToken cancellationToken)
	{
		if (!Tables.IsLocal(type))
		{
			return false;
		}
		SpeculativeHydrationCandidate candidate = new(type, keyspace, bucket, SpeculativeHydrationPhase.PreReady);
		RecordSelected(candidate);
		TryRecordMetric("pending", () => _pending.Add(1, Tags(candidate)));
		try
		{
			await _preReadyLimiter.WaitAsync(cancellationToken);
		}
		catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
		{
			RecordCompletionBeforeHydration(candidate, "cancelled");
			_logger.LogDebug("Cancelled {Phase} speculative hydration of {Type} {Keyspace} {Bucket} before it began", PhaseName(candidate.Phase), candidate.Type, candidate.Keyspace, candidate.Bucket);
			return false;
		}
		catch (ObjectDisposedException)
		{
			RecordCompletionBeforeHydration(candidate, "cancelled");
			_logger.LogDebug("Abandoned {Phase} speculative hydration of {Type} {Keyspace} {Bucket} because the hydration service is stopping", PhaseName(candidate.Phase), candidate.Type, candidate.Keyspace, candidate.Bucket);
			return false;
		}
		catch (Exception exception)
		{
			RecordBeginFailure(candidate);
			_logger.LogError(exception, "Failed to begin {Phase} speculative hydration of {Type} {Keyspace} {Bucket}; it remains cold and can be retried", PhaseName(candidate.Phase), candidate.Type, candidate.Keyspace, candidate.Bucket);
			return false;
		}
		finally
		{
			TryRecordMetric("pending", () => _pending.Add(-1, Tags(candidate)));
		}
		try
		{
			// Shared hydration outlives caller cancellation; keep ownership until it finishes.
			return await HydrateCandidateAsync(candidate, CancellationToken.None);
		}
		finally
		{
			_preReadyLimiter.Release();
		}
	}

	public void QueuePostReady(TableType type, KeyspaceId keyspace, string bucket)
	{
		if (!Tables.IsLocal(type))
		{
			return;
		}
		SpeculativeHydrationCandidate candidate = new(type, keyspace, bucket, SpeculativeHydrationPhase.PostReady);
		_postReady.Enqueue(candidate);
		RecordSelected(candidate);
		TryRecordMetric("pending", () => _pending.Add(1, Tags(candidate)));
	}

	public Task StartAsync(CancellationToken cancellationToken)
	{
		_postReadyTask = RunPostReadyAfterApplicationStartedAsync();
		return Task.CompletedTask;
	}

	private async Task RunPostReadyAfterApplicationStartedAsync()
	{
		if (!_settings.Enabled)
		{
			return;
		}

		try
		{
			await _applicationStarted.Task.WaitAsync(_stopping.Token);
		}
		catch (OperationCanceledException) when (_stopping.IsCancellationRequested)
		{
			return;
		}

		long startTimestamp = Stopwatch.GetTimestamp();
		int workerCount = Math.Min(NormalizeConcurrency(_settings.PostReady.MaxConcurrency), _postReady.Count);
		Task[] workers = Enumerable.Range(0, workerCount).Select(_ => RunPostReadyWorkerAsync()).ToArray();
		await Task.WhenAll(workers);
		if (_postReady.IsEmpty)
		{
			TryRecordMetric("post_ready.total_duration", () => _postReadyTotalDuration.Record(Stopwatch.GetElapsedTime(startTimestamp).TotalMilliseconds));
		}
	}

	private async Task RunPostReadyWorkerAsync()
	{
		while (!_stopping.IsCancellationRequested && _postReady.TryDequeue(out SpeculativeHydrationCandidate candidate))
		{
			TryRecordMetric("pending", () => _pending.Add(-1, Tags(candidate)));
			// Once a shared hydration starts it deliberately survives the initiating caller. Join it before shutdown so the
			// table-log service, which stops after this service, cannot flush/dispose underneath it.
			await HydrateCandidateAsync(candidate, CancellationToken.None);
		}
	}

	private async Task<bool> HydrateCandidateAsync(SpeculativeHydrationCandidate candidate, CancellationToken cancellationToken)
	{
		try
		{
			return await HydrateCandidateCoreAsync(candidate, cancellationToken);
		}
		catch (Exception exception)
		{
			// Tracing is deliberately inside the never-fault boundary as well: instrumentation must not fail startup or
			// terminate all post-ready workers. Metric listener failures are contained by TryRecordMetric.
			_logger.LogError(exception, "Failed to record or execute {Phase} speculative hydration of {Type} {Keyspace} {Bucket}", PhaseName(candidate.Phase), candidate.Type, candidate.Keyspace, candidate.Bucket);
			return false;
		}
	}

	private async Task<bool> HydrateCandidateCoreAsync(SpeculativeHydrationCandidate candidate, CancellationToken cancellationToken)
	{
		TagList tags = Tags(candidate);
		long startTimestamp = Stopwatch.GetTimestamp();
		string outcome = "failure";
		bool active = false;
		bool scopeCreated = false;
		DataStoreOperation scope = default;
		try
		{
			TryRecordMetric("active", () => _active.Add(1, tags));
			active = true;
			scope = _tracer.BeginDataStoreOperation("datastore.speculative_hydration");
			scopeCreated = true;
			scope.SetAttribute("phase", PhaseName(candidate.Phase))
				.SetAttribute("type", candidate.Type.ToString())
				.SetAttribute("keyspace", candidate.Keyspace.ToString())
				.SetAttribute("bucket", candidate.Bucket);

			IDataStoreTableService tableService = Tables;
			if (tableService.IsPrefixHydrated(candidate.Type, candidate.Keyspace, candidate.Bucket))
			{
				outcome = "skipped";
				return true;
			}

			await tableService.HydratePrefixAsync(candidate.Type, candidate.Keyspace, candidate.Bucket, cancellationToken);
			outcome = "success";
			return true;
		}
		catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
		{
			outcome = "cancelled";
			_logger.LogDebug("Cancelled {Phase} speculative hydration of {Type} {Keyspace} {Bucket}", PhaseName(candidate.Phase), candidate.Type, candidate.Keyspace, candidate.Bucket);
			return false;
		}
		catch (Exception exception)
		{
			TryRecordMetric("failures", () => _failures.Add(1, tags));
			_logger.LogError(exception, "Failed {Phase} speculative hydration of {Type} {Keyspace} {Bucket}; it remains cold and can be retried", PhaseName(candidate.Phase), candidate.Type, candidate.Keyspace, candidate.Bucket);
			return false;
		}
		finally
		{
			tags.Add("datastore.hydration.outcome", outcome);
			double elapsedMs = Stopwatch.GetElapsedTime(startTimestamp).TotalMilliseconds;
			TryRecordMetric("duration", () => _duration.Record(elapsedMs, tags));
			TryRecordMetric("completed", () => _completed.Add(1, tags));
			if (active)
			{
				TryRecordMetric("active", () => _active.Add(-1, Tags(candidate)));
			}
			try
			{
				if (scopeCreated)
				{
					scope.SetAttribute("outcome", outcome);
				}
			}
			finally
			{
				if (scopeCreated)
				{
					scope.Dispose();
				}
			}
		}
	}

	private void RecordBeginFailure(SpeculativeHydrationCandidate candidate)
	{
		TagList tags = Tags(candidate);
		TryRecordMetric("failures", () => _failures.Add(1, tags));
		tags.Add("datastore.hydration.outcome", "failure");
		TryRecordMetric("completed", () => _completed.Add(1, tags));
	}

	private void RecordCompletionBeforeHydration(SpeculativeHydrationCandidate candidate, string outcome)
	{
		TagList tags = Tags(candidate);
		tags.Add("datastore.hydration.outcome", outcome);
		TryRecordMetric("completed", () => _completed.Add(1, tags));
	}

	private void RecordSelected(SpeculativeHydrationCandidate candidate) => TryRecordMetric("selected", () => _selected.Add(1, Tags(candidate)));

	private void TryRecordMetric(string instrument, Action record)
	{
		try
		{
			record();
		}
		catch (Exception exception)
		{
			_logger.LogWarning(exception, "Failed to record datastore.speculative_hydration.{Instrument} telemetry", instrument);
		}
	}

	// Namespace and bucket are intentional dimensions despite their cardinality: identifying the cold partition is
	// operationally necessary, and the discovered partition population bounds the startup series on each pod.
	private static TagList Tags(SpeculativeHydrationCandidate candidate) => new()
	{
		{ "datastore.hydration.phase", PhaseName(candidate.Phase) },
		{ "datastore.table_type", candidate.Type.ToString() },
		{ "datastore.namespace", candidate.Keyspace.ToString() },
		{ "datastore.bucket", candidate.Bucket },
	};

	private static string PhaseName(SpeculativeHydrationPhase phase) => phase == SpeculativeHydrationPhase.PreReady ? "pre_ready" : "post_ready";

	private static int NormalizeConcurrency(int configuredConcurrency)
	{
		return configuredConcurrency >= 1
			? Math.Min(configuredConcurrency, SpeculativeHydrationPhaseSettings.MaximumConcurrency)
			: Math.Clamp(Environment.ProcessorCount, 1, SpeculativeHydrationPhaseSettings.MaximumConcurrency);
	}

	public async Task StopAsync(CancellationToken cancellationToken)
	{
		// A hydration is shared by request and background callers and cannot be cancelled once started. Ignoring the host
		// deadline here ensures the table-log service cannot flush or dispose state underneath that hydration.
		_ = cancellationToken;
		Task preReady;
		lock (_preReadyLock)
		{
			_preReadyDrained ??= new(TaskCreationOptions.RunContinuationsAsynchronously);
			if (_preReadyCount == 0)
			{
				_preReadyDrained.TrySetResult();
			}
			preReady = _preReadyDrained.Task;
		}
		await _stopping.CancelAsync();
		await preReady;
		if (_postReadyTask != null)
		{
			await _postReadyTask;
		}

		while (_postReady.TryDequeue(out SpeculativeHydrationCandidate candidate))
		{
			TryRecordMetric("pending", () => _pending.Add(-1, Tags(candidate)));
			RecordCompletionBeforeHydration(candidate, "cancelled");
		}
	}

	public async ValueTask DisposeAsync()
	{
		if (_disposed)
		{
			return;
		}
		_disposed = true;
		await StopAsync(CancellationToken.None);
		_startedRegistration.Dispose();
		_preReadyLimiter.Dispose();
		_stopping.Dispose();
	}
}
