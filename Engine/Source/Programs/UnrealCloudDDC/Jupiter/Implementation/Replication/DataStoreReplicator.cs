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
	/// region's ReplicationLogController for its complete inventory. Each record type merges into ordinary regional logs
	/// using local physical-source-segment receipts. Native source metadata survives onward forwarding through local
	/// flushes. Enable replication only after merge-aware Ref writes are enabled in every region.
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
		private readonly string _source;
		private CancellationTokenSource _replicationTokenSource = new CancellationTokenSource();
		private bool _disposed = false;

		private static Histogram<long>? s_replicatedCounter;
		private static Counter<long>? s_replicationAttempts;

		private static readonly JsonSerializerOptions DefaultSerializerSettings = ConfigureJsonOptions();

		public DataStoreReplicator(ReplicatorSettings replicatorSettings, ClusterSettings clusterSettings, IHttpClientFactory httpClientFactory, ReplicatorStateStore stateStore, IServiceCredentials serviceCredentials, ILogger<DataStoreReplicator> logger, Meter meter, DataStoreMergeImporter mergeImporter)
		{
			_name = replicatorSettings.ReplicatorName;
			_namespace = new NamespaceId(replicatorSettings.NamespaceToReplicate);
			_replicatorSettings = replicatorSettings;
			_stateStore = stateStore;
			_serviceCredentials = serviceCredentials;
			_logger = logger;
			_mergeImporter = mergeImporter;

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

				_logger.LogInformation("{Name} Starting data store segment replication for table types {TableTypes}. MaxParallelism: {MaxParallelism}", _name, _tableTypes, _replicatorSettings.MaxParallelReplications);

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

			DataStoreSegmentReplicationLogEvents remoteSegments = await GetRemoteSegmentsAsync(type, replicationToken);
			if (remoteSegments.Events.Any(segment => segment.Type != type))
			{
				throw new InvalidDataException("DataStore inventory contains an unexpected table type.");
			}
			return await MergeTableAsync(remoteSegments, replicationToken);
		}

		private async Task<(int, long)> MergeTableAsync(DataStoreSegmentReplicationLogEvents inventory, CancellationToken token)
		{
			int completed = 0;
			long newest = inventory.Events.Count == 0 ? 0 : inventory.Events.Max(segment => segment.SegmentId.AsTimeOffset().ToUnixTimeSeconds());
			await Parallel.ForEachAsync(inventory.Events.GroupBy(segment => (segment.Keyspace, segment.Prefix)),
				new ParallelOptions { MaxDegreeOfParallelism = _replicatorSettings.MaxParallelReplications, CancellationToken = token },
				async (partition, cancellationToken) =>
				{
					foreach (DataStoreSegmentReplicationLogEvent segment in partition.OrderBy(segment => segment.SegmentId))
					{
						try
						{
							LogReplicationHeartbeat();
							if (await _mergeImporter.ImportAsync(_source, segment,
								(file, downloadToken) => DownloadSegmentToFileAsync(segment, file, downloadToken), cancellationToken))
							{
								Interlocked.Increment(ref completed);
							}
						}
						catch (Exception exception) when (exception is not OperationCanceledException)
						{
							_logger.LogError(exception, "{Name} failed to merge segment {Segment} for {Keyspace}/{Prefix}; the next inventory will retry it", _name, segment.SegmentId, segment.Keyspace, segment.Prefix);
						}
					}
				});
			return (completed, newest);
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

		private async Task<DataStoreSegmentReplicationLogEvents> GetRemoteSegmentsAsync(TableType type, CancellationToken cancellationToken)
		{
			Uri uri = new Uri($"/api/v1/replication-log/datastore/{type}/segments", UriKind.Relative);
			// ResponseHeadersRead ends HttpClient's timeout at the headers; retain it through JSON parsing.
			using CancellationTokenSource timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			timeout.CancelAfter(_httpClient.Timeout);
			CancellationToken requestToken = timeout.Token;

			HttpResponseMessage? response = null;
			Exception? lastException = null;
			const int RetryAttempts = 3;
			for (int i = 0; i < RetryAttempts; i++)
			{
				using HttpRequestMessage request = await BuildHttpRequestAsync(HttpMethod.Get, uri);
				try
				{
					response = await _httpClient.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, requestToken);
					break;
				}
				catch (HttpRequestException e)
				{
					response = null;
					if (e.StatusCode == HttpStatusCode.TooManyRequests)
					{
						continue;
					}
					if (e.InnerException is not IOException)
					{
						throw;
					}

					lastException = e;
				}
			}

			if (response == null)
			{
				throw new Exception("Data store segment list response never set", lastException);
			}

			using HttpResponseMessage completedResponse = response;
			completedResponse.EnsureSuccessStatusCode();
			await using Stream body = await completedResponse.Content.ReadAsStreamAsync(requestToken);
			DataStoreSegmentReplicationLogEvents? result = await JsonSerializer.DeserializeAsync<DataStoreSegmentReplicationLogEvents>(body, DefaultSerializerSettings, requestToken);
			if (result?.Events == null)
			{
				throw new InvalidDataException($"Failed to deserialize data store segment list for {type}.");
			}

			return result;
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
