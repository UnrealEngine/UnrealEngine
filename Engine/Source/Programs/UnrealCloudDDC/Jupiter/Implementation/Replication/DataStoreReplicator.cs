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
using OpenTelemetry.Trace;

namespace Jupiter.Implementation
{
	/// <summary>
	/// Replicates Data Store log segments from a remote region into this region.
	///
	/// Data Store segments are written per region into an object store (e.g. S3). This replicator polls the source
	/// region's ReplicationLogController for the segments it has, downloads the ones missing locally, writes them into
	/// the local object store and then publishes the OnNewDataStoreSegment event. The cloud event consumers (the data
	/// store table log service) react to that event exactly as they would for a locally written segment - pulling it down
	/// to the local file system and hydrating the in memory table - in-process with local events, or across every
	/// instance in the region with Redis.
	/// </summary>
	public class DataStoreReplicator : IReplicator
	{
		private readonly string _name;
		private readonly ILogger _logger;
		private readonly ManualResetEvent _replicationFinishedEvent = new ManualResetEvent(true);
		private readonly ReplicatorSettings _replicatorSettings;
		private readonly IDataStoreObjectStore _objectStore;
		private readonly ICloudEventPublisher _cloudEventPublisher;
		private readonly IReplicationLog _replicationLog;
		private readonly IServiceCredentials _serviceCredentials;
		private readonly Tracer _tracer;
		private readonly HttpClient _httpClient;
		private readonly NamespaceId _namespace;
		private readonly TableType[] _tableTypes;
		private DataStoreState _replicationState;
		private bool _replicationRunning;
		private CancellationTokenSource _replicationTokenSource = new CancellationTokenSource();
		private bool _disposed = false;

		private static Histogram<long>? s_replicatedCounter;
		private static Counter<long>? s_replicationAttempts;

		private static readonly JsonSerializerOptions DefaultSerializerSettings = ConfigureJsonOptions();

		public DataStoreReplicator(ReplicatorSettings replicatorSettings, ClusterSettings clusterSettings, IDataStoreObjectStore objectStore, ICloudEventPublisher cloudEventPublisher, IHttpClientFactory httpClientFactory, IReplicationLog replicationLog, IServiceCredentials serviceCredentials, Tracer tracer, ILogger<DataStoreReplicator> logger, Meter meter)
		{
			_name = replicatorSettings.ReplicatorName;
			_namespace = new NamespaceId(replicatorSettings.NamespaceToReplicate);
			_replicatorSettings = replicatorSettings;
			_objectStore = objectStore;
			_cloudEventPublisher = cloudEventPublisher;
			_replicationLog = replicationLog;
			_serviceCredentials = serviceCredentials;
			_tracer = tracer;
			_logger = logger;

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

			ReplicatorState? replicatorState = _replicationLog.GetReplicatorStateAsync(_namespace, _name).Result;
			_replicationState = replicatorState == null ? new DataStoreState() : new DataStoreState { LastBucket = replicatorState.LastBucket };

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
			if (_replicationRunning)
			{
				_logger.LogDebug("Skipping replication of replicator: {Name} as it was already running.", _name);
				return false;
			}

			int countOfReplicationsDone = 0;
			long newestSegmentSeen = ParseHighWaterMark(_replicationState.LastBucket);

			try
			{
				LogReplicationHeartbeat();

				if (!_replicationTokenSource.TryReset())
				{
					_replicationTokenSource.Dispose();
					_replicationTokenSource = new CancellationTokenSource();
				}

				_replicationRunning = true;
				_replicationFinishedEvent.Reset();
				CancellationToken replicationToken = _replicationTokenSource.Token;

				Info.CountOfRunningReplications = 0;

				_logger.LogInformation("{Name} Starting data store segment replication for table types {TableTypes}. MaxParallelism: {MaxParallelism}", _name, _tableTypes, _replicatorSettings.MaxParallelReplications);

				foreach (TableType type in _tableTypes)
				{
					if (replicationToken.IsCancellationRequested)
					{
						break;
					}

					// never replicate the blob table type, this will be replicated by the blob replicator instead
					if (type == TableType.Blob)
					{
						continue;
					}

					(int countForType, long newestForType) = await ReplicateTableTypeAsync(type, replicationToken);
					countOfReplicationsDone += countForType;
					newestSegmentSeen = Math.Max(newestSegmentSeen, newestForType);
				}

				// persist a coarse high water mark for observability; replication correctness relies on the local object store diff above
				string newHighWaterMark = newestSegmentSeen.ToString(System.Globalization.CultureInfo.InvariantCulture);
				if (newHighWaterMark != _replicationState.LastBucket)
				{
					_replicationState.LastBucket = newHighWaterMark;
					await SaveStateAsync();
				}

				Info.LastRun = DateTime.Now;
			}
			finally
			{
				_replicationRunning = false;
				_replicationFinishedEvent.Set();
			}

			_logger.LogInformation("{Name} finished data store segment replication run. Segments replicated: {Count}", _name, countOfReplicationsDone);

			return countOfReplicationsDone != 0;
		}

		private async Task<(int, long)> ReplicateTableTypeAsync(TableType type, CancellationToken replicationToken)
		{
			LogReplicationHeartbeat();

			DataStoreSegmentReplicationLogEvents remoteSegments = await GetRemoteSegmentsAsync(type, replicationToken);

			int countOfReplicationsDone = 0;
			long newestSegmentSeen = 0;

			// group by the partition (keyspace + prefix) so we only need to enumerate the local object store once per partition
			foreach (IGrouping<(KeyspaceId Keyspace, string Prefix), DataStoreSegmentReplicationLogEvent> partition in remoteSegments.Events.GroupBy(e => (e.Keyspace, e.Prefix)))
			{
				if (replicationToken.IsCancellationRequested)
				{
					break;
				}

				KeyspaceId keyspace = partition.Key.Keyspace;
				string prefix = partition.Key.Prefix;

				HashSet<DataStoreSegmentId> localSegments = await GetLocalSegmentsAsync(type, keyspace, prefix, replicationToken);

				List<DataStoreSegmentReplicationLogEvent> missingSegments = partition.Where(e => !localSegments.Contains(e.SegmentId)).ToList();

				foreach (DataStoreSegmentReplicationLogEvent segment in partition)
				{
					newestSegmentSeen = Math.Max(newestSegmentSeen, segment.SegmentId.AsTimeOffset().ToUnixTimeSeconds());
				}

				if (missingSegments.Count == 0)
				{
					continue;
				}

				_logger.LogInformation("{Name} found {Count} missing data store segments for {Type} {Keyspace} {Prefix}", _name, missingSegments.Count, type, keyspace, prefix);

				await Parallel.ForEachAsync(missingSegments,
					new ParallelOptions { MaxDegreeOfParallelism = _replicatorSettings.MaxParallelReplications, CancellationToken = replicationToken },
					async (segment, ctx) =>
					{
						bool replicated = await ReplicateSegmentAsync(segment, ctx);
						if (replicated)
						{
							Interlocked.Increment(ref countOfReplicationsDone);
						}
					});
			}

			return (countOfReplicationsDone, newestSegmentSeen);
		}

		private async Task<bool> ReplicateSegmentAsync(DataStoreSegmentReplicationLogEvent segment, CancellationToken cancellationToken)
		{
			using TelemetrySpan scope = _tracer.StartActiveSpan("replicator.replicate_datastore_segment")
				.SetAttribute("operation.name", "replicator.replicate_datastore_segment")
				.SetAttribute("resource.name", $"{segment.Type}.{segment.Keyspace}.{segment.Prefix}.{segment.SegmentId}")
				.SetAttribute("keyspace", segment.Keyspace.ToString())
				.SetAttribute("type", segment.Type.ToString())
				.SetAttribute("prefix", segment.Prefix);

			LogReplicationHeartbeat();

			string remotePath = $"Objects/{segment.Type}/{segment.Keyspace}/{segment.Prefix}/{segment.SegmentId}.bulk";
			FileInfo tempFile = new FileInfo(Path.Combine(Path.GetTempPath(), $"datastore-replicator-{Guid.NewGuid()}.bulk"));

			try
			{
				bool downloaded = await DownloadSegmentToFileAsync(segment, tempFile, cancellationToken);
				if (!downloaded)
				{
					return false;
				}

				// write the segment into the local object store so it lives in this region just like a locally written segment
				await _objectStore.PutFileAsync(segment.Keyspace, tempFile, remotePath, cancellationToken);

				// publish that a new segment is available just like if we wrote it locally
				await _cloudEventPublisher.PublishMessageAsync(new DataStoreNewSegmentMessage(segment.Keyspace, segment.Type, segment.Prefix, segment.SegmentId));

				_logger.LogDebug("{Name} replicated data store segment {Segment} for {Type} {Keyspace} {Prefix}", _name, segment.SegmentId, segment.Type, segment.Keyspace, segment.Prefix);
				return true;
			}
			finally
			{
				if (tempFile.Exists)
				{
					tempFile.Delete();
				}
			}
		}

		private async Task<bool> DownloadSegmentToFileAsync(DataStoreSegmentReplicationLogEvent segment, FileInfo destination, CancellationToken cancellationToken)
		{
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
					await s.CopyToAsync(fs, cancellationToken);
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

			HttpResponseMessage? response = null;
			Exception? lastException = null;
			const int RetryAttempts = 3;
			for (int i = 0; i < RetryAttempts; i++)
			{
				using HttpRequestMessage request = await BuildHttpRequestAsync(HttpMethod.Get, uri);
				try
				{
					response = await _httpClient.SendAsync(request, cancellationToken);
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

			response.EnsureSuccessStatusCode();
			string body = await response.Content.ReadAsStringAsync(cancellationToken);

			DataStoreSegmentReplicationLogEvents? result = JsonSerializer.Deserialize<DataStoreSegmentReplicationLogEvents>(body, DefaultSerializerSettings);
			if (result?.Events == null)
			{
				throw new Exception($"Failed to deserialize data store segment list for {type}. Body: {body}");
			}

			return result;
		}

		private async Task<HashSet<DataStoreSegmentId>> GetLocalSegmentsAsync(TableType type, KeyspaceId keyspace, string prefix, CancellationToken cancellationToken)
		{
			HashSet<DataStoreSegmentId> localSegments = new HashSet<DataStoreSegmentId>();

			string remotePathBase = $"Objects/{type}/{keyspace}/{prefix}/";
			await foreach (DataStoreFile file in _objectStore.EnumerateFilesAsync(keyspace, remotePathBase, cancellationToken))
			{
				string fileName = file.Path;
				if (!fileName.EndsWith(".bulk", StringComparison.OrdinalIgnoreCase))
				{
					continue;
				}

				string segmentText = fileName.Substring(0, fileName.Length - ".bulk".Length);
				if (DataStoreSegmentId.TryParse(segmentText, out DataStoreSegmentId segmentId))
				{
					localSegments.Add(segmentId);
				}
			}

			return localSegments;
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

		private async Task SaveStateAsync()
		{
			await _replicationLog.UpdateReplicatorStateAsync(_namespace, _name, new ReplicatorState { LastBucket = _replicationState.LastBucket });
		}

		public void SetReplicationOffset(long? state)
		{
			_replicationState.LastBucket = state?.ToString(System.Globalization.CultureInfo.InvariantCulture);
			SaveStateAsync().Wait();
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
			_replicationState = new DataStoreState();
			return SaveStateAsync();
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
