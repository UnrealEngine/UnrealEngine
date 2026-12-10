// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Controllers;
using Jupiter.DataStore;
using Microsoft.Extensions.Logging;

namespace Jupiter.Implementation
{
	/// <summary>Namespace-scoped status and administration. Its configuration owner alone disposes shared resources.</summary>
	internal sealed class DataStoreNamespaceReplicator : IDisposable
	{
		// Shared by the configuration's namespaces; guards job admission/tasks, cancellation lifetime,
		// checkpoint generations and pending summaries, including completion of shared CID jobs.
		// Never acquire _checkpointGate while holding this lock; the writer takes them in the opposite order.
		private readonly object _jobsLock;
		private readonly DataStoreReplicationJob[] _jobs;
		private readonly Dictionary<TableType, long> _completedTables = new();
		private readonly string _name;
		private readonly ILogger _logger;
		private readonly ReplicatorStateStore _stateStore;
		private readonly ReplicationStateKey _stateKey;
		private readonly IServiceCredentials _serviceCredentials;
		private readonly HttpClient _httpClient;
		private readonly NamespaceId _namespace;
		private readonly DataStoreState _replicationState = new();
		private readonly DataStoreMergeImporter _mergeImporter;
		private readonly IDataStoreObjectStore _objectStore;
		private readonly DataStoreReplicationMode _mode;
		private readonly TimeSpan _maxSegmentAge;
		private readonly TimeProvider _clock;
		private readonly string _source;
		private readonly KeyspaceId? _cidKeyspace;
		private readonly NamespaceNotFoundException? _policyError;
		private bool _accepting = true;
		private CancellationTokenSource? _checkpointCancellation;
		private Task? _stopTask;
		// Active administrative operations are admitted under _jobsLock and drained before disposing their gate.
		private readonly HashSet<Task> _resets = new();
		private bool _disposed;
		private long _generation;
		// Serializes persisted state and administrative resets without holding up table admission.
		private readonly SemaphoreSlim _checkpointGate = new(1);
		private Task _checkpointTask = Task.CompletedTask;
		private CheckpointSummary? _pendingCheckpoint;
		private bool _checkpointLoaded;
		private readonly Counter<long> _replicationCompleted;
		private readonly Counter<long> _mergeRecords;
		private readonly Counter<long> _replicationAttempts;
		private readonly Histogram<double> _passDuration;
		private readonly DataStoreReplicationProgress _progress;
		private static readonly JsonSerializerOptions DefaultSerializerSettings = ConfigureJsonOptions();

		internal DataStoreNamespaceReplicator(ReplicatorSettings settings, NamespaceId ns, TableType[] types, object jobsLock, HttpClient httpClient, ReplicatorStateStore stateStore, IServiceCredentials serviceCredentials, ILogger logger, Meter meter, DataStoreMergeImporter mergeImporter, INamespacePolicyResolver namespacePolicyResolver, IDataStoreObjectStore objectStore, TimeProvider clock)
		{
			_jobsLock = jobsLock;
			_clock = clock;
			_mode = settings.DataStoreReplicationMode;
			_maxSegmentAge = settings.MaxSegmentAge;
			_objectStore = objectStore;
			_name = settings.ReplicatorName;
			_namespace = ns;
			_stateStore = stateStore;
			_serviceCredentials = serviceCredentials;
			_logger = logger;
			_mergeImporter = mergeImporter;
			try
			{
				_cidKeyspace = KeyspaceId.FromStoragePool(namespacePolicyResolver.GetPoliciesForNs(ns).StoragePool);
			}
			catch (NamespaceNotFoundException exception)
			{
				_policyError = exception;
			}
			_httpClient = httpClient;
			_source = settings.SourceSite ?? httpClient.BaseAddress!.AbsoluteUri;
			_stateKey = new(ns, _name, ReplicatorVersion.DataStore, _source);
			Info = new ReplicatorInfo(_name, ns, _replicationState);
			View = new NamespaceView(this);
			_jobs = types.Select(type => new DataStoreReplicationJob(this, type)).ToArray();
			_replicationCompleted = meter.CreateCounter<long>("datastore-replication.completed", description: "Newly completed DataStore segment imports or seed copies.");
			_mergeRecords = meter.CreateCounter<long>("datastore-replication.merge.records", "{record}",
				"Acknowledged record merges by outcome; changed denotes an older remote API without insertion details. Retries count again; receipt skips and Seed copies are excluded.");
			_replicationAttempts = meter.CreateCounter<long>("datastore-replication.attempts");
			_passDuration = meter.CreateHistogram<double>("datastore-replication.pass.duration", "s", "Duration of each physical table pass by outcome.");
			_progress = new(meter, _name, ns.ToString(), types, clock);
		}

		internal IReadOnlyList<DataStoreReplicationJob> Jobs => _jobs;
		internal KeyspaceId? CidKeyspace => _cidKeyspace;

		internal IReplicator View { get; }
		public ReplicatorState State => _replicationState;
		public ReplicatorInfo Info { get; }

		// Construction only. The first namespace owns physical work; every member retains its own checkpoint.
		internal void ShareCidJob(DataStoreReplicationJob shared)
		{
			_jobs[Array.FindIndex(_jobs, job => job.Type == TableType.Cid)] = shared;
			shared.Namespaces.Add(this);
			_progress.RemoveTable(TableType.Cid);
		}

		internal KeyspaceId GetKeyspace(TableType type)
		{
			if (type == TableType.Ref)
			{
				return KeyspaceId.FromNamespace(_namespace);
			}
			return _cidKeyspace ?? throw new InvalidOperationException($"Missing storage pool policy for {_namespace}.", _policyError);
		}

		private static JsonSerializerOptions ConfigureJsonOptions()
		{
			JsonSerializerOptions options = new();
			BaseStartup.ConfigureJsonOptions(options);
			return options;
		}

		internal Task<bool> StartAsync(DataStoreReplicationJob job)
		{
			lock (_jobsLock)
			{
				if (_disposed || !_accepting || !job.Task.IsCompleted)
				{
					return Task.FromResult(false);
				}
				NamespacePass[] namespaces = job.Namespaces.Where(context => !context._disposed && context._accepting)
					.Select(context => new NamespacePass(context, context._generation)).ToArray();
				CancellationTokenSource cancellation = new();
				job.Cancellation = cancellation;
				foreach (NamespacePass ns in namespaces)
				{
					ns.Context.Info.CountOfRunningReplications++;
				}
				_progress.BeginSweep(job.Type);
				job.Task = Task.Run(() => RunPassAsync(job, namespaces, cancellation));
				PollCheckpoint();
				return job.Task;
			}
		}

		internal void Resume()
		{
			lock (_jobsLock)
			{
				_accepting = true;
				_stopTask = null;
			}
		}

		public async Task<bool> TriggerNewReplicationsAsync()
		{
			Resume();
			bool[] results = await Task.WhenAll(Jobs.Select(job => job.StartAsync()));
			await FlushCheckpointAsync();
			return results.Any(result => result);
		}

		internal async Task FlushCheckpointAsync()
		{
			Task checkpoint;
			lock (_jobsLock)
			{
				checkpoint = _checkpointTask;
			}
			await checkpoint;
			lock (_jobsLock)
			{
				PollCheckpoint();
				checkpoint = _checkpointTask;
			}
			await checkpoint;
		}

		private async Task<bool> RunPassAsync(DataStoreReplicationJob job, NamespacePass[] namespaces, CancellationTokenSource cancellation)
		{
			using CancellationTokenSource pass = cancellation;
			long started = _clock.GetTimestamp();
			string outcome = "failed";
			bool completedTraversal = false;
			try
			{
				pass.Token.ThrowIfCancellationRequested();
				_logger.LogInformation("{Name}/{Namespace}/{TableType} starting {Mode} replication with up to {Workers} workers", _name, _namespace, job.Type, _mode, job.Lanes);
				(int completed, long newest, int failures) = await ReplicateTableTypeAsync(job, namespaces, pass.Token);
				pass.Token.ThrowIfCancellationRequested();
				completedTraversal = true;
				outcome = failures == 0 ? "completed" : "completed_with_failures";
				lock (_jobsLock)
				{
					foreach (NamespacePass ns in namespaces.Where(ns => ns.Validated && ns.Generation == ns.Context._generation))
					{
						DataStoreNamespaceReplicator context = ns.Context;
						context._completedTables.TryGetValue(job.Type, out long previous);
						context._completedTables[job.Type] = Math.Max(previous, newest);
						if (context.Jobs.All(item => context._completedTables.ContainsKey(item.Type)))
						{
							long maximum = Math.Max(context._pendingCheckpoint?.Newest ?? 0, context._completedTables.Values.Max());
							context._pendingCheckpoint = new(ns.Generation, maximum, _clock.GetUtcNow().UtcDateTime);
							context._completedTables.Clear();
							context.PollCheckpoint();
						}
					}
				}
				_logger.LogInformation("{Name}/{Namespace}/{TableType} completed replication: {Completed} segments, {Failures} failures", _name, _namespace, job.Type, completed, failures);
				return completed != 0;
			}
			catch (OperationCanceledException) when (pass.IsCancellationRequested)
			{
				outcome = "canceled";
				throw;
			}
			catch (Exception exception)
			{
				_logger.LogError(exception, "{Name}/{Namespace}/{TableType} replication pass failed", _name, _namespace, job.Type);
				throw;
			}
			finally
			{
				_progress.EndSweep(job.Type, completedTraversal);
				lock (_jobsLock)
				{
					job.Cancellation = null;
					foreach (NamespacePass ns in namespaces)
					{
						ns.Context.Info.CountOfRunningReplications--;
					}
				}
				try
				{
					_passDuration.Record(_clock.GetElapsedTime(started).TotalSeconds, new TagList
					{
						{ "replicator", _name }, { "namespace", _namespace.ToString() }, { "datastore.table_type", job.Type.ToString() }, { "outcome", outcome },
					});
				}
				catch (Exception exception)
				{
					_logger.LogWarning(exception, "Failed to record replication pass telemetry for {Name}", _name);
				}
			}
		}

		// A single coalesced publication per namespace; checkpoint I/O never holds the scheduling lock.
		internal void PollCheckpoint()
		{
			lock (_jobsLock)
			{
				if (!_disposed && _accepting && _checkpointTask.IsCompleted && (!_checkpointLoaded || _pendingCheckpoint != null))
				{
					CancellationTokenSource cancellation = new();
					_checkpointCancellation = cancellation;
					_checkpointTask = Task.Run(() => PublishCheckpointAsync(cancellation));
				}
			}
		}

		private async Task PublishCheckpointAsync(CancellationTokenSource cancellation)
		{
			CancellationToken cancellationToken = cancellation.Token;
			try
			{
				await _checkpointGate.WaitAsync(cancellationToken);
				try
				{
					bool loaded;
					lock (_jobsLock)
					{
						loaded = _checkpointLoaded;
					}
					if (!loaded)
					{
						_replicationState.LastBucket = (await _stateStore.ReadAsync(_stateKey, cancellationToken))?.LastBucket;
						lock (_jobsLock)
						{
							_checkpointLoaded = true;
						}
					}
					CheckpointSummary? summary;
					lock (_jobsLock)
					{
						summary = _pendingCheckpoint;
					}
					if (summary == null)
					{
						return;
					}
					ReplicatorState previous = new() { LastBucket = _replicationState.LastBucket };
					string lastBucket = Math.Max(ParseHighWaterMark(previous.LastBucket), summary.Newest).ToString(System.Globalization.CultureInfo.InvariantCulture);
					bool written = await _stateStore.WriteAsync(_stateKey, lastBucket, previous, cancellationToken);
					_replicationState.LastBucket = written ? lastBucket : (await _stateStore.ReadAsync(_stateKey, cancellationToken))?.LastBucket;
					lock (_jobsLock)
					{
						if (!written)
						{
							InvalidateRound();
							_logger.LogWarning("Checkpoint for {Name}/{Namespace} changed concurrently; discarding stale summaries", _name, _namespace);
						}
						else if (summary.Generation == _generation)
						{
							Info.LastRun = summary.CompletedAt;
							if (ReferenceEquals(summary, _pendingCheckpoint))
							{
								_pendingCheckpoint = null;
							}
						}
					}
				}
				finally
				{
					_checkpointGate.Release();
				}
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
			}
			catch (Exception exception)
			{
				_logger.LogError(exception, "Failed to publish {Name}/{Namespace} checkpoint; a later poll will retry", _name, _namespace);
			}
			finally
			{
				lock (_jobsLock)
				{
					_checkpointCancellation?.Dispose();
					_checkpointCancellation = null;
				}
			}
		}

		private void InvalidateRound()
		{
			_generation++;
			_pendingCheckpoint = null;
			_completedTables.Clear();
		}

		private async Task ResetAsync(string? lastBucket)
		{
			TaskCompletionSource finished = new(TaskCreationOptions.RunContinuationsAsynchronously);
			lock (_jobsLock)
			{
				ObjectDisposedException.ThrowIf(_disposed, this);
				_resets.Add(finished.Task);
			}
			try
			{
				await _checkpointGate.WaitAsync();
				try
				{
					await _stateStore.WriteAsync(_stateKey, lastBucket);
					_replicationState.LastBucket = lastBucket;
					lock (_jobsLock)
					{
						InvalidateRound();
						_checkpointLoaded = true;
					}
				}
				finally
				{
					_checkpointGate.Release();
				}
			}
			finally
			{
				lock (_jobsLock)
				{
					_resets.Remove(finished.Task);
				}
				finished.SetResult();
			}
		}

		public void SetReplicationOffset(long? state) => ResetAsync(state?.ToString(System.Globalization.CultureInfo.InvariantCulture)).GetAwaiter().GetResult();
		public Task DeleteStateAsync() => ResetAsync(null);

		public Task StopReplicatingAsync()
		{
			lock (_jobsLock)
			{
				if (_stopTask == null)
				{
					_accepting = false;
					InvalidateRound();
					List<Task> pending = Jobs.Select(job => (Task)job.Task).Append(_checkpointTask).ToList();
					foreach (DataStoreReplicationJob job in Jobs.Where(job => job.Owner == this))
					{
						if (job.Cancellation != null)
						{
							pending.Add(job.Cancellation.CancelAsync());
						}
					}
					if (_checkpointCancellation != null)
					{
						pending.Add(_checkpointCancellation.CancelAsync());
					}
					_progress.Stop();
					_stopTask = DrainAsync(pending);
				}
				return _stopTask;
			}
		}

		private async Task DrainAsync(List<Task> pending)
		{
			try
			{
				await Task.WhenAll(pending);
			}
			catch (Exception exception)
			{
				_logger.LogDebug(exception, "Observed stopped replication work for {Name}/{Namespace}", _name, _namespace);
			}
		}

		public void Dispose()
		{
			Task[] resets;
			lock (_jobsLock)
			{
				if (_disposed)
				{
					return;
				}
				_disposed = true;
				resets = _resets.ToArray();
			}
			StopReplicatingAsync().GetAwaiter().GetResult();
			Task.WhenAll(resets).GetAwaiter().GetResult();
			_progress.Dispose();
			_checkpointCancellation?.Dispose();
			_checkpointGate.Dispose();
		}

		private void RecordCompletion(long value, KeyValuePair<string, object?> replicator, KeyValuePair<string, object?> ns)
		{
			try
			{
				_replicationCompleted.Add(value, replicator, ns);
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Failed to record completed replication telemetry for {Name}", _name);
			}
		}

		private sealed class NamespaceView(DataStoreNamespaceReplicator owner) : IReplicator
		{
			public ReplicatorState State => owner.State;
			public ReplicatorInfo Info => owner.Info;
			public Task<bool> TriggerNewReplicationsAsync() => owner.TriggerNewReplicationsAsync();
			public void SetReplicationOffset(long? state) => owner.SetReplicationOffset(state);
			public Task DeleteStateAsync() => owner.DeleteStateAsync();
			public Task StopReplicatingAsync() => owner.StopReplicatingAsync();
			public void Dispose() { } // Only the configuration owner disposes the context.
		}

		private sealed record CheckpointSummary(long Generation, long Newest, DateTime CompletedAt);
		private sealed record NamespacePass(DataStoreNamespaceReplicator Context, long Generation)
		{
			public bool Validated { get; set; }
		}

		private async Task<HashSet<DataStoreReplicationPartition>> DiscoverPartitionsAsync(DataStoreReplicationJob job, NamespacePass[] namespaces, CancellationToken replicationToken)
		{
			TableType type = job.Type;
			KeyspaceId expected = job.Keyspace;
			HashSet<DataStoreReplicationPartition> partitions = new();
			foreach (NamespacePass ns in namespaces)
			{
				try
				{
					// Validate every namespace against the source, then inventory/copy each physical partition once.
					DataStoreReplicationPartitions discovery = await ns.Context.DiscoverRemotePartitionsAsync(type, replicationToken);
					if (discovery.Partitions == null)
					{
						throw new InvalidDataException("DataStore discovery did not return partitions.");
					}
					foreach (DataStoreReplicationPartition partition in discovery.Partitions)
					{
						if (partition == null || partition.Keyspace != expected || !DataStoreReplicationPartition.IsValidPathComponent(partition.Keyspace.ToString()) || !DataStoreReplicationPartition.IsValidPathComponent(partition.Prefix))
						{
							throw new InvalidDataException($"DataStore discovery returned an invalid partition or incompatible {type} keyspace; expected {expected}.");
						}
					}
					partitions.UnionWith(discovery.Partitions);
					ns.Validated = true;
				}
				catch (Exception exception) when (namespaces.Length > 1 && exception is not OperationCanceledException)
				{
					_logger.LogError(exception, "{Name}/{Namespace}/{TableType} discovery failed; excluding it from this shared pass's checkpoint completion", _name, ns.Context._namespace, type);
				}
			}
			if (!namespaces.Any(ns => ns.Validated))
			{
				throw new InvalidDataException($"No namespace could discover the {type} keyspace {expected}.");
			}

			return partitions;
		}

		private async Task<(int Completed, long Newest, int Failures)> ReplicateTableTypeAsync(DataStoreReplicationJob job, NamespacePass[] namespaces, CancellationToken replicationToken)
		{
			TableType type = job.Type;
			LogReplicationHeartbeat(type);
			DateTimeOffset discoveryStarted = _clock.GetUtcNow();
			HashSet<DataStoreReplicationPartition> partitions = await DiscoverPartitionsAsync(job, namespaces, replicationToken);

			_progress.Discover(type, partitions, discoveryStarted);
			int completed = 0;
			int failures = namespaces.Count(ns => !ns.Validated);
			long newest = 0;
			await Parallel.ForEachAsync(partitions,
				new ParallelOptions { MaxDegreeOfParallelism = job.Lanes, CancellationToken = replicationToken },
				async (partition, cancellationToken) =>
				{
					try
					{
						using IDisposable? inventoryCapacity = job.Inventories == null ? null : await job.Inventories.AcquireAsync(cancellationToken);
						DateTimeOffset inventoryStarted;
						DataStoreSegmentReplicationLogEvents inventory;
						HashSet<(string Path, long Size)> existingSegments = new();
						using (IDisposable? capacity = job.Capacity == null ? null : await job.Capacity.AcquireAsync(cancellationToken))
						{
							inventoryStarted = _clock.GetUtcNow();
							inventory = await GetRemoteReplicationLogEventsAsync(type, partition, cancellationToken);
							if (inventory.Events == null || inventory.Events.Any(segment => segment == null || segment.Type != type || segment.Keyspace != partition.Keyspace || segment.Prefix != partition.Prefix))
							{
								throw new InvalidDataException("DataStore inventory contains a segment outside the requested partition.");
							}
							if (_mode == DataStoreReplicationMode.Seed)
							{
								await foreach (DataStoreFile file in _objectStore.EnumerateFilesAsync(partition.Keyspace, $"Objects/{type}/{partition.Keyspace}/{partition.Prefix}/", cancellationToken))
								{
									existingSegments.Add((file.Path, file.Size));
								}
							}
						}
						_progress.BeginInventory(type, partition, inventory.Events, inventoryStarted);
						TagList mergeTags = new()
						{
							{ "replicator", _name }, { "namespace", _namespace.ToString() },
							{ "datastore.table_type", type.ToString() }, { "keyspace", partition.Keyspace.ToString() },
						};
						void RecordMerge(DataStoreMergeOutcome outcome)
						{
							TagList tags = mergeTags;
							tags.Add("outcome", outcome switch
							{
								DataStoreMergeOutcome.Inserted => "inserted",
								DataStoreMergeOutcome.Updated => "updated",
								DataStoreMergeOutcome.NoOp => "noop",
								DataStoreMergeOutcome.Changed => "changed",
								_ => throw new ArgumentOutOfRangeException(nameof(outcome), outcome, "Unknown merge outcome."),
							});
							try
							{
								_mergeRecords.Add(1, in tags);
							}
							catch (Exception exception)
							{
								_logger.LogWarning(exception, "Failed to record datastore-replication.merge.records telemetry for {Name}", _name);
							}
						}
						foreach (DataStoreSegmentReplicationLogEvent segment in inventory.Events.OrderBy(segment => segment.SegmentId))
						{
							// Yield only after the preceding segment operation has finished and deleted its temporary file.
							using IDisposable? capacity = job.Capacity == null ? null : await job.Capacity.AcquireAsync(cancellationToken);
							cancellationToken.ThrowIfCancellationRequested();
							LogReplicationHeartbeat(type);
							long observed = segment.SegmentId.AsTimeOffset().ToUnixTimeSeconds();
							long previous;
							do
							{
								previous = Interlocked.Read(ref newest);
							} while (observed > previous && Interlocked.CompareExchange(ref newest, observed, previous) != previous);
							// Check each segment when it is reached: a long sweep can outlive the remaining age window.
							if (_clock.GetUtcNow() - segment.SegmentId.AsTimeOffset() > _maxSegmentAge)
							{
								// This segment is outside the replication window, including any failure from an earlier sweep.
								_progress.FinishSegment(segment, complete: true);
								continue;
							}
							bool complete = false;
							bool downloadStarted = false;
							Task<bool> DownloadAsync(FileInfo file, CancellationToken downloadToken)
							{
								downloadStarted = true;
								_progress.Pending(segment);
								return DownloadSegmentToFileAsync(segment, file, downloadToken);
							}
							try
							{
								bool replicated = _mode == DataStoreReplicationMode.Seed
									? await SeedSegmentAsync(segment, existingSegments, DownloadAsync, cancellationToken)
									: await _mergeImporter.ImportAsync(_source, segment, DownloadAsync, RecordMerge, cancellationToken);
								// A false result without a download is an already-completed segment, not a missing download.
								complete = replicated || !downloadStarted;
								if (!complete)
								{
									Interlocked.Increment(ref failures);
									// Later legacy records must not win before this segment can be retried.
									return;
								}
								if (replicated)
								{
									Interlocked.Increment(ref completed);
									RecordCompletion(1, new KeyValuePair<string, object?>("replicator", _name), new KeyValuePair<string, object?>("namespace", _namespace));
								}
							}
							catch (Exception exception) when (exception is not OperationCanceledException)
							{
								Interlocked.Increment(ref failures);
								_logger.LogError(exception, "{Name} failed to replicate segment {Segment} for {Keyspace}/{Prefix}; stopping this prefix until the next discovery retries it", _name, segment.SegmentId, segment.Keyspace, segment.Prefix);
								return;
							}
							finally
							{
								_progress.FinishSegment(segment, complete);
							}
						}
						_progress.FinishInventory(type, partition);
					}
					catch (Exception exception) when (exception is not OperationCanceledException)
					{
						Interlocked.Increment(ref failures);
						_logger.LogError(exception, "{Name} failed to enumerate partition {Keyspace}/{Prefix}; the next discovery will retry it", _name, partition.Keyspace, partition.Prefix);
					}
				});
			return (completed, newest, failures);
		}

		private async Task<bool> SeedSegmentAsync(DataStoreSegmentReplicationLogEvent segment, HashSet<(string Path, long Size)> existingSegments, Func<FileInfo, CancellationToken, Task<bool>> download, CancellationToken cancellationToken)
		{
			string fileName = $"{segment.SegmentId}.bulk";
			if (existingSegments.Contains((fileName, segment.Size)))
			{
				return false;
			}

			FileInfo temporary = new(Path.Combine(Path.GetTempPath(), $"datastore-seed-{Guid.NewGuid():N}.bulk"));
			try
			{
				if (!await download(temporary, cancellationToken))
				{
					return false;
				}
				cancellationToken.ThrowIfCancellationRequested();
				await _objectStore.PutFileAsync(segment.Keyspace, temporary, $"Objects/{segment.Type}/{segment.Keyspace}/{segment.Prefix}/{fileName}", cancellationToken);
				existingSegments.Add((fileName, segment.Size));
				// Seed only durable segments. Receipts would suppress the later merge, and notifications would hydrate workers.
				return true;
			}
			finally
			{
				File.Delete(temporary.FullName);
			}
		}

		private async Task<bool> DownloadSegmentToFileAsync(DataStoreSegmentReplicationLogEvent segment, FileInfo destination, CancellationToken cancellationToken)
		{
			if (segment.Size < CbObjectStreamHeader.HeaderSize)
			{
				throw new InvalidDataException("DataStore segment inventory contains an invalid size.");
			}
			Uri uri = new Uri($"/api/v1/replication-log/datastore/{segment.Type}/{segment.Keyspace}/{segment.Prefix}/{segment.SegmentId}", UriKind.Relative);
			// ResponseHeadersRead ends HttpClient's timeout at the headers; cover the body and all retries too.
			using CancellationTokenSource timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			timeout.CancelAfter(_httpClient.Timeout);

			const int RetryAttempts = 3;
			Exception? lastException = null;
			for (int i = 0; i < RetryAttempts; i++)
			{
				// false positive, last exception needs to be reset here to not throw on a successful retry
#pragma warning disable IDE0059
				lastException = null;
#pragma warning restore IDE0059
				try
				{
					using HttpRequestMessage request = await BuildHttpRequestAsync(HttpMethod.Get, uri);
					using HttpResponseMessage response = await _httpClient.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, timeout.Token);

					if (response.StatusCode == HttpStatusCode.NotFound)
					{
						_logger.LogWarning("{Name} failed to replicate data store segment {Segment} in {Type} {Keyspace} {Prefix} as it was not found in the remote region.", _name, segment.SegmentId, segment.Type, segment.Keyspace, segment.Prefix);
						return false;
					}

					response.EnsureSuccessStatusCode();

					await using Stream s = await response.Content.ReadAsStreamAsync(timeout.Token);
					await using FileStream fs = new FileStream(destination.FullName, FileMode.Create, FileAccess.Write, FileShare.None, 4096, FileOptions.Asynchronous);
					byte[] buffer = new byte[65536];
					long remaining = segment.Size;
					while (remaining > 0)
					{
						int read = await s.ReadAsync(buffer.AsMemory(0, (int)Math.Min(buffer.Length, remaining)), timeout.Token);
						if (read == 0)
						{
							throw new EndOfStreamException("Incomplete DataStore segment download.");
						}
						await fs.WriteAsync(buffer.AsMemory(0, read), timeout.Token);
						remaining -= read;
					}
					if (await s.ReadAsync(buffer.AsMemory(0, 1), timeout.Token) != 0)
					{
						throw new InvalidDataException("DataStore segment exceeds its advertised size.");
					}
					return true;
				}
				catch (HttpRequestException e)
				{
					// rethrow unknown exceptions, retry io exceptions
					if (e.InnerException is not IOException && e.StatusCode != HttpStatusCode.TooManyRequests)
					{
						throw;
					}

					lastException = e;
				}
				catch (OperationCanceledException exception) when (!cancellationToken.IsCancellationRequested && (timeout.IsCancellationRequested || exception.InnerException is TimeoutException))
				{
					throw new TimeoutException($"Timed out downloading DataStore segment from {uri}.", exception);
				}
			}

			if (lastException != null)
			{
				throw lastException;
			}

			return false;
		}

		private async Task<DataStoreReplicationPartitions> DiscoverRemotePartitionsAsync(TableType type, CancellationToken cancellationToken)
		{
			Uri uri = new($"/api/v1/replication-log/datastore/{type}/prefixes?namespace={Uri.EscapeDataString(_namespace.ToString())}", UriKind.Relative);
			// ResponseHeadersRead ends HttpClient's timeout at the headers; retain it through JSON parsing and retries.
			using CancellationTokenSource timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			timeout.CancelAfter(_httpClient.Timeout);
			const int RetryAttempts = 3;
			for (int attempt = 0; ; attempt++)
			{
				try
				{
					using HttpRequestMessage request = await BuildHttpRequestAsync(HttpMethod.Get, uri);
					using HttpResponseMessage response = await _httpClient.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, timeout.Token);
					response.EnsureSuccessStatusCode();
					await using Stream body = await response.Content.ReadAsStreamAsync(timeout.Token);
					return await JsonSerializer.DeserializeAsync<DataStoreReplicationPartitions>(body, DefaultSerializerSettings, timeout.Token)
						?? throw new InvalidDataException($"Failed to deserialize DataStore partition discovery from {uri}.");
				}
				catch (HttpRequestException exception) when (attempt + 1 < RetryAttempts && (exception.StatusCode == HttpStatusCode.TooManyRequests || exception.InnerException is IOException))
				{
					// Bounded transport retries retain the same total request deadline.
				}
				catch (OperationCanceledException exception) when (!cancellationToken.IsCancellationRequested)
				{
					throw new TimeoutException($"Timed out reading DataStore partition discovery from {uri}.", exception);
				}
			}
		}

		private async Task<DataStoreSegmentReplicationLogEvents> GetRemoteReplicationLogEventsAsync(TableType type, DataStoreReplicationPartition partition, CancellationToken cancellationToken)
		{
			Uri uri = new($"/api/v1/replication-log/datastore/{type}/{partition.Keyspace}/{partition.Prefix}/segments", UriKind.Relative);
			// ResponseHeadersRead ends HttpClient's timeout at the headers; retain it through JSON parsing and retries.
			using CancellationTokenSource timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			timeout.CancelAfter(_httpClient.Timeout);
			const int RetryAttempts = 3;
			for (int attempt = 0; ; attempt++)
			{
				try
				{
					using HttpRequestMessage request = await BuildHttpRequestAsync(HttpMethod.Get, uri);
					using HttpResponseMessage response = await _httpClient.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, timeout.Token);
					response.EnsureSuccessStatusCode();
					await using Stream body = await response.Content.ReadAsStreamAsync(timeout.Token);
					return await JsonSerializer.DeserializeAsync<DataStoreSegmentReplicationLogEvents>(body, DefaultSerializerSettings, timeout.Token)
						?? throw new InvalidDataException($"Failed to deserialize DataStore replication log events from {uri}.");
				}
				catch (HttpRequestException exception) when (attempt + 1 < RetryAttempts && (exception.StatusCode == HttpStatusCode.TooManyRequests || exception.InnerException is IOException))
				{
					// Bounded transport retries retain the same total request deadline.
				}
				catch (OperationCanceledException exception) when (!cancellationToken.IsCancellationRequested)
				{
					throw new TimeoutException($"Timed out reading DataStore replication log events from {uri}.", exception);
				}
			}
		}

		private async Task<HttpRequestMessage> BuildHttpRequestAsync(HttpMethod httpMethod, Uri uri)
		{
			string? token = await _serviceCredentials.GetTokenAsync();
			HttpRequestMessage request = new HttpRequestMessage(httpMethod, uri);
			if (!string.IsNullOrEmpty(token))
			{
				request.Headers.Add("Authorization", $"{_serviceCredentials.GetAuthenticationScheme()} {token}");
			}

			return request;
		}

		private void LogReplicationHeartbeat(TableType type)
		{
			try
			{
				_replicationAttempts.Add(1, new KeyValuePair<string, object?>("replicator", _name), new KeyValuePair<string, object?>("namespace", _namespace), new KeyValuePair<string, object?>("datastore.table_type", type.ToString()));
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Failed to record replication heartbeat for {Name}/{Namespace}/{TableType}", _name, _namespace, type);
			}
		}

		private static long ParseHighWaterMark(string? lastBucket)
		{
			if (long.TryParse(lastBucket, System.Globalization.CultureInfo.InvariantCulture, out long value))
			{
				return value;
			}

			return 0;
		}
	}

	public class DataStoreState : ReplicatorState
	{
		public DataStoreState()
		{
			ReplicatingGeneration = null;
			ReplicatorOffset = 0;

			LastEvent = null;
			LastBucket = null;
		}
	}

	/// <summary>Observes existing replication sweeps without retaining inventories or issuing storage requests.</summary>
	internal sealed class DataStoreReplicationProgress : IDisposable
	{
		private readonly object _lock = new();
		private readonly Meter _meter;
		private readonly TimeProvider _clock;
		private readonly Dictionary<TableType, TableProgress> _tables;
		private bool _active;

		public DataStoreReplicationProgress(Meter meter, string replicator, string ns, IEnumerable<TableType> types, TimeProvider? clock = null)
		{
			_clock = clock ?? TimeProvider.System;
			_tables = types.Distinct().ToDictionary(type => type, type => new TableProgress(new[]
			{
				new KeyValuePair<string, object?>("replicator", replicator),
				new KeyValuePair<string, object?>("namespace", ns),
				new KeyValuePair<string, object?>("datastore.table_type", type.ToString()),
			}));
			// Observable callbacks must stop retaining the replicator when its lifetime ends.
			_meter = new Meter(meter.Name, meter.Version, meter.Tags, meter.Scope);
			_meter.CreateObservableGauge("datastore-replication.oldest-outstanding-age", () => Observe(Metric.OutstandingAge), "s",
				"Age of the oldest known unresolved segment; zero is emitted only after full inventory coverage.");
			_meter.CreateObservableGauge("datastore-replication.inventory-age", () => Observe(Metric.InventoryAge), "s",
				"Age of the oldest discovery/listing request backing the table view; absent until all discovered partitions have an inventory baseline.");
			_meter.CreateObservableGauge("datastore-replication.inventory-coverage", () => Observe(Metric.Coverage), "1",
				"Fraction of discovered partitions fully examined in this sweep; zero until discovery succeeds. Segment failures still count as examined.");
			_meter.CreateObservableGauge("datastore-replication.pass.running", () => Observe(Metric.Running), "1", "Currently running namespace/table passes.");
			_meter.CreateObservableGauge("datastore-replication.pass.completed-age", () => Observe(Metric.CompletedAge), "s", "Time since the last completed table traversal, including traversals with segment failures.");
		}

		// Shared jobs publish physical progress through their execution owner's observer only.
		public void RemoveTable(TableType type)
		{
			lock (_lock)
			{
				_tables.Remove(type);
			}
		}

		public void BeginSweep(TableType type)
		{
			lock (_lock)
			{
				_active = true;
				TableProgress table = _tables[type];
				table.Discovered = false;
				table.Running = true;
				foreach (PartitionProgress partition in table.Partitions.Values)
				{
					partition.Examined = false;
				}
			}
		}

		public void EndSweep(TableType type, bool completed)
		{
			lock (_lock)
			{
				TableProgress table = _tables[type];
				table.Running = false;
				if (completed)
				{
					table.LastCompleted = _clock.GetUtcNow();
				}
			}
		}

		public void Discover(TableType type, HashSet<DataStoreReplicationPartition> partitions, DateTimeOffset started)
		{
			lock (_lock)
			{
				TableProgress table = _tables[type];
				foreach (DataStoreReplicationPartition removed in table.Partitions.Keys.Where(key => !partitions.Contains(key)).ToArray())
				{
					table.Partitions.Remove(removed);
				}
				foreach (DataStoreReplicationPartition key in partitions)
				{
					table.Partitions.TryAdd(key, new());
				}
				table.DiscoveryStarted = started;
				table.Discovered = true;
			}
		}

		public void BeginInventory(TableType type, DataStoreReplicationPartition key, IReadOnlyList<DataStoreSegmentReplicationLogEvent> inventory, DateTimeOffset started)
		{
			lock (_lock)
			{
				PartitionProgress partition = _tables[type].Partitions[key];
				DataStoreSegmentId? previous = partition.Oldest;
				partition.Previous = previous.HasValue && inventory.Any(segment => segment.SegmentId == previous.Value) ? previous : null;
				partition.Failed = null;
				partition.InFlight = null;
				partition.Examined = false;
				partition.InventoryStarted = started;
			}
		}

		public void Pending(DataStoreSegmentReplicationLogEvent segment)
		{
			lock (_lock)
			{
				_tables[segment.Type].Partitions[new(segment.Keyspace, segment.Prefix)].InFlight = segment.SegmentId;
			}
		}

		public void FinishSegment(DataStoreSegmentReplicationLogEvent segment, bool complete)
		{
			lock (_lock)
			{
				PartitionProgress partition = _tables[segment.Type].Partitions[new(segment.Keyspace, segment.Prefix)];
				partition.InFlight = null;
				if (complete)
				{
					if (partition.Previous == segment.SegmentId)
					{
						partition.Previous = null;
					}
				}
				else
				{
					partition.Failed = Earlier(partition.Failed, segment.SegmentId);
				}
			}
		}

		public void FinishInventory(TableType type, DataStoreReplicationPartition key)
		{
			lock (_lock)
			{
				PartitionProgress partition = _tables[type].Partitions[key];
				partition.Previous = null;
				partition.Examined = true;
			}
		}

		public void Stop()
		{
			lock (_lock)
			{
				_active = false;
			}
		}

		private List<Measurement<double>> Observe(Metric metric)
		{
			List<Measurement<double>> measurements = new();
			lock (_lock)
			{
				if (!_active)
				{
					return measurements;
				}
				DateTimeOffset now = _clock.GetUtcNow();
				foreach (TableProgress table in _tables.Values)
				{
					double coverage = !table.Discovered ? 0 : table.Partitions.Count == 0 ? 1 :
						(double)table.Partitions.Values.Count(partition => partition.Examined) / table.Partitions.Count;
					double? value = null;
					if (metric == Metric.Running)
					{
						value = table.Running ? 1 : 0;
					}
					else if (metric == Metric.CompletedAge)
					{
						value = table.LastCompleted.HasValue ? Math.Max(0, (now - table.LastCompleted.Value).TotalSeconds) : null;
					}
					else if (metric == Metric.Coverage)
					{
						value = coverage;
					}
					else if (metric == Metric.InventoryAge)
					{
						DateTimeOffset? oldestInventory = table.DiscoveryStarted;
						foreach (PartitionProgress partition in table.Partitions.Values)
						{
							if (!partition.InventoryStarted.HasValue)
							{
								oldestInventory = null;
								break;
							}
							if (partition.InventoryStarted < oldestInventory)
							{
								oldestInventory = partition.InventoryStarted;
							}
						}
						if (oldestInventory.HasValue)
						{
							value = Math.Max(0, (now - oldestInventory.Value).TotalSeconds);
						}
					}
					else
					{
						DataStoreSegmentId? oldest = null;
						foreach (PartitionProgress partition in table.Partitions.Values)
						{
							oldest = Earlier(oldest, partition.Oldest);
						}
						if (oldest.HasValue)
						{
							value = Math.Max(0, (now - oldest.Value.AsTimeOffset()).TotalSeconds);
						}
						else if (coverage == 1)
						{
							value = 0;
						}
					}
					if (value.HasValue)
					{
						measurements.Add(new(value.Value, table.Tags));
					}
				}
			}
			return measurements;
		}

		private static DataStoreSegmentId? Earlier(DataStoreSegmentId? left, DataStoreSegmentId? right)
			=> !left.HasValue || (right.HasValue && right.Value.CompareTo(left.Value) < 0) ? right : left;

		public void Dispose()
		{
			Stop();
			_meter.Dispose();
		}

		private enum Metric { OutstandingAge, InventoryAge, Coverage, Running, CompletedAge }

		private sealed class TableProgress(KeyValuePair<string, object?>[] tags)
		{
			public KeyValuePair<string, object?>[] Tags { get; } = tags;
			public Dictionary<DataStoreReplicationPartition, PartitionProgress> Partitions { get; } = new();
			public DateTimeOffset? DiscoveryStarted { get; set; }
			public bool Discovered { get; set; }
			public bool Running { get; set; }
			public DateTimeOffset? LastCompleted { get; set; }
		}

		private sealed class PartitionProgress
		{
			public DataStoreSegmentId? Previous { get; set; }
			public DataStoreSegmentId? Failed { get; set; }
			public DataStoreSegmentId? InFlight { get; set; }
			public DateTimeOffset? InventoryStarted { get; set; }
			public bool Examined { get; set; }
			public DataStoreSegmentId? Oldest => Earlier(Previous, Earlier(Failed, InFlight));
		}
	}
}
