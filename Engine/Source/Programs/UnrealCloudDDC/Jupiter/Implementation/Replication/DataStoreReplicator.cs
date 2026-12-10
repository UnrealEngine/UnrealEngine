// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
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
	private readonly DataStoreReplicationCapacity? _capacity;
	private readonly DataStoreReplicationCapacity? _inventories;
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
			if (replicatorSettings.DataStoreMaxParallelReplicationsPerJob is int ceiling)
			{
				(int Share, int Limit, string Namespace, string Table)[] limits = jobs.Select(job =>
					(job.Workers, Math.Max(job.Workers, Math.Min(budget, ceiling)), job.Namespace.ToString(), job.Type.ToString())).ToArray();
				_capacity = new(budget, meter, replicatorSettings.ReplicatorName, limits);
				_inventories = new(budget, meter, replicatorSettings.ReplicatorName, limits, reserveShares: true);
				for (int index = 0; index < jobs.Length; index++)
				{
					jobs[index].Capacity = _capacity.Jobs[index];
					jobs[index].Inventories = _inventories.Jobs[index];
				}
				logger.LogInformation("DataStore replicator {Name}: capacity lending enabled with per-job ceiling {Ceiling}, preserving larger fixed shares", replicatorSettings.ReplicatorName, ceiling);
			}
		}
		catch
		{
			foreach (DataStoreNamespaceReplicator context in contexts)
			{
				context.Dispose();
			}
			_httpClient.Dispose();
			_capacity?.Dispose();
			_inventories?.Dispose();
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
			_capacity?.Dispose();
			_inventories?.Dispose();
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
	internal DataStoreReplicationCapacity.Job? Capacity { get; set; }
	internal DataStoreReplicationCapacity.Job? Inventories { get; set; }
	internal int Lanes => Capacity?.Limit ?? Workers;
	// Task and cancellation admission/drain use the configuration's shared jobs lock.
	internal Task<bool> Task { get; set; } = System.Threading.Tasks.Task.FromResult(false);
	internal CancellationTokenSource? Cancellation { get; set; }
	internal Task<bool> StartAsync() => Owner.StartAsync(this);
}

/// <summary>Bounds processing or retained-inventory admission within one configured replicator.</summary>
internal sealed class DataStoreReplicationCapacity : IDisposable
{
	// Guards every queue, active count, admission cursor and disposal state. No other lock is acquired here.
	private readonly object _capacityLock = new();
	private readonly int _budget;
	private readonly bool _reserveShares;
	private readonly Job[] _jobs;
	private readonly Meter _meter;
	private readonly Histogram<double> _waitDuration;
	private long _active;
	private int _borrowed;
	private int _next;
	private bool _disposed;

	internal DataStoreReplicationCapacity(int budget, Meter meter, string replicator, IEnumerable<(int Share, int Limit, string Namespace, string Table)> jobs, bool reserveShares = false)
	{
		_budget = budget;
		// Retained inventories keep each job's share available and borrow from a separate budget of the same size.
		_reserveShares = reserveShares;
		_jobs = jobs.Select(job => new Job(this, job.Share, job.Limit, new TagList
		{
			{ "replicator", replicator }, { "namespace", job.Namespace }, { "datastore.table_type", job.Table },
		})).ToArray();
		_meter = new Meter(meter.Name, meter.Version, meter.Tags, meter.Scope);
		string prefix = reserveShares ? "datastore-replication.inventories" : "datastore-replication.capacity";
		_meter.CreateObservableGauge(prefix + ".active", () => Observe(Metric.Active), "{slot}", reserveShares
			? "Admitted partition inventories, from fetch through partition completion."
			: "Leased inventory or segment processing slots; excludes discovery.");
		_meter.CreateObservableGauge(prefix + ".waiting", () => Observe(Metric.Waiting), "{lane}", "Partition lanes awaiting admission.");
		_meter.CreateObservableGauge(prefix + ".borrowed", () => Observe(Metric.Borrowed), "{slot}", "Active slots above the physical job's fixed share.");
		_waitDuration = _meter.CreateHistogram<double>(prefix + ".wait.duration", "s", "Time to acquire capacity, including uncontended acquisitions.");
	}

	internal IReadOnlyList<Job> Jobs => _jobs;

	private async ValueTask<IDisposable> AcquireAsync(Job job, CancellationToken cancellationToken)
	{
		long started = Stopwatch.GetTimestamp();
		Waiter waiter = new(job, cancellationToken);
		lock (_capacityLock)
		{
			ObjectDisposedException.ThrowIf(_disposed, this);
			cancellationToken.ThrowIfCancellationRequested();
			// A lane must return its current lease before requesting another.
			if (job.Active + job.Waiters.Count >= job.Limit)
			{
				throw new InvalidOperationException("Replication capacity requested beyond the job's lane limit.");
			}
			waiter.Node = job.Waiters.AddLast(waiter);
			Dispatch();
		}
		await using CancellationTokenRegistration registration = cancellationToken.Register(() => Cancel(waiter));
		await waiter.Completion.Task;
		try
		{
			_waitDuration.Record(Stopwatch.GetElapsedTime(started).TotalSeconds, job.Tags);
		}
		catch (Exception)
		{
			// A telemetry listener must not prevent the caller from taking ownership of its lease.
		}
		return new Lease(job);
	}

	private void Cancel(Waiter waiter)
	{
		lock (_capacityLock)
		{
			if (waiter.Node != null)
			{
				waiter.Job.Waiters.Remove(waiter.Node);
				waiter.Node = null;
				waiter.Completion.SetCanceled(waiter.CancellationToken);
				Dispatch();
			}
		}
	}

	// All queue/counter changes use this lock only. Continuations and telemetry execute outside it.
	private void Dispatch()
	{
		while (_reserveShares || _active < _budget)
		{
			Job? job = TakeNextJob(belowShare: true);
			if (job == null && (!_reserveShares || _borrowed < _budget))
			{
				job = TakeNextJob(belowShare: false);
			}
			if (job == null)
			{
				return;
			}
			Waiter waiter = job.Waiters.First!.Value;
			job.Waiters.RemoveFirst();
			waiter.Node = null;
			// Cancellation may precede registration or its callback; prune it before granting capacity.
			if (waiter.CancellationToken.IsCancellationRequested)
			{
				waiter.Completion.SetCanceled(waiter.CancellationToken);
				continue;
			}
			job.Active++;
			_active++;
			if (job.Active > job.Share)
			{
				_borrowed++;
			}
			waiter.Completion.SetResult();
		}
	}

	private Job? TakeNextJob(bool belowShare)
	{
		for (int offset = 0; offset < _jobs.Length; offset++)
		{
			int index = (_next + offset) % _jobs.Length;
			Job job = _jobs[index];
			if (job.Waiters.Count > 0 && job.Active < (belowShare ? job.Share : job.Limit))
			{
				_next = (index + 1) % _jobs.Length;
				return job;
			}
		}
		return null;
	}

	private void Release(Job job)
	{
		lock (_capacityLock)
		{
			if (job.Active > job.Share)
			{
				_borrowed--;
			}
			job.Active--;
			_active--;
			Dispatch();
		}
	}

	private List<Measurement<int>> Observe(Metric metric)
	{
		lock (_capacityLock)
		{
			return _disposed ? new() : _jobs.Select(job => new Measurement<int>(metric switch
			{
				Metric.Active => job.Active,
				Metric.Waiting => job.Waiters.Count,
				Metric.Borrowed => Math.Max(0, job.Active - job.Share),
				_ => throw new ArgumentOutOfRangeException(nameof(metric)),
			}, job.Tags)).ToList();
		}
	}

	public void Dispose()
	{
		lock (_capacityLock)
		{
			if (_disposed)
			{
				return;
			}
			_disposed = true;
			foreach (Job job in _jobs)
			{
				foreach (Waiter waiter in job.Waiters)
				{
					waiter.Node = null;
					waiter.Completion.SetException(new ObjectDisposedException(nameof(DataStoreReplicationCapacity)));
				}
				job.Waiters.Clear();
			}
		}
		_meter.Dispose();
	}

	internal sealed class Job(DataStoreReplicationCapacity owner, int share, int limit, TagList tags)
	{
		internal int Share { get; } = share;
		internal int Limit { get; } = limit;
		internal TagList Tags { get; } = tags;
		// Mutable scheduling state is accessed only under the owner's capacity lock.
		internal int Active { get; set; }
		internal LinkedList<Waiter> Waiters { get; } = new();
		internal ValueTask<IDisposable> AcquireAsync(CancellationToken cancellationToken) => owner.AcquireAsync(this, cancellationToken);
		internal void Release() => owner.Release(this);
	}

	internal sealed class Waiter(Job job, CancellationToken cancellationToken)
	{
		internal Job Job { get; } = job;
		internal CancellationToken CancellationToken { get; } = cancellationToken;
		internal TaskCompletionSource Completion { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
		internal LinkedListNode<Waiter>? Node { get; set; }
	}

	private sealed class Lease(Job job) : IDisposable
	{
		private Job? _job = job;
		public void Dispose() => Interlocked.Exchange(ref _job, null)?.Release();
	}

	private enum Metric { Active, Waiting, Borrowed }
}
