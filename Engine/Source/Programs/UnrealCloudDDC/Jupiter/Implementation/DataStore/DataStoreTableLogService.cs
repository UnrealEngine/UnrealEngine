// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Implementation;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

using OpenTelemetry.Trace;

namespace Jupiter.DataStore;

public interface IDataStoreTableLog
{
	public Task InsertAsync(DataStorePartitionKey key, byte[] data, CancellationToken cancellationToken = default);

	/// <summary>
	/// Replays the log, yielding every entry it can read. <paramref name="onSegmentSkipped"/> is invoked for a segment
	/// that could not be read; reading continues past it, so this is the only signal that the replay is incomplete.
	/// </summary>
	public IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> GetEntriesAsync(DataStoreSegmentId? startSegment = null, Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null, CancellationToken cancellationToken = default);
	Task<byte[]?> ReadRecentValueAsync(DataStorePartitionKey key);
	public Task FlushAsync();
	Task DownloadLogSegmentAsync(DataStoreSegmentId segmentId, CancellationToken cancellationToken);

	public Task ReconcileLogEntriesAsync(bool allowUploads = true, CancellationToken cancellationToken = default);
	public Task DropPartitionAsync(CancellationToken cancellationToken);

	/// <summary>
	/// Deletes local and object store segments past their retention cutoff, returning how many LOCAL segments went.
	/// Local because those are what a replay reads, so that count is what a partition owes a rebuild for.
	/// </summary>
	public Task<int> RunGarbageCollectionAsync(CancellationToken cancellationToken);

	TableType Type { get; }
	KeyspaceId Keyspace { get; }
	string Prefix { get; }
	bool ReadRecentValueSupported { get; }
}

public interface IDataStoreTableLogService
{
	IEnumerable<IDataStoreTableLog> GetAllLogs();
	public IDataStoreTableLog GetLogFor(KeyspaceId keyspaceId, TableType type, string prefix);
	public Task DropKeyspaceAsync(KeyspaceId keyspace, CancellationToken cancellationToken);
}

public class DataStoreTableLogServicePollingState
{
}

public class DataStoreTableLogService : PollingService<DataStoreTableLogServicePollingState>, IDataStoreTableLogService
{
	private readonly DataStoreSweep _flushSweep = new("datastore.flush.sweep");
	private readonly IServiceProvider _provider;
	// Table construction resolves this log service; defer the reverse lookup until an operation runs.
	private IDataStoreTableService Tables => _provider.GetRequiredService<IDataStoreTableService>();
	private readonly IDataStoreObjectStore _objectStore;
	private readonly ICloudEventSource _cloudEventSource;
	private readonly IOptionsMonitor<DataStoreSettings> _settings;
	private readonly IOptionsMonitor<UnrealCloudDDCSettings> _globalSettings;
	private DataStoreSpeculativeHydrationService? _speculativeHydration;
	private DataStoreSpeculativeHydrationService SpeculativeHydration => _speculativeHydration ??= _provider.GetRequiredService<DataStoreSpeculativeHydrationService>();
	private readonly ILogger<DataStoreTableLogService> _logger;
	private readonly Tracer _tracer;
	// nothing is scraped during the reconcile itself as it runs before kestrel binds, so these are all recorded once it is over
	private readonly Histogram<double> _startupReconcileDuration;
	private readonly Histogram<double> _reconcileDuration;
	private readonly Counter<long> _hydratedPrefixes;
	private readonly Counter<long> _failedHydrations;

	private readonly ConcurrentDictionary<string, IDataStoreTableLog> _instances = new ConcurrentDictionary<string, IDataStoreTableLog>();

	public DataStoreTableLogService(IServiceProvider provider, IDataStoreObjectStore objectStore, ICloudEventSource cloudEventSource, IOptionsMonitor<DataStoreSettings> settings, IOptionsMonitor<UnrealCloudDDCSettings> globalSettings, ILogger<DataStoreTableLogService> logger, Tracer tracer)
		: this(provider, objectStore, cloudEventSource, settings, globalSettings, logger, tracer, TimeSpan.FromMinutes(5))
	{
	}

	internal DataStoreTableLogService(IServiceProvider provider, IDataStoreObjectStore objectStore, ICloudEventSource cloudEventSource, IOptionsMonitor<DataStoreSettings> settings, IOptionsMonitor<UnrealCloudDDCSettings> globalSettings, ILogger<DataStoreTableLogService> logger, Tracer tracer, TimeSpan interval)
		: base(nameof(DataStoreTableLogService), interval, new DataStoreTableLogServicePollingState(), logger)
	{
		_provider = provider;
		_objectStore = objectStore;
		_cloudEventSource = cloudEventSource;
		_settings = settings;
		_globalSettings = globalSettings;
		_logger = logger;
		_tracer = tracer;

		_startupReconcileDuration = DataStoreTelemetry.Meter.CreateHistogram<double>(
			"datastore.startup.reconcile.duration",
			unit: "ms",
			description: "Wall time of the data store startup reconcile. No traffic is served until it completes, so it has to fit inside the kubernetes startup probe budget.");
		_reconcileDuration = DataStoreTelemetry.Meter.CreateHistogram<double>(
			"datastore.reconcile.duration",
			unit: "ms",
			description: "Wall time spent reconciling one table type, including any speculative hydration it triggered.");
		_hydratedPrefixes = DataStoreTelemetry.Meter.CreateCounter<long>(
			"datastore.reconcile.hydrated_prefixes",
			description: "Prefixes successfully hydrated by the reconcile rather than lazily on first access.");
		_failedHydrations = DataStoreTelemetry.Meter.CreateCounter<long>(
			"datastore.reconcile.hydration_failures",
			description: "Prefixes the reconcile failed to hydrate. Those fall back to hydrating on first access, so a startup with these did not actually remove the stall.");

		_cloudEventSource.OnNewDataStoreSegment += OnNewDataStoreSegmentAsync;
	}

	private async void OnNewDataStoreSegmentAsync(DataStoreNewSegmentMessage message)
	{
		try
		{
			if (!Tables.IsLocal(message.Type))
			{
				return;
			}
			IDataStoreTableLog log = GetLogFor(message.KeyspaceId, message.Type, message.Prefix);
			await log.DownloadLogSegmentAsync(message.SegmentId, CancellationToken.None);
			try
			{
				await IncrementallyHydratePrefixAsync(message.Type, message.KeyspaceId, message.Prefix, message.SegmentId, CancellationToken.None);
			}
			catch (PartitionAdmissionException e) when (e.ReplayRetryScheduled)
			{
				_logger.LogInformation("Segment replay deferred for {Type} {Keyspace} {Prefix} at {SegmentId}; background retry queued: {Reason}",
					message.Type, message.KeyspaceId, message.Prefix, message.SegmentId, e.Message);
			}
		}
		catch (Exception e)
		{
			_logger.LogError(e, "Unhandled exception when processing new data store segment");
		}
	}

	public IDataStoreTableLog GetLogFor(KeyspaceId keyspaceId, TableType type, string prefix)
	{
		Tables.RequireLocal(type);
		if (string.IsNullOrEmpty(keyspaceId.ToString()))
		{
			throw new ArgumentException("Keyspace was null or empty, default keyspace should needs to have been changed to \"default\" before calling this.", nameof(keyspaceId));
		}

		switch (_globalSettings.CurrentValue.DataStoreImplementation)
		{
			case UnrealCloudDDCSettings.DataStoreImplementations.Filesystem:
				return _instances.GetOrAdd(GetKey(keyspaceId, type, prefix), key => ActivatorUtilities.CreateInstance<FilesystemDataStoreTableLog>(_provider, keyspaceId, type, prefix));
			case UnrealCloudDDCSettings.DataStoreImplementations.Redis:
				return _instances.GetOrAdd(GetKey(keyspaceId, type, prefix), key => ActivatorUtilities.CreateInstance<RedisDataStoreTableLog>(_provider, keyspaceId, type, prefix));
			default:
				throw new Exception($"Unknown DataStore implementation {_globalSettings.CurrentValue.DataStoreImplementation}");
		}
	}

	public async Task DropKeyspaceAsync(KeyspaceId keyspace, CancellationToken cancellationToken)
	{
		List<string> keysToRemove = new List<string>();
		string keyspacePrefix = keyspace.ToString();
		foreach (string key in _instances.Keys)
		{
			// check if keyspace matches
			if (key.StartsWith(keyspacePrefix, StringComparison.OrdinalIgnoreCase))
			{
				keysToRemove.Add(key);
			}
		}

		List<Task> pendingDrops = new List<Task>();
		foreach (string key in keysToRemove)
		{
			if (_instances.TryRemove(key, out IDataStoreTableLog? log))
			{
				pendingDrops.Add(log.DropPartitionAsync(cancellationToken));
			}
		}

		await Task.WhenAll(pendingDrops);
	}

	public IEnumerable<IDataStoreTableLog> GetAllLogs()
	{
		return _instances.Values;
	}

	protected override bool ShouldStartPolling()
	{
		return _settings.CurrentValue.Enabled;
	}

	public async Task ReconcilePrefixesAsync(CancellationToken cancellationToken)
	{
		// Loop across all types
		// Download any segment that might be missing
		IDataStoreTableService tableService = Tables;
		foreach (TableType type in tableService.GetLocalTableTypes())
		{
			CancellationToken token = cancellationToken;
			_logger.LogInformation("Reconciling table type \"{TableType}\"", type);

			long typeStartTimestamp = Stopwatch.GetTimestamp();
			ConcurrentDictionary<KeyspaceId, HashSet<string>> processedPrefixes = new ConcurrentDictionary<KeyspaceId, HashSet<string>>();

			int countOfRemotePrefixes = 0;
			int countOfLocalPrefixes = 0;
			// attempted versus completed - a failed prefix falls back to hydrating on first access, so a startup where they all
			// failed must not report itself as a hydrated one
			int countOfAttemptedHydrations = 0;
			int countOfHydratedRemotePrefixes = 0;
			int countOfHydratedLocalPrefixes = 0;

			void PrintProgress(int count)
			{
				if (count % 1000 == 0)
				{
					_logger.LogInformation("{Count} of prefixes processed in {Type}", count, type);
				}
			}

			{
				using DataStoreOperation span = _tracer.BeginDataStoreOperation("datastore.reconcileRemotePrefixes").SetAttribute("operation.name", "datastore.reconcileRemotePrefixes").SetAttribute("tableType", type.ToString());
				ConcurrentBag<Task<bool>> pendingHydrationTasks = new ConcurrentBag<Task<bool>>();
				try
				{
					await Parallel.ForEachAsync(_objectStore.EnumeratePrefixesAsync(type, token), new ParallelOptions { CancellationToken = token, MaxDegreeOfParallelism = _settings.CurrentValue.MaxParallelReconcileTasks }, async (entry, innertoken) =>
					{
						KeyspaceId keyspaceId = entry.keyspace;
						string prefix = entry.prefix;

						HashSet<string> prefixes = processedPrefixes.GetOrAdd(keyspaceId, id => new HashSet<string>());
						lock (prefixes)
						{
							prefixes.Add(prefix);
						}

						// make sure we have all the segments of this prefix available locally; this needs to be as fast as possible as it
						// blocks startup.
						IDataStoreTableLog log = GetLogFor(keyspaceId, type, prefix);
						_logger.LogInformation("Reconciling log entries for {Type} {Keyspace} {Prefix}", type, keyspaceId, prefix);
						await log.ReconcileLogEntriesAsync(cancellationToken: innertoken);

						SpeculativeHydrationSelection selection = SpeculativeHydration.SelectPhases(type, keyspaceId, prefix);
						if (selection.PreReady)
						{
							Interlocked.Increment(ref countOfAttemptedHydrations);
							pendingHydrationTasks.Add(SpeculativeHydration.HydratePreReadyAsync(type, keyspaceId, prefix, innertoken));
						}
						if (selection.PostReady)
						{
							SpeculativeHydration.QueuePostReady(type, keyspaceId, prefix);
						}

						//_logger.LogInformation("Finished processing log entries for {Type} {Namespace} {Prefix}", type, ns, prefix);
						int i = Interlocked.Increment(ref countOfRemotePrefixes);
						PrintProgress(i);
					});
				}
				finally
				{
					bool[] hydrationResults = await Task.WhenAll(pendingHydrationTasks);
					countOfHydratedRemotePrefixes = hydrationResults.Count(hydrated => hydrated);
				}

				span.SetAttribute("countOfPrefixes", countOfRemotePrefixes);
				span.SetAttribute("countOfHydratedPrefixes", countOfHydratedRemotePrefixes);
			}

			{
				using DataStoreOperation span = _tracer.BeginDataStoreOperation("datastore.reconcileLocalPrefixes").SetAttribute("operation.name", "datastore.reconcileLocalPrefixes").SetAttribute("tableType", type.ToString());
				// verify consistency on any prefix that only exists locally
				ConcurrentBag<Task<bool>> pendingHydrationTasks = new ConcurrentBag<Task<bool>>();
				try
				{
					await Parallel.ForEachAsync(FilesystemDataStoreTableLog.EnumeratePrefixes(_settings, type, token), new ParallelOptions { CancellationToken = token, MaxDegreeOfParallelism = _settings.CurrentValue.MaxParallelReconcileTasks },
						async (tuple, innertoken) =>
						{
							KeyspaceId keyspaceId = tuple.Item1;
							string prefix = tuple.Item2;

							bool prefixProcessed = false;
							if (processedPrefixes.TryGetValue(keyspaceId, out HashSet<string>? prefixes))
							{
								if (prefixes.TryGetValue(prefix, out _))
								{
									prefixProcessed = true;
								}
							}

							if (!prefixProcessed)
							{
								// this prefix only exists locally
								IDataStoreTableLog log = GetLogFor(keyspaceId, type, prefix);
								//_logger.LogInformation("Reconciling log entries for {Type} {Keyspace} {Prefix}", type, keyspaceId, prefix);
								await log.ReconcileLogEntriesAsync(cancellationToken: innertoken);

								//_logger.LogInformation("Hydrating log entries in {Type} {Keyspace} {Prefix}", type, keyspaceId, prefix);
								SpeculativeHydrationSelection selection = SpeculativeHydration.SelectPhases(type, keyspaceId, prefix);
								if (selection.PreReady)
								{
									Interlocked.Increment(ref countOfAttemptedHydrations);
									pendingHydrationTasks.Add(SpeculativeHydration.HydratePreReadyAsync(type, keyspaceId, prefix, innertoken));
								}
								if (selection.PostReady)
								{
									SpeculativeHydration.QueuePostReady(type, keyspaceId, prefix);
								}

								//_logger.LogInformation("Finished processing log entries for {Type} {Keyspace} {Prefix}", type, keyspaceId, prefix);
							}

							int i = Interlocked.Increment(ref countOfLocalPrefixes);
							PrintProgress(i);
						}
					);
				}
				finally
				{
					bool[] hydrationResults = await Task.WhenAll(pendingHydrationTasks);
					countOfHydratedLocalPrefixes = hydrationResults.Count(hydrated => hydrated);
				}

				// different populations: every prefix on local disk, versus only the local-only ones this pass hydrated
				span.SetAttribute("countOfPrefixes", countOfLocalPrefixes);
				span.SetAttribute("countOfHydratedLocalOnlyPrefixes", countOfHydratedLocalPrefixes);
			}

			int countOfHydratedPrefixes = countOfHydratedRemotePrefixes + countOfHydratedLocalPrefixes;
			int countOfFailedHydrations = countOfAttemptedHydrations - countOfHydratedPrefixes;
			double typeElapsedMs = Stopwatch.GetElapsedTime(typeStartTimestamp).TotalMilliseconds;
			KeyValuePair<string, object?>[] typeTags = new KeyValuePair<string, object?>[] { new("datastore.table_type", type.ToString()) };
			_reconcileDuration.Record(typeElapsedMs, typeTags);
			if (countOfHydratedPrefixes != 0)
			{
				_hydratedPrefixes.Add(countOfHydratedPrefixes, typeTags);
			}
			if (countOfFailedHydrations != 0)
			{
				_failedHydrations.Add(countOfFailedHydrations, typeTags);
				_logger.LogWarning("{CountOfFailedHydrations} of {CountOfAttemptedHydrations} {TableType} hydrations failed during the reconcile, those prefixes will be hydrated on first access instead", countOfFailedHydrations, countOfAttemptedHydrations, type);
			}

			// the remote and local counts overlap, so they are deliberately not summed into a total
			_logger.LogInformation("Done reconciling table type \"{TableType}\": {CountOfRemotePrefixes} prefixes in the object store, {CountOfLocalPrefixes} on local disk, {CountOfHydratedPrefixes} of {CountOfAttemptedHydrations} attempted hydrations completed ({CountOfHydratedRemotePrefixes} remote, {CountOfHydratedLocalPrefixes} local only), in {ElapsedMs} ms", type, countOfRemotePrefixes, countOfLocalPrefixes, countOfHydratedPrefixes, countOfAttemptedHydrations, countOfHydratedRemotePrefixes, countOfHydratedLocalPrefixes, typeElapsedMs);
		}
		//)
		;
	}

	private static string GetKey(KeyspaceId keyspace, TableType type, string prefix)
	{
		return $"{keyspace}.{type}.{prefix}";
	}

	/// <summary>
	/// A dehydration idle threshold must stay below PendingValueTTLSeconds so a not-yet-finalized write always flushes
	/// before its partition is considered idle and evicted. Warn about any policy that violates this.
	/// </summary>
	private void WarnOnUnsafeDehydrationThresholds()
	{
		if (!_settings.CurrentValue.DehydrationEnabled || !Tables.IsLocal(TableType.Ref))
		{
			return;
		}

		SpeculativeHydrationSettings speculativeHydration = _settings.CurrentValue.SpeculativeHydration;
		bool allPartitionsProtected = speculativeHydration.Enabled &&
			(SelectsEveryPartition(speculativeHydration.PreReady) || SelectsEveryPartition(speculativeHydration.PostReady));
		if (allPartitionsProtected)
		{
			_logger.LogWarning("DataStore dehydration is enabled, but speculative hydration selects every Ref partition. No Ref partitions are eligible for dehydration until both speculative phases are narrowed or disabled.");
		}

		UnrealCloudDDCSettings globalSettings = _provider.GetRequiredService<IOptionsMonitor<UnrealCloudDDCSettings>>().CurrentValue;
		// it's okay to dehydrate more aggressively when using redis as pending writes always reside there
		bool pendingWritesCanBeLost = globalSettings.DataStoreImplementation != UnrealCloudDDCSettings.DataStoreImplementations.Redis;

		TimeSpan pendingValueTtl = TimeSpan.FromSeconds(_settings.CurrentValue.PendingValueTTLSeconds);
		NamespaceSettings namespaceSettings = _provider.GetRequiredService<IOptionsMonitor<NamespaceSettings>>().CurrentValue;
		foreach (KeyValuePair<string, NamespacePolicy> pair in namespaceSettings.Policies)
		{
			TimeSpan? threshold = pair.Value.DehydrationIdleThreshold;
			if (pendingWritesCanBeLost && threshold.HasValue && threshold.Value >= pendingValueTtl)
			{
				_logger.LogWarning("Namespace policy \"{Namespace}\" has a DehydrationIdleThreshold ({Threshold}) that is not below PendingValueTTLSeconds ({PendingValueTTL}). Pending writes could be dehydrated before they flush - lower the threshold.", pair.Key, threshold.Value, pendingValueTtl);
			}
		}
	}

	private static bool SelectsEveryPartition(SpeculativeHydrationPhaseSettings phase)
	{
		return phase.Mode == SpeculativeHydrationMode.All ||
			(phase.Mode == SpeculativeHydrationMode.AllowList && phase.AllowList.Exists(selector => selector.Namespace == "*" && selector.Bucket == "*"));
	}

	protected override async Task OnStartingAsync(DataStoreTableLogServicePollingState state, CancellationToken cancellationToken)
	{
		if (!_settings.CurrentValue.Enabled)
		{
			return;
		}

		WarnOnUnsafeDehydrationThresholds();
		
		using DataStoreOperation _ = _tracer.BeginDataStoreOperation("datastore.startup").SetAttribute("operation.name", "datastore.startup");

		int configuredParallelism = _settings.CurrentValue.MaxParallelReconcileTasks;
		_logger.LogInformation("Starting data store reconcile with object store; prefix parallelism {PrefixParallelism}, processors {ProcessorCount}",
			configuredParallelism == -1 ? Environment.ProcessorCount : configuredParallelism, Environment.ProcessorCount);

		using CancellationTokenSource startup = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken, StoppingToken,
			_provider.GetService<IHostApplicationLifetime>()?.ApplicationStopping ?? CancellationToken.None);
		long startTimestamp = Stopwatch.GetTimestamp();
		string outcome = "failed";
		try
		{
			startup.Token.ThrowIfCancellationRequested();
			using (AmazonS3Store.DataStoreStartupScope retryScope = new(startup.Token))
			{
				await ReconcilePrefixesAsync(startup.Token);
			}
			startup.Token.ThrowIfCancellationRequested();
			SpeculativeHydration.WarnAboutUnmatchedAllowListEntries();

			// Kestrel starts after this service; mandatory reconciliation gates readiness.
			_flushSweep.Start();
			outcome = "success";
		}
		catch (OperationCanceledException) when (startup.IsCancellationRequested)
		{
			outcome = "cancelled";
			throw;
		}
		catch (Exception exception)
		{
			_logger.LogError(exception, "Data store startup reconcile failed");
			throw;
		}
		finally
		{
			double elapsedMs = Stopwatch.GetElapsedTime(startTimestamp).TotalMilliseconds;
			_startupReconcileDuration.Record(elapsedMs, new KeyValuePair<string, object?>("outcome", outcome));
			_logger.LogInformation("Data store startup reconcile ended with {Outcome} after {ElapsedMs} ms", outcome, elapsedMs);
		}
	}

	private async Task IncrementallyHydratePrefixAsync(TableType type, KeyspaceId keyspace, string prefix, DataStoreSegmentId segmentId, CancellationToken cancellationToken)
	{
		IDataStoreTableService tableService = Tables;
		await tableService.IncrementallyHydratePrefixAsync(type, keyspace, prefix, segmentId, cancellationToken);
	}

	protected override async Task OnStoppingAsync(DataStoreTableLogServicePollingState state, CancellationToken cancellationToken)
	{
		try
		{
			await _flushSweep.StopAsync();
			DataStoreRetentionService? retention = _provider.GetService<DataStoreRetentionService>();
			if (retention != null)
			{
				await retention.StopAsync(cancellationToken);
			}

			if (!_settings.CurrentValue.Enabled)
			{
				return;
			}

			// Kestrel can still be serving during this hook. Refresh admission closes during drain, but
			// rejected maintenance must not fail reads. The poll has already joined before this hook runs.
			List<Exception>? failures = null;
			try
			{
				DataStoreRefreshService? refreshes = _provider.GetService<DataStoreRefreshService>();
				if (refreshes != null)
				{
					await refreshes.DrainAsync(cancellationToken);
				}
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				// DrainAsync cancelled queued work and joined executing callbacks. Flush their open segments too.
			}
			finally
			{
				// Enumerate AFTER drain: accepted callbacks can create logs. Attempt every flush, even if a
				// different log fails or the deadline expires during an upload.
				foreach (IDataStoreTableLog tableLog in GetAllLogs())
				{
					try
					{
						await DataStoreFlush.FlushAsync(tableLog, "shutdown");
					}
					catch (Exception exception)
					{
						_logger.LogError(exception, "Final DataStore flush failed for {Type} {Keyspace} {Prefix}", tableLog.Type, tableLog.Keyspace, tableLog.Prefix);
						(failures ??= new()).Add(exception);
					}
				}
			}

			if (failures != null)
			{
				throw new AggregateException("One or more DataStore logs failed their final flush", failures);
			}
		}
		finally
		{
			_flushSweep.Dispose();
		}
	}

	public override async Task<bool> OnPollAsync(DataStoreTableLogServicePollingState state, CancellationToken cancellationToken)
	{
		if (!_settings.CurrentValue.Enabled || !_flushSweep.TryBegin())
		{
			return false;
		}

		int attempted = 0;
		int failed = 0;
		using CancellationTokenSource stopping = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken, _flushSweep.StoppingToken);
		try
		{
			foreach (IDataStoreTableLog tableLog in GetAllLogs())
			{
				if (stopping.IsCancellationRequested)
				{
					break;
				}
				attempted++;
				try
				{
					await DataStoreFlush.FlushAsync(tableLog, "periodic");
				}
				catch (Exception exception)
				{
					failed++;
					_logger.LogError(exception, "DataStore flush failed for {Type} {Keyspace} {Prefix}", tableLog.Type, tableLog.Keyspace, tableLog.Prefix);
				}
			}
			return true;
		}
		finally
		{
			string outcome = stopping.IsCancellationRequested ? "cancelled" : failed == 0 ? "completed" : "partial_failure";
			_logger.LogInformation("DataStore flush sweep {Outcome}: {Attempted} logs attempted, {Failed} failed", outcome, attempted, failed);
			_flushSweep.End(outcome);
		}
	}

	/// <summary>
	/// Decides whether a partition is eligible for dehydration based on its table type and the owning namespace's policy.
	/// Zero <see cref="NamespacePolicy.DehydrationIdleThreshold"/> means never dehydrate. A partition selected for either
	/// speculative phase is resident by policy and is therefore protected as well.
	/// </summary>
	public static bool ShouldDehydratePartition(TableType type, bool globalEnabled, bool protectedFromDehydration, NamespacePolicy policy, out TimeSpan idleThreshold)
	{
		idleThreshold = policy.DehydrationIdleThreshold ?? TimeSpan.Zero;
		return globalEnabled && type == TableType.Ref && !protectedFromDehydration && policy.DehydrationIdleThreshold.HasValue && !policy.DehydrationIdleThreshold.Equals(TimeSpan.Zero);
	}
}
