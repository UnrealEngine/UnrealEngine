// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.DataStore;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace Jupiter.Implementation
{
	public class ReplicationState
	{
		public List<IReplicator> Replicators { get; } = new List<IReplicator>();
	}

	// ReSharper disable once ClassNeverInstantiated.Global
	public class ReplicationService : PollingService<ReplicationState>
	{
		private readonly IOptionsMonitor<ReplicationSettings> _settings;
		private readonly ILeaderElection _leaderElection;
		private readonly ILogger _logger;
		// Serializes admission with leadership loss; no replication I/O is awaited under this lock.
		private readonly object _dispatchLock = new();
		private readonly Dictionary<ReplicationJobKey, Task<bool>> _currentReplications = new();

		protected override bool ShouldStartPolling()
		{
			return _settings.CurrentValue.Enabled;
		}

		public ReplicationService(IOptionsMonitor<ReplicationSettings> settings, IOptionsMonitor<ClusterSettings> clusterSettings, IServiceProvider provider, ILeaderElection leaderElection, ILogger<ReplicationService> logger) : base(serviceName: nameof(ReplicationService), TimeSpan.FromSeconds(settings.CurrentValue.ReplicationPollFrequencySeconds), new ReplicationState(), logger, startAtRandomTime: true)
		{
			_settings = settings;
			_leaderElection = leaderElection;
			_logger = logger;

			foreach (ReplicatorSettings replicator in settings.CurrentValue.Replicators)
			{
				try
				{
					State.Replicators.Add(CreateReplicator(replicator, clusterSettings.CurrentValue, provider));
				}
				catch (Exception e)
				{
					_logger.LogError(e, "Failed to create replicator {Name}", replicator.ReplicatorName);
				}
			}
			_leaderElection.OnLeaderChanged += OnLeaderChanged;
		}

		private void OnLeaderChanged(object? sender, OnLeaderChangedEventArgs e)
		{
			if (e.IsLeader)
			{
				return;
			}

			lock (_dispatchLock)
			{
				// Signal cancellation here; the owners drain asynchronously.
				foreach (DataStoreReplicator replicator in State.Replicators.OfType<DataStoreReplicator>())
				{
					_ = replicator.StopReplicatingAsync();
				}
			}
		}

		private static IReplicator CreateReplicator(ReplicatorSettings replicatorSettings, ClusterSettings clusterSettings, IServiceProvider provider)
		{
			switch (replicatorSettings.Version)
			{
				case ReplicatorVersion.Refs:
					return ActivatorUtilities.CreateInstance<RefsReplicator>(provider, replicatorSettings, clusterSettings);
				case ReplicatorVersion.Blobs:
					return ActivatorUtilities.CreateInstance<BlobsReplicator>(provider, replicatorSettings, clusterSettings);
				case ReplicatorVersion.DataStore:
					return ActivatorUtilities.CreateInstance<DataStoreReplicator>(provider, replicatorSettings, clusterSettings);
				default:
					throw new NotImplementedException($"Unknown replicator version: {replicatorSettings.Version}");
			}
		}

		public override Task<bool> OnPollAsync(ReplicationState state, CancellationToken cancellationToken)
		{
			lock (_dispatchLock)
			{
				if (!_settings.CurrentValue.Enabled || !_leaderElection.IsThisInstanceLeader() || cancellationToken.IsCancellationRequested || StoppingToken.IsCancellationRequested)
				{
					foreach (DataStoreReplicator replicator in state.Replicators.OfType<DataStoreReplicator>())
					{
						_ = replicator.StopReplicatingAsync();
					}
					return Task.FromResult(false);
				}

				foreach (IReplicator replicator in state.Replicators)
				{
					if (replicator is DataStoreReplicator datastore)
					{
						datastore.Resume();
						datastore.PollCheckpoints();
						foreach (DataStoreReplicationJob job in datastore.Jobs)
						{
							PollJob(new(job.Owner.Info.ReplicatorName, job.Owner.Info.NamespaceToReplicate, job.Type), job.StartAsync);
						}
					}
					else
					{
						PollJob(new(replicator.Info.ReplicatorName, replicator.Info.NamespaceToReplicate, null), replicator.TriggerNewReplicationsAsync);
					}
				}
				return Task.FromResult(state.Replicators.Count != 0);
			}
		}

		private void PollJob(ReplicationJobKey key, Func<Task<bool>> start)
		{
			if (_currentReplications.TryGetValue(key, out Task<bool>? pending))
			{
				if (!pending.IsCompleted)
				{
					return;
				}
				_currentReplications.Remove(key);
				if (pending.IsFaulted)
				{
					_logger.LogError(pending.Exception, "Replication job {Job} failed; retrying on a later poll", key);
					return;
				}
				if (pending.IsCanceled)
				{
					_logger.LogWarning("Replication job {Job} was canceled; retrying on a later poll", key);
					return;
				}
			}
			try
			{
				_currentReplications[key] = start();
			}
			catch (Exception exception)
			{
				_logger.LogError(exception, "Could not start replication job {Job}; retrying on a later poll", key);
			}
		}

		private readonly record struct ReplicationJobKey(string Name, NamespaceId Namespace, TableType? Type);

		protected override async Task OnStopping(ReplicationState state)
		{
			_leaderElection.OnLeaderChanged -= OnLeaderChanged;
			await Task.WhenAll(state.Replicators.Select(replicator => replicator.StopReplicatingAsync()).ToArray());
			// Each replicator owns its stop/drain contract; observe late outcomes without extending it.
			foreach (Task<bool> pending in _currentReplications.Values)
			{
				_ = ObserveStoppedReplicationAsync(pending);
			}
			_currentReplications.Clear();

			// we should have been stopped first so this should not be needed, but to make sure state is stored we dispose of it again
			foreach (IReplicator replicator in State.Replicators)
			{
				replicator.Dispose();
			}
		}

		private async Task ObserveStoppedReplicationAsync(Task<bool> pending)
		{
			try
			{
				await pending;
			}
			catch (Exception exception)
			{
				_logger.LogDebug(exception, "Observed replication outcome after stopping");
			}
		}

		public IEnumerable<IReplicator> GetReplicators(NamespaceId ns)
		{
			return State.Replicators
				.SelectMany(replicator => replicator is DataStoreReplicator datastore ? datastore.NamespaceViews : new[] { replicator })
				.Where(pair => ns == pair.Info.NamespaceToReplicate)
				.Select(pair => pair);
		}
	}
}
