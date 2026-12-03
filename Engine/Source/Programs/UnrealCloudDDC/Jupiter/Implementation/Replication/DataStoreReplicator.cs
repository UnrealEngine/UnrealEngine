// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.DataStore;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace Jupiter.Implementation;

/// <summary>Owns a configured source and independently scheduled Ref namespace and CID pool passes.</summary>
public class DataStoreReplicator : IReplicator
{
	private readonly HttpClient _httpClient;
	private readonly DataStoreNamespaceReplicator[] _namespaces;
	private bool _disposed;

	public DataStoreReplicator(ReplicatorSettings replicatorSettings, ClusterSettings clusterSettings, IHttpClientFactory httpClientFactory, ReplicatorStateStore stateStore, IServiceCredentials serviceCredentials, ILogger<DataStoreReplicator> logger, Meter meter, DataStoreMergeImporter mergeImporter, INamespacePolicyResolver namespacePolicyResolver, IDataStoreObjectStore objectStore, IOptionsMonitor<NamespaceSettings> namespaceSettings, TimeProvider? clock = null)
	{
		NamespaceId[] namespaces = replicatorSettings.ParseNamespaceSelection().Resolve(namespaceSettings.CurrentValue.Policies.Keys, out string[] unmatchedSelectors);
		TableType[] types = replicatorSettings.ResolveDataStoreTables().Where(mergeImporter.SupportsTable).ToArray();
		if (!Enum.IsDefined(replicatorSettings.DataStoreReplicationMode) || replicatorSettings.MaxSegmentAge <= TimeSpan.Zero)
		{
			throw new ArgumentException("DataStore replication requires a known mode and positive MaxSegmentAge.", nameof(replicatorSettings));
		}
		Uri address = replicatorSettings.SourceSite == null ? new Uri(replicatorSettings.ConnectionString) :
			clusterSettings.Peers.FirstOrDefault(peer => peer.Name == replicatorSettings.SourceSite && peer.Endpoints.Count > 0)?.Endpoints.First().Url
			?? throw new ArgumentException($"No replicator source address for peer {replicatorSettings.SourceSite}.", nameof(clusterSettings));
		_httpClient = httpClientFactory.CreateClient();
		_httpClient.BaseAddress = address;
		List<DataStoreNamespaceReplicator> contexts = new();
		object jobsLock = new();
		try
		{
			Dictionary<KeyspaceId, DataStoreReplicationJob> cidJobs = new();
			foreach (NamespaceId ns in namespaces)
			{
				DataStoreNamespaceReplicator context = new(replicatorSettings, ns, types, jobsLock, _httpClient, stateStore, serviceCredentials, logger, meter, mergeImporter, namespacePolicyResolver, objectStore, clock ?? TimeProvider.System);
				contexts.Add(context);
				if (types.Contains(TableType.Cid) && context.CidKeyspace is KeyspaceId pool)
				{
					if (cidJobs.TryGetValue(pool, out DataStoreReplicationJob? shared))
					{
						context.ShareCidJob(shared);
					}
					else
					{
						cidJobs.Add(pool, context.Jobs.Single(job => job.Type == TableType.Cid));
					}
				}
			}
			_namespaces = contexts.ToArray();
			DataStoreReplicationJob[] jobs = Jobs.ToArray();
			int budget = replicatorSettings.ResolveDataStoreBudget(jobs.Length, namespaces.Length);
			logger.LogInformation("DataStore replicator {Name}: selectors {Selectors} resolved to namespaces {Namespaces}; {JobCount} jobs share {Budget} workers",
				replicatorSettings.ReplicatorName, String.Join(",", replicatorSettings.NamespacesToReplicate ?? new() { replicatorSettings.NamespaceToReplicate }), String.Join(",", namespaces), jobs.Length, budget);
			foreach ((KeyspaceId pool, DataStoreReplicationJob job) in cidJobs)
			{
				logger.LogInformation("DataStore replicator {Name}: CID pool {Pool} includes namespace members {Namespaces}",
					replicatorSettings.ReplicatorName, pool, String.Join(",", job.Namespaces.Select(context => context.Info.NamespaceToReplicate)));
			}
			foreach (string selector in unmatchedSelectors)
			{
				logger.LogWarning("DataStore replicator {Name}: namespace selector {Selector} matched no eligible namespaces in the positive selection", replicatorSettings.ReplicatorName, selector);
			}
			for (int index = 0; index < jobs.Length; index++)
			{
				DataStoreReplicationJob job = jobs[index];
				job.Workers = budget / jobs.Length + (index < budget % jobs.Length ? 1 : 0);
				logger.LogInformation("DataStore replicator {Name}: {JobCount} jobs share {Budget} workers; {Namespaces}/{TableType} reserves {Workers}", replicatorSettings.ReplicatorName, jobs.Length, budget, String.Join(",", job.Namespaces.Select(context => context.Info.NamespaceToReplicate)), job.Type, job.Workers);
			}
		}
		catch
		{
			foreach (DataStoreNamespaceReplicator context in contexts)
			{
				context.Dispose();
			}
			_httpClient.Dispose();
			throw;
		}
	}

	internal IEnumerable<DataStoreReplicationJob> Jobs => _namespaces.SelectMany(context => context.Jobs).Distinct();
	internal IEnumerable<IReplicator> NamespaceViews => _namespaces.Select(context => context.View);
	internal void Resume()
	{
		foreach (DataStoreNamespaceReplicator context in _namespaces)
		{
			context.Resume();
		}
	}

	internal void PollCheckpoints()
	{
		foreach (DataStoreNamespaceReplicator context in _namespaces)
		{
			context.PollCheckpoint();
		}
	}

	public async Task<bool> TriggerNewReplicationsAsync()
	{
		Resume();
		PollCheckpoints();
		try
		{
			bool[] results = await Task.WhenAll(Jobs.Select(job => job.StartAsync()));
			return results.Any(result => result);
		}
		finally
		{
			await Task.WhenAll(_namespaces.Select(context => context.FlushCheckpointAsync()));
		}
	}

	// State on the configuration facade is unambiguous only for a single namespace.
	private DataStoreNamespaceReplicator SingleNamespace => _namespaces.Length == 1 ? _namespaces[0] :
		throw new InvalidOperationException("Select a namespace view before accessing a multi-namespace replicator's state.");
	public ReplicatorState State => SingleNamespace.State;
	public ReplicatorInfo Info => SingleNamespace.Info;
	public void SetReplicationOffset(long? state) => SingleNamespace.SetReplicationOffset(state);
	public Task DeleteStateAsync() => SingleNamespace.DeleteStateAsync();
	public Task StopReplicatingAsync() => Task.WhenAll(_namespaces.Select(context => context.StopReplicatingAsync()));

	public void Dispose()
	{
		Dispose(true);
		GC.SuppressFinalize(this);
	}

	protected virtual void Dispose(bool disposing)
	{
		if (disposing && !_disposed)
		{
			StopReplicatingAsync().GetAwaiter().GetResult();
			foreach (DataStoreNamespaceReplicator context in _namespaces)
			{
				context.Dispose();
			}
			_httpClient.Dispose();
			_disposed = true;
		}
	}
}

/// <summary>A physical table pass contributing to its namespaces' checkpoints within one configuration.</summary>
internal sealed class DataStoreReplicationJob(DataStoreNamespaceReplicator owner, TableType type)
{
	internal DataStoreNamespaceReplicator Owner { get; } = owner;
	// Membership and worker shares are fixed during construction, before any pass can start.
	internal List<DataStoreNamespaceReplicator> Namespaces { get; } = new() { owner };
	internal TableType Type { get; } = type;
	internal NamespaceId Namespace => Owner.Info.NamespaceToReplicate;
	internal KeyspaceId Keyspace => Owner.GetKeyspace(Type);
	internal int Workers { get; set; }
	// Task and cancellation admission/drain use the configuration's shared jobs lock.
	internal Task<bool> Task { get; set; } = System.Threading.Tasks.Task.FromResult(false);
	internal CancellationTokenSource? Cancellation { get; set; }
	internal Task<bool> StartAsync() => Owner.StartAsync(this);
}
