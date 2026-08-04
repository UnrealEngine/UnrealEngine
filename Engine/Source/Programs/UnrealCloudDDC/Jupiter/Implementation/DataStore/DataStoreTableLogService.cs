// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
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
	public IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> GetEntriesAsync(DataStoreSegmentId? startSegment = null, CancellationToken cancellationToken = default);
	Task<byte[]?> ReadRecentValueAsync(DataStorePartitionKey key);
	public Task FlushAsync();
	Task DownloadLogSegmentAsync(DataStoreSegmentId segmentId, CancellationToken cancellationToken);

	public Task ReconcileLogEntriesAsync(bool allowUploads = true, CancellationToken cancellationToken = default);

	/// <summary>
	/// Reconcile this prefix against an already known set of remote files
	/// </summary>
	public Task ReconcileLogEntriesAsync(IReadOnlyList<DataStoreFile> knownRemoteFiles, bool allowUploads = true, CancellationToken cancellationToken = default);
	public Task DropPartitionAsync(CancellationToken cancellationToken);
	public Task<bool> RunGarbageCollectionAsync(CancellationToken cancellationToken);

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
		//await Parallel.ForEachAsync(tableService.GetTableTypes(), cancellationToken, async (type, token) =>
		foreach (TableType type in tableService.GetTableTypes())
		{
			CancellationToken token = cancellationToken;
			_logger.LogInformation("Reconciling table type \"{TableType}\"", type);

			ConcurrentDictionary<KeyspaceId, HashSet<string>> processedPrefixes = new ConcurrentDictionary<KeyspaceId, HashSet<string>>();

			int countOfRemotePrefixes = 0;
			int countOfLocalPrefixes = 0;

			void PrintProgress(int count)
			{
				if (count % 1000 == 0)
				{
					_logger.LogInformation("{Count} of prefixes processed in {Type}", count, type);
				}
			}

			// fetch prefixes from the object store
			// only hydrate the blob and cid tables as these always needs to be available for performance reasons, refs can be dynamically hydrated
			bool shouldHydrate = ShouldTypeHydrate(type);

			bool ShouldTypeHydrate(TableType tableType)
			{
				switch (tableType)
				{
					case TableType.Blob:
					case TableType.Cid:
						return true;
					case TableType.Ref:
						return false;
					default:
						throw new ArgumentOutOfRangeException(nameof(tableType), tableType, null);
				}
			}

			{
				using TelemetrySpan span = _tracer.BuildDataStoreSpan("datastore.reconcileRemotePrefixes").SetAttribute("operation.name", "datastore.reconcileRemotePrefixes").SetAttribute("tableType", type.ToString());
				ConcurrentBag<Task> pendingHydrationTasks = new ConcurrentBag<Task>();
				await Parallel.ForEachAsync(_objectStore.EnumeratePrefixesWithFilesAsync(type, token), new ParallelOptions { CancellationToken = token, MaxDegreeOfParallelism = _settings.CurrentValue.MaxParallelReconcileTasks }, async (listing, innertoken) =>
				{
					KeyspaceId keyspaceId = listing.Keyspace;
					string prefix = listing.Prefix;

					HashSet<string> prefixes = processedPrefixes.GetOrAdd(keyspaceId, id => new HashSet<string>());
					lock (prefixes)
					{
						prefixes.Add(prefix);
					}

					// this makes sure we have all the segments of each prefix available locally, this needs to be as fast as possible as it will block startup
					// the segment listing for the prefix was already fetched in bulk above so the prefix reconciles without making its own object store call
					IDataStoreTableLog log = GetLogFor(keyspaceId, type, prefix);
					_logger.LogInformation("Reconciling log entries for {Type} {Keyspace} {Prefix}", type, keyspaceId, prefix);
					await log.ReconcileLogEntriesAsync(listing.Files, cancellationToken: innertoken);

					if (shouldHydrate)
					{
						//_logger.LogInformation("Hydrating log entries in {Type} {Keyspace} {Prefix}", type, keyspaceId, prefix);
						// we start all the hydration tasks in parallel and wait for them after wards
						pendingHydrationTasks.Add(HydratePrefixAsync(type, keyspaceId, prefix, innertoken));
					}

					//_logger.LogInformation("Finished processing log entries for {Type} {Namespace} {Prefix}", type, ns, prefix);
					int i = Interlocked.Increment(ref countOfRemotePrefixes);
					PrintProgress(i);
				});

				span.SetAttribute("countOfPrefixes", countOfRemotePrefixes);

				await Task.WhenAll(pendingHydrationTasks);
			}

			{
				using TelemetrySpan span = _tracer.BuildDataStoreSpan("datastore.reconcileLocalPrefixes").SetAttribute("operation.name", "datastore.reconcileLocalPrefixes").SetAttribute("tableType", type.ToString());
				// verify consistency on any prefix that only exists locally
				ConcurrentBag<Task> pendingHydrationTasks = new ConcurrentBag<Task>();
				await Parallel.ForEachAsync(FilesystemDataStoreTableLog.EnumeratePrefixes(_settings, type, token), token,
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
							if (shouldHydrate)
							{
								pendingHydrationTasks.Add(HydratePrefixAsync(type, keyspaceId, prefix, innertoken));
							}

							//_logger.LogInformation("Finished processing log entries for {Type} {Keyspace} {Prefix}", type, keyspaceId, prefix);
						}

						int i = Interlocked.Increment(ref countOfLocalPrefixes);
						PrintProgress(i);
					}
				);
				span.SetAttribute("countOfPrefixes", countOfLocalPrefixes);

				await Task.WhenAll(pendingHydrationTasks);
			}
			
			_logger.LogInformation("Done reconciling table type \"{TableType}\"", type);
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
	/// before its partition is considered idle and evicted. Warn about any configured policy that violates this.
	/// </summary>
	private void WarnOnUnsafeDehydrationThresholds()
	{
		if (!_settings.CurrentValue.DehydrationEnabled)
		{
			return;
		}

		UnrealCloudDDCSettings globalSettings = _provider.GetRequiredService<IOptionsMonitor<UnrealCloudDDCSettings>>().CurrentValue;
		// it's okay to dehydrate more aggressively when using redis as pending writes always reside there
		if (globalSettings.DataStoreImplementation == UnrealCloudDDCSettings.DataStoreImplementations.Redis)
		{
			return;
		}

		TimeSpan pendingValueTtl = TimeSpan.FromSeconds(_settings.CurrentValue.PendingValueTTLSeconds);
		NamespaceSettings namespaceSettings = _provider.GetRequiredService<IOptionsMonitor<NamespaceSettings>>().CurrentValue;
		foreach (KeyValuePair<string, NamespacePolicy> pair in namespaceSettings.Policies)
		{
			TimeSpan? threshold = pair.Value.DehydrationIdleThreshold;
			if (threshold.HasValue && threshold.Value >= pendingValueTtl)
			{
				_logger.LogWarning("Namespace policy \"{Namespace}\" has a DehydrationIdleThreshold ({Threshold}) that is not below PendingValueTTLSeconds ({PendingValueTTL}). Pending writes could be dehydrated before they flush - lower the threshold.", pair.Key, threshold.Value, pendingValueTtl);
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
		
		using TelemetrySpan _ = _tracer.BuildDataStoreSpan("datastore.startup").SetAttribute("operation.name", "datastore.startup");

		_logger.LogInformation("Starting data store reconcile with object store");

		// Download any missing log entry on startup
		await ReconcilePrefixesAsync(CancellationToken.None);

		_logger.LogInformation("Finished data store reconcile with object store");

	}

	private async Task HydratePrefixAsync(TableType type, KeyspaceId keyspace, string prefix, CancellationToken cancellationToken)
	{
		IDataStoreTableService tableService = _provider.GetRequiredService<IDataStoreTableService>();
		await tableService.HydratePrefixAsync(type, keyspace, prefix, cancellationToken);
	}

	private async Task IncrementallyHydratePrefixAsync(TableType type, KeyspaceId keyspace, string prefix, DataStoreSegmentId segmentId, CancellationToken cancellationToken)
	{
		IDataStoreTableService tableService = _provider.GetRequiredService<IDataStoreTableService>();
		await tableService.IncrementallyHydratePrefixAsync(type, keyspace, prefix, segmentId, cancellationToken);
	}

	protected override async Task OnStopping(DataStoreTableLogServicePollingState state)
	{
		if (!_settings.CurrentValue.Enabled)
		{
			return;
		}

		foreach (IDataStoreTableLog tableLog in GetAllLogs())
		{
			/*if (cancellationToken.IsCancellationRequested)
			{
				break;
			}*/

			// flush all writes and set the log into a readonly state
			await tableLog.FlushAsync();
				
			// TODO: Set table into readonly mode
			//await tableLog.StopAsync(cancellationToken);
		}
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

			if (!ShouldDehydratePartition(tableLog.Type, _settings.CurrentValue.DehydrationEnabled, policy, out TimeSpan idleThreshold))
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
	/// Zero <see cref="NamespacePolicy.DehydrationIdleThreshold"/> means the namespace should never be dehydrated.
	/// </summary>
	public static bool ShouldDehydratePartition(TableType type, bool globalEnabled, NamespacePolicy policy, out TimeSpan idleThreshold)
	{
		idleThreshold = policy.DehydrationIdleThreshold ?? TimeSpan.Zero;
		return globalEnabled && type == TableType.Ref && policy.DehydrationIdleThreshold.HasValue && !policy.DehydrationIdleThreshold.Equals(TimeSpan.Zero);
	}
}