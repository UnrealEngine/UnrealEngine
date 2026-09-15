// Copyright Epic Games, Inc. All Rights Reserved.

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
	public IDataStoreTableLog GetLogFor(KeyspaceId keyspaceId, TableType type, string prefix);
	public Task DropKeyspaceAsync(KeyspaceId keyspace, CancellationToken cancellationToken);
}

public class DataStoreTableLogServicePollingState
{
}

public class DataStoreTableLogService : PollingService<DataStoreTableLogServicePollingState>, IDataStoreTableLogService
{
	private readonly IServiceProvider _provider;
	private readonly IDataStoreObjectStore _objectStore;
	private readonly ICloudEventSource _cloudEventSource;
	private readonly IOptionsMonitor<DataStoreSettings> _settings;
	private readonly IOptionsMonitor<UnrealCloudDDCSettings> _globalSettings;
	private readonly ILogger<DataStoreTableLogService> _logger;
	private readonly Tracer _tracer;
	// nothing is scraped during the reconcile itself as it runs before kestrel binds, so these are all recorded once it is over
	private readonly Histogram<double> _startupReconcileDuration;
	private readonly Histogram<double> _reconcileDuration;
	private readonly Counter<long> _hydratedPrefixes;
	private readonly Counter<long> _failedHydrations;

	private readonly ConcurrentDictionary<string, IDataStoreTableLog> _instances = new ConcurrentDictionary<string, IDataStoreTableLog>();

	public DataStoreTableLogService(IServiceProvider provider, IDataStoreObjectStore objectStore, ICloudEventSource cloudEventSource, IOptionsMonitor<DataStoreSettings> settings, IOptionsMonitor<UnrealCloudDDCSettings> globalSettings, ILogger<DataStoreTableLogService> logger, Tracer tracer) : base("DataStoreTableLogService", TimeSpan.FromMinutes(5), new DataStoreTableLogServicePollingState(), logger)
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
			IDataStoreTableLog log = GetLogFor(message.KeyspaceId, message.Type, message.Prefix);
			await log.DownloadLogSegmentAsync(message.SegmentId, CancellationToken.None);
			await IncrementallyHydratePrefixAsync(message.Type, message.KeyspaceId, message.Prefix, message.SegmentId, CancellationToken.None);
		}
		catch (Exception e)
		{
			_logger.LogError(e, "Unhandled exception when processing new data store segment");
		}
	}

	public IDataStoreTableLog GetLogFor(KeyspaceId keyspaceId, TableType type, string prefix)
	{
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
		IDataStoreTableService tableService = _provider.GetRequiredService<IDataStoreTableService>();
		INamespacePolicyResolver policyResolver = _provider.GetRequiredService<INamespacePolicyResolver>();
		bool speculativeHydrationEnabled = _settings.CurrentValue.SpeculativeHydrationEnabled;

		// MaxParallelReconcileTasks bounds the reconcile but not the hydrations it starts, and a ref partition can be multiple
		// GB with a transient copy of it held while the bulk load builds. One limiter shared by both passes and all table
		// types, so what is capped is the total in flight.
		int maxParallelHydrations = _settings.CurrentValue.MaxParallelHydrationTasks;
		using SemaphoreSlim hydrationLimiter = new SemaphoreSlim(maxParallelHydrations <= 0 ? int.MaxValue : maxParallelHydrations);

		//await Parallel.ForEachAsync(tableService.GetTableTypes(), cancellationToken, async (type, token) =>
		foreach (TableType type in tableService.GetTableTypes())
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

					if (ShouldHydratePrefix(type, keyspaceId, policyResolver, speculativeHydrationEnabled, _logger))
					{
						//_logger.LogInformation("Hydrating log entries in {Type} {Keyspace} {Prefix}", type, keyspaceId, prefix);
						// we start all the hydration tasks in parallel and wait for them after wards
						Interlocked.Increment(ref countOfAttemptedHydrations);
						pendingHydrationTasks.Add(HydratePrefixBoundedAsync(type, keyspaceId, prefix, hydrationLimiter, innertoken));
					}

					//_logger.LogInformation("Finished processing log entries for {Type} {Namespace} {Prefix}", type, ns, prefix);
					int i = Interlocked.Increment(ref countOfRemotePrefixes);
					PrintProgress(i);
				});

				bool[] hydrationResults = await Task.WhenAll(pendingHydrationTasks);
				countOfHydratedRemotePrefixes = hydrationResults.Count(hydrated => hydrated);

				span.SetAttribute("countOfPrefixes", countOfRemotePrefixes);
				span.SetAttribute("countOfHydratedPrefixes", countOfHydratedRemotePrefixes);
			}

			{
				using DataStoreOperation span = _tracer.BeginDataStoreOperation("datastore.reconcileLocalPrefixes").SetAttribute("operation.name", "datastore.reconcileLocalPrefixes").SetAttribute("tableType", type.ToString());
				// verify consistency on any prefix that only exists locally
				ConcurrentBag<Task<bool>> pendingHydrationTasks = new ConcurrentBag<Task<bool>>();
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
							if (ShouldHydratePrefix(type, keyspaceId, policyResolver, speculativeHydrationEnabled, _logger))
							{
								Interlocked.Increment(ref countOfAttemptedHydrations);
								pendingHydrationTasks.Add(HydratePrefixBoundedAsync(type, keyspaceId, prefix, hydrationLimiter, innertoken));
							}

							//_logger.LogInformation("Finished processing log entries for {Type} {Keyspace} {Prefix}", type, keyspaceId, prefix);
						}

						int i = Interlocked.Increment(ref countOfLocalPrefixes);
						PrintProgress(i);
					}
				);
				bool[] hydrationResults = await Task.WhenAll(pendingHydrationTasks);
				countOfHydratedLocalPrefixes = hydrationResults.Count(hydrated => hydrated);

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
	/// before its partition is considered idle and evicted. Warn about any policy that violates this, or that sets a
	/// threshold which <see cref="NamespacePolicy.SpeculativelyHydrateOnStartup"/> then makes unreachable.
	/// </summary>
	private void WarnOnUnsafeDehydrationThresholds()
	{
		if (!_settings.CurrentValue.DehydrationEnabled)
		{
			return;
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

			if (_settings.CurrentValue.SpeculativeHydrationEnabled && pair.Value.SpeculativelyHydrateOnStartup && threshold.HasValue && threshold.Value != TimeSpan.Zero)
			{
				_logger.LogWarning("Namespace policy \"{Namespace}\" sets both SpeculativelyHydrateOnStartup and a non-zero DehydrationIdleThreshold ({Threshold}). Dehydration is disabled for this namespace - set DehydrationIdleThreshold to 0 to make the configuration explicit.", pair.Key, threshold.Value);
			}
		}
	}

	protected override async Task OnStartingAsync(DataStoreTableLogServicePollingState state)
	{
		if (!_settings.CurrentValue.Enabled)
		{
			return;
		}

		WarnOnUnsafeDehydrationThresholds();
		
		using DataStoreOperation _ = _tracer.BeginDataStoreOperation("datastore.startup").SetAttribute("operation.name", "datastore.startup");

		_logger.LogInformation("Starting data store reconcile with object store");

		long startTimestamp = Stopwatch.GetTimestamp();

		// Download any missing log entry on startup
		await ReconcilePrefixesAsync(CancellationToken.None);

		double elapsedMs = Stopwatch.GetElapsedTime(startTimestamp).TotalMilliseconds;
		_startupReconcileDuration.Record(elapsedMs);

		// kestrel is the last hosted service to start, so nothing is served until this returns - this duration is what the
		// kubernetes startup probe budget has to cover
		_logger.LogInformation("Finished data store reconcile with object store in {ElapsedMs} ms", elapsedMs);
	}

	/// <summary>
	/// Resolves <see cref="ShouldSpeculativelyHydrate"/> for a single prefix. A keyspace with no namespace policy resolves to
	/// "do not hydrate" rather than throwing, as this runs inside host.Start() where a throw crash loops the pod.
	/// </summary>
	public static bool ShouldHydratePrefix(TableType type, KeyspaceId keyspace, INamespacePolicyResolver policyResolver, bool speculativeHydrationEnabled, ILogger logger)
	{
		if (type != TableType.Ref)
		{
			// blob and cid keyspaces are storage pools rather than namespaces, so a policy lookup for them would either throw
			// or silently pick up a "*" policy
			return true;
		}

		NamespacePolicy policy;
		try
		{
			// for Ref tables the keyspace is the namespace (see KeyspaceId.FromNamespace), so this round-trips exactly
			policy = policyResolver.GetPoliciesForNs(keyspace.ToNamespaceId());
		}
		catch (NamespaceNotFoundException)
		{
			// a namespace removed from the config, or a stale local directory - the local pass enumerates raw directory names
			logger.LogDebug("No namespace policy found for keyspace \"{Keyspace}\", its {Type} prefixes will not be speculatively hydrated", keyspace, type);
			return false;
		}

		return ShouldSpeculativelyHydrate(type, speculativeHydrationEnabled, policy);
	}

	private async Task HydratePrefixAsync(TableType type, KeyspaceId keyspace, string prefix, CancellationToken cancellationToken)
	{
		IDataStoreTableService tableService = _provider.GetRequiredService<IDataStoreTableService>();
		await tableService.HydratePrefixAsync(type, keyspace, prefix, cancellationToken);
	}

	/// <summary>
	/// Hydrates one prefix while holding <paramref name="limiter"/>, returning whether it succeeded. Never faults: one
	/// unreadable partition must not fail host startup, it stays cold and hydrates on first access instead. Not faulting is
	/// also what keeps the caller's Task.WhenAll from disposing the limiter out from under a task still holding it.
	/// </summary>
	private async Task<bool> HydratePrefixBoundedAsync(TableType type, KeyspaceId keyspace, string prefix, SemaphoreSlim limiter, CancellationToken cancellationToken)
	{
		try
		{
			await limiter.WaitAsync(cancellationToken);
			try
			{
				await HydratePrefixAsync(type, keyspace, prefix, cancellationToken);
				return true;
			}
			finally
			{
				limiter.Release();
			}
		}
		catch (ObjectDisposedException)
		{
			// the limiter is scoped to the reconcile, so it is already gone if a pass threw - that failure is the one to report
			_logger.LogDebug("Abandoned hydration of {Type} {Keyspace} {Prefix} because the reconcile it belonged to failed", type, keyspace, prefix);
			return false;
		}
		catch (Exception e)
		{
			_logger.LogError(e, "Failed to hydrate {Type} {Keyspace} {Prefix} during the reconcile, it will be hydrated on first access instead", type, keyspace, prefix);
			return false;
		}
	}

	private async Task IncrementallyHydratePrefixAsync(TableType type, KeyspaceId keyspace, string prefix, DataStoreSegmentId segmentId, CancellationToken cancellationToken)
	{
		IDataStoreTableService tableService = _provider.GetRequiredService<IDataStoreTableService>();
		await tableService.IncrementallyHydratePrefixAsync(type, keyspace, prefix, segmentId, cancellationToken);
	}

	protected override async Task OnStoppingAsync(DataStoreTableLogServicePollingState state, CancellationToken cancellationToken)
	{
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
					await tableLog.FlushAsync();
				}
				catch (Exception exception)
				{
					_logger.LogError(exception, "Final DataStore flush failed for {Type} {Keyspace} {Prefix}", tableLog.Type, tableLog.Keyspace, tableLog.Prefix);
					(failures ??= new()).Add(exception);
				}
			}
		}
		if (failures != null) { throw new AggregateException("One or more DataStore logs failed their final flush", failures); }
	}

	public override async Task<bool> OnPollAsync(DataStoreTableLogServicePollingState state, CancellationToken cancellationToken)
	{
		if (!_settings.CurrentValue.Enabled)
		{
			return false;
		}

		foreach (IDataStoreTableLog tableLog in GetAllLogs())
		{
			if (cancellationToken.IsCancellationRequested)
			{
				break;
			}

			await tableLog.FlushAsync();
		}

		IDataStoreTableService tableService = _provider.GetRequiredService<IDataStoreTableService>();

		foreach (IDataStoreTableLog tableLog in GetAllLogs())
		{
			if (cancellationToken.IsCancellationRequested)
			{
				break;
			}

			await tableService.RunGarbageCollectionAsync(tableLog.Type, tableLog.Keyspace, tableLog.Prefix, cancellationToken);
		}

		// Dehydrate idle Ref partitions to reclaim memory.
		if (!_settings.CurrentValue.DehydrationEnabled)
		{
			return true;
		}

		INamespacePolicyResolver policyResolver = _provider.GetRequiredService<INamespacePolicyResolver>();
		foreach (IDataStoreTableLog tableLog in GetAllLogs())
		{
			if (cancellationToken.IsCancellationRequested)
			{
				break;
			}

			if (tableLog.Type != TableType.Ref)
			{
				// only Ref partitions are dehydrated, blob and cid are kept hydrated for performance
				continue;
			}

			NamespacePolicy policy;
			try
			{
				// for Ref tables the keyspace is the namespace (see KeyspaceId.FromNamespace), so this round-trips exactly
				policy = policyResolver.GetPoliciesForNs(tableLog.Keyspace.ToNamespaceId());
			}
			catch (NamespaceNotFoundException)
			{
				// unknown namespace
				continue;
			}

			if (!ShouldDehydratePartition(tableLog.Type, _settings.CurrentValue.DehydrationEnabled, _settings.CurrentValue.SpeculativeHydrationEnabled, policy, out TimeSpan idleThreshold))
			{
				continue;
			}

			bool dehydrated = await tableService.DehydratePrefixIfIdleAsync(tableLog.Type, tableLog.Keyspace, tableLog.Prefix, idleThreshold, cancellationToken);
			if (dehydrated)
			{
				_logger.LogInformation("Dehydrated idle partition {Type} {Keyspace} {Prefix} after {IdleThreshold} of inactivity", tableLog.Type, tableLog.Keyspace, tableLog.Prefix, idleThreshold);
			}
		}

		return true;
	}

	/// <summary>
	/// Decides whether a partition is eligible for dehydration based on its table type and the owning namespace's policy.
	/// Zero <see cref="NamespacePolicy.DehydrationIdleThreshold"/> means never dehydrate, and an effective
	/// <see cref="NamespacePolicy.SpeculativelyHydrateOnStartup"/> means the same: hydrating every partition at startup only
	/// to throw it away again is wasted, and worse, a speculative hydration never runs BeginOperation so the idle timer still
	/// reads from construction time - a long enough startup wave would let the first poll evict partitions that never served
	/// a request. Taking <paramref name="speculativeHydrationEnabled"/> too keeps the kill switch a complete revert.
	/// </summary>
	public static bool ShouldDehydratePartition(TableType type, bool globalEnabled, bool speculativeHydrationEnabled, NamespacePolicy policy, out TimeSpan idleThreshold)
	{
		idleThreshold = policy.DehydrationIdleThreshold ?? TimeSpan.Zero;
		bool hydratedOnStartup = ShouldSpeculativelyHydrate(TableType.Ref, speculativeHydrationEnabled, policy);
		return globalEnabled && type == TableType.Ref && !hydratedOnStartup && policy.DehydrationIdleThreshold.HasValue && !policy.DehydrationIdleThreshold.Equals(TimeSpan.Zero);
	}

	/// <summary>
	/// Decides whether a partition is hydrated during the reconcile rather than lazily on first access. Blob and Cid always
	/// are - they need to be resident for lookups to be fast, and their prefix is a single hex shard byte so there are only
	/// 256 small partitions per keyspace. Ref prefixes are one per bucket, client chosen with no upper bound and can hold
	/// tens of millions of entries, so they need the opt in.
	/// </summary>
	public static bool ShouldSpeculativelyHydrate(TableType type, bool globalEnabled, NamespacePolicy policy)
	{
		switch (type)
		{
			case TableType.Blob:
			case TableType.Cid:
				return true;
			case TableType.Ref:
				return globalEnabled && policy.SpeculativelyHydrateOnStartup;
			default:
				throw new ArgumentOutOfRangeException(nameof(type), type, null);
		}
	}
}