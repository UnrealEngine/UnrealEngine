// Copyright Epic Games, Inc. All Rights Reserved.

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
using EpicGames.Core;
using Jupiter.Common;
using Jupiter.Controllers;
using Jupiter.DataStore;
using Microsoft.Extensions.Logging;

namespace Jupiter.Implementation
{
	/// <summary>
	/// Replicates Data Store log segments from a remote region into this region.
	///
	/// Data Store segments are written per region into an object store (e.g. S3). This replicator polls the source
	/// region's ReplicationLogController for namespace-selected partitions and enumerates them in bounded parallel tasks.
	/// In Merge mode, each record type merges into ordinary regional logs
	/// using local physical-source-segment receipts. Native source metadata survives onward forwarding through local
	/// flushes. Enable merging only after merge-aware Ref writes are enabled in every region.
	/// Seed mode copies unchanged segments into regional object storage without importing their records.
	/// </summary>
	public class DataStoreReplicator : IReplicator
	{
		private readonly string _name;
		private readonly ILogger _logger;
		private readonly ManualResetEvent _replicationFinishedEvent = new ManualResetEvent(true);
		private readonly ReplicatorSettings _replicatorSettings;
		private readonly ReplicatorStateStore _stateStore;
		private readonly ReplicationStateKey _stateKey;
		private readonly IServiceCredentials _serviceCredentials;
		private readonly HttpClient _httpClient;
		private readonly NamespaceId _namespace;
		private readonly TableType[] _tableTypes;
		private readonly DataStoreState _replicationState = new();
		private int _replicationRunning;
		private readonly DataStoreMergeImporter _mergeImporter;
		private readonly IDataStoreObjectStore _objectStore;
		private readonly DataStoreReplicationMode _mode;
		private readonly TimeProvider _clock;
		private readonly string _source;
		private readonly INamespacePolicyResolver _namespacePolicyResolver;
		private CancellationTokenSource _replicationTokenSource = new CancellationTokenSource();
		private bool _disposed = false;

		private readonly Counter<long> _replicationCompleted;
		private readonly Counter<long> _mergeRecords;
		private readonly DataStoreReplicationProgress _progress;
		private static Counter<long>? s_replicationAttempts;

		private static readonly JsonSerializerOptions DefaultSerializerSettings = ConfigureJsonOptions();

		public DataStoreReplicator(ReplicatorSettings replicatorSettings, ClusterSettings clusterSettings, IHttpClientFactory httpClientFactory, ReplicatorStateStore stateStore, IServiceCredentials serviceCredentials, ILogger<DataStoreReplicator> logger, Meter meter, DataStoreMergeImporter mergeImporter, INamespacePolicyResolver namespacePolicyResolver, IDataStoreObjectStore objectStore, TimeProvider? clock = null)
		{
			if (!Enum.IsDefined(replicatorSettings.DataStoreReplicationMode))
			{
				throw new ArgumentException("Unknown DataStore replication mode.", nameof(replicatorSettings));
			}
			if (replicatorSettings.MaxSegmentAge <= TimeSpan.Zero)
			{
				throw new ArgumentOutOfRangeException(nameof(replicatorSettings), "MaxSegmentAge must be positive.");
			}
			_clock = clock ?? TimeProvider.System;
			_mode = replicatorSettings.DataStoreReplicationMode;
			_objectStore = objectStore;
			_name = replicatorSettings.ReplicatorName;
			_namespace = new NamespaceId(replicatorSettings.NamespaceToReplicate);
			_replicatorSettings = replicatorSettings;
			_stateStore = stateStore;
			_serviceCredentials = serviceCredentials;
			_logger = logger;
			_mergeImporter = mergeImporter;
			_namespacePolicyResolver = namespacePolicyResolver;

			if (replicatorSettings.DataStoreTableTypes != null && replicatorSettings.DataStoreTableTypes.Length > 0)
			{
				_tableTypes = replicatorSettings.DataStoreTableTypes.Select(s => Enum.Parse<TableType>(s, ignoreCase: true)).ToArray();
			}
			else
			{
				_tableTypes = Enum.GetValues<TableType>();
			}

			_httpClient = httpClientFactory.CreateClient();

			// Prefer to look up the base address using the site name
			if (replicatorSettings.SourceSite != null)
			{
				foreach (PeerSettings peerSettings in clusterSettings.Peers)
				{
					if (peerSettings.Name == replicatorSettings.SourceSite && peerSettings.Endpoints.Count > 0)
					{
						_httpClient.BaseAddress = peerSettings.Endpoints.First().Url;
						break;
					}
				}

				if (_httpClient.BaseAddress == null)
				{
					throw new Exception($"No replicator source base address could be determined for peer {replicatorSettings.SourceSite}");
				}
			}
			else
			{
				_httpClient.BaseAddress = new Uri(replicatorSettings.ConnectionString);
			}

			_source = replicatorSettings.SourceSite ?? _httpClient.BaseAddress.AbsoluteUri;

			_stateKey = new(_namespace, _name, ReplicatorVersion.DataStore, _source);
			// Load checkpoints on the first run, after hosted-service startup reconciles remote receipts.

			Info = new ReplicatorInfo(replicatorSettings.ReplicatorName, _namespace, _replicationState);

			_replicationCompleted = meter.CreateCounter<long>("datastore-replication.completed", description: "Newly completed DataStore segment imports or seed copies.");
			_mergeRecords = meter.CreateCounter<long>("datastore-replication.merge.records", "{record}",
				"Acknowledged record merges by outcome; changed denotes an older remote API without insertion details. Retries count again; receipt skips and Seed copies are excluded.");
			s_replicationAttempts ??= meter.CreateCounter<long>("datastore-replication.attempts");
			_progress = new(meter, _name, _namespace.ToString(), _tableTypes.Where(_mergeImporter.SupportsTable), _clock);
		}

		private static JsonSerializerOptions ConfigureJsonOptions()
		{
			JsonSerializerOptions options = new JsonSerializerOptions();
			BaseStartup.ConfigureJsonOptions(options);
			return options;
		}

		public void Dispose()
		{
			Dispose(true);
			GC.SuppressFinalize(this);
		}

		protected virtual void Dispose(bool disposing)
		{
			if (_disposed)
			{
				return;
			}

			if (disposing)
			{
				_replicationFinishedEvent.WaitOne();
				_replicationFinishedEvent.Dispose();
				_progress.Dispose();
				_replicationTokenSource.Dispose();

				_httpClient.Dispose();
			}

			_disposed = true;
		}

		public async Task<bool> TriggerNewReplicationsAsync()
		{
			if (Interlocked.CompareExchange(ref _replicationRunning, 1, 0) != 0)
			{
				_logger.LogDebug("Skipping replication of replicator: {Name} as it was already running.", _name);
				return false;
			}

			int countOfReplicationsDone = 0;
			long newestSegmentSeen;

			try
			{
				if (!_replicationTokenSource.TryReset())
				{
					_replicationTokenSource.Dispose();
					_replicationTokenSource = new CancellationTokenSource();
				}

				_replicationFinishedEvent.Reset();
				CancellationToken replicationToken = _replicationTokenSource.Token;

				LogReplicationHeartbeat();
				_progress.BeginSweep();
				_replicationState.LastBucket = (await _stateStore.ReadAsync(_stateKey, replicationToken))?.LastBucket;
				ReplicatorState previousState = new() { LastBucket = _replicationState.LastBucket };
				newestSegmentSeen = ParseHighWaterMark(previousState.LastBucket);

				Info.CountOfRunningReplications = 0;

				_logger.LogInformation("{Name} Starting data store segment replication in {Mode} mode for table types {TableTypes}. MaxParallelism: {MaxParallelism}", _name, _mode, _tableTypes, _replicatorSettings.MaxParallelReplications);

				foreach (TableType type in _tableTypes)
				{
					if (replicationToken.IsCancellationRequested)
					{
						break;
					}

					// The registered record type determines whether this table participates in replication.
					if (!_mergeImporter.SupportsTable(type))
					{
						continue;
					}

					(int countForType, long newestForType) = await ReplicateTableTypeAsync(type, replicationToken);
					countOfReplicationsDone += countForType;
					newestSegmentSeen = Math.Max(newestSegmentSeen, newestForType);
				}

				// The high water mark is observability only. Full inventories retry every unreceipted/missing segment.
				string newHighWaterMark = newestSegmentSeen.ToString(System.Globalization.CultureInfo.InvariantCulture);
				if (newHighWaterMark != _replicationState.LastBucket)
				{
					await SaveStateAsync(newHighWaterMark, previousState);
				}

				Info.LastRun = DateTime.Now;
			}
			finally
			{
				_replicationFinishedEvent.Set();
				Volatile.Write(ref _replicationRunning, 0);
			}

			_logger.LogInformation("{Name} finished data store segment replication run. Segments replicated: {Count}", _name, countOfReplicationsDone);

			return countOfReplicationsDone != 0;
		}

		private async Task<(int, long)> ReplicateTableTypeAsync(TableType type, CancellationToken replicationToken)
		{
			LogReplicationHeartbeat();
			DateTimeOffset discoveryStarted = _clock.GetUtcNow();
			DataStoreReplicationPartitions discovery = await DiscoverRemotePartitionsAsync(type, replicationToken);
			if (discovery.Partitions == null)
			{
				throw new InvalidDataException("DataStore discovery did not return partitions.");
			}
			KeyspaceId expected = type == TableType.Ref ? KeyspaceId.FromNamespace(_namespace) :
				KeyspaceId.FromStoragePool(_namespacePolicyResolver.GetPoliciesForNs(_namespace).StoragePool);
			HashSet<DataStoreReplicationPartition> partitions = new();
			foreach (DataStoreReplicationPartition partition in discovery.Partitions)
			{
				if (partition == null || partition.Keyspace != expected || !DataStoreReplicationPartition.IsValidPathComponent(partition.Keyspace.ToString()) || !DataStoreReplicationPartition.IsValidPathComponent(partition.Prefix))
				{
					throw new InvalidDataException($"DataStore discovery returned an invalid partition or incompatible {type} keyspace; expected {expected}.");
				}
				partitions.Add(partition);
			}

			_progress.Discover(type, partitions, discoveryStarted);
			int completed = 0;
			long newest = 0;
			await Parallel.ForEachAsync(partitions,
				new ParallelOptions { MaxDegreeOfParallelism = _replicatorSettings.MaxParallelReplications, CancellationToken = replicationToken },
				async (partition, cancellationToken) =>
				{
					try
					{
						DateTimeOffset inventoryStarted = _clock.GetUtcNow();
						DataStoreSegmentReplicationLogEvents inventory = await GetRemoteReplicationLogEventsAsync(type, partition, cancellationToken);
						if (inventory.Events == null || inventory.Events.Any(segment => segment == null || segment.Type != type || segment.Keyspace != partition.Keyspace || segment.Prefix != partition.Prefix))
						{
							throw new InvalidDataException("DataStore inventory contains a segment outside the requested partition.");
						}
						HashSet<(string Path, long Size)> existingSegments = new();
						if (_mode == DataStoreReplicationMode.Seed)
						{
							await foreach (DataStoreFile file in _objectStore.EnumerateFilesAsync(partition.Keyspace, $"Objects/{type}/{partition.Keyspace}/{partition.Prefix}/", cancellationToken))
							{
								existingSegments.Add((file.Path, file.Size));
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
							cancellationToken.ThrowIfCancellationRequested();
							LogReplicationHeartbeat();
							long observed = segment.SegmentId.AsTimeOffset().ToUnixTimeSeconds();
							long previous;
							do
							{
								previous = Interlocked.Read(ref newest);
							} while (observed > previous && Interlocked.CompareExchange(ref newest, observed, previous) != previous);
							// Check each segment when it is reached: a long sweep can outlive the remaining age window.
							if (_clock.GetUtcNow() - segment.SegmentId.AsTimeOffset() > _replicatorSettings.MaxSegmentAge)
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
								if (replicated)
								{
									Interlocked.Increment(ref completed);
									_replicationCompleted.Add(1, new KeyValuePair<string, object?>("replicator", _name), new KeyValuePair<string, object?>("namespace", _namespace));
								}
							}
							catch (Exception exception) when (exception is not OperationCanceledException)
							{
								_logger.LogError(exception, "{Name} failed to replicate segment {Segment} for {Keyspace}/{Prefix}; the next discovery will retry it", _name, segment.SegmentId, segment.Keyspace, segment.Prefix);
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
						_logger.LogError(exception, "{Name} failed to enumerate partition {Keyspace}/{Prefix}; the next discovery will retry it", _name, partition.Keyspace, partition.Prefix);
					}
				});
			return (completed, newest);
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
					using HttpResponseMessage response = await _httpClient.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, cancellationToken);

					if (response.StatusCode == HttpStatusCode.NotFound)
					{
						_logger.LogWarning("{Name} failed to replicate data store segment {Segment} in {Type} {Keyspace} {Prefix} as it was not found in the remote region.", _name, segment.SegmentId, segment.Type, segment.Keyspace, segment.Prefix);
						return false;
					}

					response.EnsureSuccessStatusCode();

					await using Stream s = await response.Content.ReadAsStreamAsync(cancellationToken);
					await using FileStream fs = new FileStream(destination.FullName, FileMode.Create, FileAccess.Write, FileShare.None, 4096, FileOptions.Asynchronous);
					byte[] buffer = new byte[65536];
					long remaining = segment.Size;
					while (remaining > 0)
					{
						int read = await s.ReadAsync(buffer.AsMemory(0, (int)Math.Min(buffer.Length, remaining)), cancellationToken);
						if (read == 0)
						{
							throw new EndOfStreamException("Incomplete DataStore segment download.");
						}
						await fs.WriteAsync(buffer.AsMemory(0, read), cancellationToken);
						remaining -= read;
					}
					if (await s.ReadAsync(buffer.AsMemory(0, 1), cancellationToken) != 0)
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

		private void LogReplicationHeartbeat()
		{
			s_replicationAttempts?.Add(1, new KeyValuePair<string, object?>("replicator", _name), new KeyValuePair<string, object?>("namespace", _namespace));
		}

		private static long ParseHighWaterMark(string? lastBucket)
		{
			if (long.TryParse(lastBucket, System.Globalization.CultureInfo.InvariantCulture, out long value))
			{
				return value;
			}

			return 0;
		}

		private async Task SaveStateAsync(string? lastBucket, ReplicatorState? expectedOldState = null)
		{
			if (await _stateStore.WriteAsync(_stateKey, lastBucket, expectedOldState))
			{
				_replicationState.LastBucket = lastBucket;
			}
			else
			{
				_replicationState.LastBucket = (await _stateStore.ReadAsync(_stateKey))?.LastBucket;
				_logger.LogWarning("Replication state for {Name} changed during processing; preserving the observed checkpoint", _name);
			}
		}

		public void SetReplicationOffset(long? state)
		{
			SaveStateAsync(state?.ToString(System.Globalization.CultureInfo.InvariantCulture)).GetAwaiter().GetResult();
		}

		public async Task StopReplicatingAsync()
		{
			if (_disposed)
			{
				return;
			}

			await _replicationTokenSource.CancelAsync();
			await _replicationFinishedEvent.WaitOneAsync();
			_progress.Stop();
		}

		public ReplicatorState State => _replicationState;

		public ReplicatorInfo Info { get; private set; }

		public Task DeleteStateAsync()
		{
			return SaveStateAsync(null);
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
		}

		public void BeginSweep()
		{
			lock (_lock)
			{
				_active = true;
				foreach (TableProgress table in _tables.Values)
				{
					table.Discovered = false;
					foreach (PartitionProgress partition in table.Partitions.Values)
					{
						partition.Examined = false;
					}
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
					if (metric == Metric.Coverage)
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

		private enum Metric { OutstandingAge, InventoryAge, Coverage }

		private sealed class TableProgress(KeyValuePair<string, object?>[] tags)
		{
			public KeyValuePair<string, object?>[] Tags { get; } = tags;
			public Dictionary<DataStoreReplicationPartition, PartitionProgress> Partitions { get; } = new();
			public DateTimeOffset? DiscoveryStarted { get; set; }
			public bool Discovered { get; set; }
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
