// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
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
		private readonly string _source;
		private readonly INamespacePolicyResolver _namespacePolicyResolver;
		private CancellationTokenSource _replicationTokenSource = new CancellationTokenSource();
		private bool _disposed = false;

		private static Histogram<long>? s_replicatedCounter;
		private static Counter<long>? s_replicationAttempts;

		private static readonly JsonSerializerOptions DefaultSerializerSettings = ConfigureJsonOptions();

		public DataStoreReplicator(ReplicatorSettings replicatorSettings, ClusterSettings clusterSettings, IHttpClientFactory httpClientFactory, ReplicatorStateStore stateStore, IServiceCredentials serviceCredentials, ILogger<DataStoreReplicator> logger, Meter meter, DataStoreMergeImporter mergeImporter, INamespacePolicyResolver namespacePolicyResolver, IDataStoreObjectStore objectStore)
		{
			if (!Enum.IsDefined(replicatorSettings.DataStoreReplicationMode))
			{
				throw new ArgumentException("Unknown DataStore replication mode.", nameof(replicatorSettings));
			}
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

			s_replicatedCounter ??= meter.CreateHistogram<long>("datastore-replication.active");
			s_replicationAttempts ??= meter.CreateCounter<long>("datastore-replication.attempts");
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

			int completed = 0;
			long newest = 0;
			await Parallel.ForEachAsync(partitions,
				new ParallelOptions { MaxDegreeOfParallelism = _replicatorSettings.MaxParallelReplications, CancellationToken = replicationToken },
				async (partition, cancellationToken) =>
				{
					try
					{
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
						foreach (DataStoreSegmentReplicationLogEvent segment in inventory.Events.OrderBy(segment => segment.SegmentId))
						{
							long observed = segment.SegmentId.AsTimeOffset().ToUnixTimeSeconds();
							long previous;
							do
							{
								previous = Interlocked.Read(ref newest);
							} while (observed > previous && Interlocked.CompareExchange(ref newest, observed, previous) != previous);
							try
							{
								LogReplicationHeartbeat();
								bool replicated = _mode == DataStoreReplicationMode.Seed
									? await SeedSegmentAsync(segment, existingSegments, cancellationToken)
									: await _mergeImporter.ImportAsync(_source, segment,
										(file, downloadToken) => DownloadSegmentToFileAsync(segment, file, downloadToken), cancellationToken);
								if (replicated)
								{
									Interlocked.Increment(ref completed);
								}
							}
							catch (Exception exception) when (exception is not OperationCanceledException)
							{
								_logger.LogError(exception, "{Name} failed to replicate segment {Segment} for {Keyspace}/{Prefix}; the next discovery will retry it", _name, segment.SegmentId, segment.Keyspace, segment.Prefix);
							}
						}
					}
					catch (Exception exception) when (exception is not OperationCanceledException)
					{
						_logger.LogError(exception, "{Name} failed to enumerate partition {Keyspace}/{Prefix}; the next discovery will retry it", _name, partition.Keyspace, partition.Prefix);
					}
				});
			return (completed, newest);
		}

		private async Task<bool> SeedSegmentAsync(DataStoreSegmentReplicationLogEvent segment, HashSet<(string Path, long Size)> existingSegments, CancellationToken cancellationToken)
		{
			string fileName = $"{segment.SegmentId}.bulk";
			if (existingSegments.Contains((fileName, segment.Size)))
			{
				return false;
			}

			FileInfo temporary = new(Path.Combine(Path.GetTempPath(), $"datastore-seed-{Guid.NewGuid():N}.bulk"));
			try
			{
				if (!await DownloadSegmentToFileAsync(segment, temporary, cancellationToken))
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
}
