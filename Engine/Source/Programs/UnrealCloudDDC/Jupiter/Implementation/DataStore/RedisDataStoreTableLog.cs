// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.DataStore;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;
using StackExchange.Redis;

namespace Jupiter.Implementation;

public class RedisDataStoreTableLog : IDataStoreTableLog, IDataStoreHydrationSource, IDisposable
{
	private readonly FilesystemDataStoreTableLog _filesystemTableLog;
	private readonly IOptionsMonitor<DataStoreSettings> _settings;
	private readonly IConnectionMultiplexer _redisConnection;
	private readonly ILogger<RedisDataStoreTableLog> _logger;
	private readonly Tracer _tracer;
	private readonly ICloudEventPublisher _cloudEventPublisher;
	private readonly ICloudEventSource _cloudEventSource;
	private DataStoreSegmentId? _currentSegmentId;
	private readonly SemaphoreSlim _flushGate = new(1, 1);
	public RedisDataStoreTableLog(IServiceProvider provider, IOptionsMonitor<DataStoreSettings> settings, IConnectionMultiplexer redisConnection, ILogger<RedisDataStoreTableLog> logger, Tracer tracer, ICloudEventPublisher cloudEventPublisher, ICloudEventSource cloudEventSource, KeyspaceId keyspaceId, TableType type, string prefix)
	{
		_filesystemTableLog = ActivatorUtilities.CreateInstance<FilesystemDataStoreTableLog>(provider, keyspaceId, type, prefix);

		_settings = settings;
		_redisConnection = redisConnection;
		_logger = logger;
		_tracer = tracer;
		_cloudEventPublisher = cloudEventPublisher;
		_cloudEventSource = cloudEventSource;
		Keyspace = keyspaceId;
		Type = type;
		Prefix = prefix;

		_cloudEventSource.OnNewDataStoreSegmentId += OnNewSegmentId;
	}

	public void Dispose()
	{
		Dispose(true);
		GC.SuppressFinalize(this);
	}

	protected virtual void Dispose(bool disposing)
	{
		if (disposing)
		{
			_cloudEventSource.OnNewDataStoreSegmentId -= OnNewSegmentId;
			_filesystemTableLog.Dispose();
			_flushGate.Dispose();
		}
	}

	private void OnNewSegmentId(DataStoreNewSegmentIdMessage obj)
	{
		if (obj.KeyspaceId.Equals(Keyspace) && obj.Type.Equals(Type) && obj.Prefix.Equals(Prefix, StringComparison.OrdinalIgnoreCase))
		{
			_currentSegmentId = obj.NewSegmentId;
			_filesystemTableLog.SegmentId = obj.NewSegmentId;
		}
	}

	public async Task InsertAsync(DataStorePartitionKey key, byte[] data, CancellationToken cancellationToken = default)
	{
		IDatabase db = _redisConnection.GetDatabase();

		_currentSegmentId ??= await AllocateSegmentIdAsync();
		HashEntry[] entries = [new HashEntry(key.ToByteArray(), data)];

		await QueryRedisWithRetriesAsync(async () =>
		{
			// we assume something will flush this hashset into S3 within 30 minutes thus a longer TTL then normal but still a TTL
			RedisKey hashSetKey = BuildRedisKeyForSegment(Keyspace, Type, Prefix, _currentSegmentId.Value);
			// This is not technically the feature we need but its the closest one StackExchange has to the version that adds HSETEX
			bool supportsCombinedHashSetExpiry = false;
			try
			{
				supportsCombinedHashSetExpiry = new RedisFeatures(_redisConnection.GetServers().First().Version).SetWithValueCheck;
			}
			catch (Exception)
			{
				// if we fail to determine which version is being used we revert to the most commonly supported but less efficient options
			}
			
			if (supportsCombinedHashSetExpiry)
			{
				await db.HashFieldSetAndSetExpiryAsync(hashSetKey, entries, expiry: TimeSpan.FromMinutes(30));
			}
			else
			{
				// avoid using HSETEX as this is only available in redis 8+ or valkey 9+
				const string InsertWithExpiryScript = """
					redis.call('HSET', KEYS[1], ARGV[1], ARGV[2])
					return redis.call('EXPIRE', KEYS[1], ARGV[3])
					""";
				// Keep flush deletion from separating the pending write and its expiry acknowledgement.
				if ((long)await db.ScriptEvaluateAsync(InsertWithExpiryScript, [hashSetKey], [key.ToByteArray(), data, 30 * 60]) != 1)
				{
					throw new RedisException("Pending DataStore segment disappeared before expiry acknowledgement.");
				}
			}

			// Publish recent state only after the pending segment and its expiry are acknowledged. Merge retries
			// may use this state to suppress an append before writing a source-segment receipt.
			await db.StringSetAsync(BuildRedisKey(Keyspace, Type, Prefix, key), data, expiry: TimeSpan.FromSeconds(_settings.CurrentValue.PendingValueTTLSeconds));
		});
	}

	public async Task<byte[]?> ReadRecentValueAsync(DataStorePartitionKey key)
	{
		IDatabase db = _redisConnection.GetDatabase();
		RedisValue value = await db.StringGetAsync(BuildRedisKey(Keyspace, Type, Prefix, key));

		if (!value.HasValue)
		{
			return null;
		}

		return value;
	}

	public async Task FlushAsync()
	{
		await _flushGate.WaitAsync();
		try
		{
			await FlushCoreAsync();
		}
		finally
		{
			_flushGate.Release();
		}
	}

	private async Task FlushCoreAsync()
	{
		// no segment currently being written
		if (_currentSegmentId == null)
		{
			return;
		}

		DataStoreSegmentId oldSegmentId = _currentSegmentId.Value;
		using IDisposable protection = _filesystemTableLog.ProtectSegment(oldSegmentId);
		IDatabase db = _redisConnection.GetDatabase();

		RedisKey lockKey = BuildRedisKeyForSegmentFlushLock(Keyspace, Type, Prefix, oldSegmentId);
		string identity = System.Net.Dns.GetHostName();
		bool lockAcquired = false;

		bool segmentWasWritten = false;
		try
		{
			double lockDurationMinutes = 2.0;
			// we hold the lock for 2 minutes, thus assume that this flush always is faster than that. we should extend the lock if that isn't the case
			lockAcquired = await db.LockTakeAsync(lockKey, identity, TimeSpan.FromMinutes(lockDurationMinutes));
			if (!lockAcquired)
			{
				// something else is processing this segment
				return;
			}

			DateTime lockedAcquiredAt = DateTime.Now;

			// we allocate the new segment id so that any write that happens goes to this new segment before we start flushing
			DataStoreSegmentId newSegmentId = await AllocateSegmentIdAsync(force: true);
			_currentSegmentId = newSegmentId;

			{
				// we wait a while to make sure any write that needed to happen has happened
				await Task.Delay(TimeSpan.FromMilliseconds(100));

				using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.flush_segment").SetAttribute("resource.name", oldSegmentId.ToString()).
					SetAttribute("keyspace", Keyspace.ToString()).SetAttribute("type", Type.ToString()).SetAttribute("prefix", Prefix);

				_logger.LogDebug("Attempting to move segment {SegmentId} from Redis to Object Store for Keyspace {Type} {Keyspace} {Prefix}", oldSegmentId, Type, Keyspace, Prefix);
				DirectoryInfo baseDirectory = _filesystemTableLog.GetStateDirectory();
				using FilesystemTableWriter tempTableLog = new FilesystemTableWriter(baseDirectory, oldSegmentId);

				bool tableItemFound = false;
				// Read all the redis values and insert them into the filesystem log
				await foreach (HashEntry v in db.HashScanAsync(BuildRedisKeyForSegment(Keyspace, Type, Prefix, oldSegmentId)))
				{
					if (!v.Name.HasValue)
					{
						continue;
					}
					if (!v.Value.HasValue)
					{
						continue;
					}

					DataStorePartitionKey key = new DataStorePartitionKey((byte[])v.Name!);
					byte[] data = v.Value!;
					tempTableLog.Insert(key, data, forceFlush: false);

					tableItemFound = true;
				}

				if (tableItemFound)
				{
					_logger.LogInformation("Moving segment {SegmentId} from Redis to Object Store for Keyspace {Type} {Keyspace} {Prefix}", oldSegmentId, Type, Keyspace, Prefix);
					tempTableLog.Flush();

					await _filesystemTableLog.UploadLogSegmentAsync(oldSegmentId, cancellationToken: CancellationToken.None);

					segmentWasWritten = true;
				}

				// we have finished processing this segment so we can delete it
				await db.KeyDeleteAsync(BuildRedisKeyForSegment(Keyspace, Type, Prefix, oldSegmentId));

				if (DateTime.Now - lockedAcquiredAt > TimeSpan.FromMinutes(lockDurationMinutes))
				{
					_logger.LogWarning("Redis lock was held for more then the lock expire duration of {Duration} minutes. Increase the lock duration.", lockDurationMinutes);
				}
			}
		}
		finally
		{
			if (lockAcquired)
			{
				await db.LockReleaseAsync(lockKey, identity);
			}
		}

		if (segmentWasWritten)
		{
			// publish that the segment is now flushed and ready to be consumed
			await _cloudEventPublisher.PublishMessageAsync(new DataStoreNewSegmentMessage(Keyspace, Type, Prefix, oldSegmentId));
			await ShortenUploadedValueTTLsAsync(oldSegmentId);
		}
	}

	private async Task ShortenUploadedValueTTLsAsync(DataStoreSegmentId segmentId)
	{
		if (!_settings.CurrentValue.RedisValueTTLReductionEnabled)
		{
			return;
		}

		// Keep newer writes, missing keys and existing shorter expiries intact. All checks and the expiry
		// change are atomic and operate on one key, including on Redis clusters.
		const string ShortenTTLScript = """
			if redis.call('TYPE', KEYS[1]).ok ~= 'string' then return 0 end
			local ttl = redis.call('PTTL', KEYS[1])
			if ttl <= tonumber(ARGV[2]) then return 0 end
			if redis.call('GET', KEYS[1]) ~= ARGV[1] then return 0 end
			return redis.call('PEXPIRE', KEYS[1], ARGV[2])
			""";
		try
		{
			string path = Path.Combine(_filesystemTableLog.GetStateDirectory().FullName, segmentId + ".bulk");
			await using FileStream stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete, 1, FileOptions.Asynchronous | FileOptions.SequentialScan);
			await using DataStoreObjectStreamReader reader = new DataStoreObjectStreamReader(stream, FilesystemDataStoreTableLog.MaxObjectSize * 2, Keyspace, Type, Prefix, segmentId);
			IDatabase db = _redisConnection.GetDatabase();
			List<Task<RedisResult>> batch = new List<Task<RedisResult>>(32);
			try
			{
				await foreach ((DataStorePartitionKey key, byte[] payload) in reader.GetObjectBuffersAsync(CancellationToken.None))
				{
					if (!_settings.CurrentValue.RedisValueTTLReductionEnabled)
					{
						break;
					}
					batch.Add(db.ScriptEvaluateAsync(ShortenTTLScript, [BuildRedisKey(Keyspace, Type, Prefix, key)], [payload, 5 * 60 * 1000]));
					if (batch.Count == 32)
					{
						await Task.WhenAll(batch);
						batch.Clear();
					}
				}
			}
			finally
			{
				await Task.WhenAll(batch);
			}
		}
		catch (Exception exception)
		{
			// Expiry reduction is optional maintenance; it must not fail an already successful flush.
			_logger.LogWarning(exception, "Could not shorten Redis value TTLs after flushing {Type} {Keyspace} {Prefix} segment {SegmentId}", Type, Keyspace, Prefix, segmentId);
		}
	}

	private async Task<DataStoreSegmentId> AllocateSegmentIdAsync(bool force = false)
	{
		IDatabase db = _redisConnection.GetDatabase();
		DataStoreSegmentId foundSegmentId;
		bool newSegmentAllocated;
		TimeSpan segmentIdTTL = TimeSpan.FromMinutes(15);

		RedisKey redisKey = BuildRedisKeyForCurrentSegment(Keyspace, Type, Prefix);
		if (force)
		{
			// force is set - we just overwrite whatever segment is in use
			DataStoreSegmentId newSegmentId = DataStoreSegmentId.NewId();
			await db.StringSetAsync(redisKey, newSegmentId.ToString(), expiry: segmentIdTTL);
			foundSegmentId = newSegmentId;
			newSegmentAllocated = true;
		}
		else
		{
			// Claim a missing key together with its expiry without overwriting another allocator or rotation.
			const string GetOrCreateSegmentScript = """
				local current = redis.call('GET', KEYS[1])
				if current then
					return {current, 0}
				end
				redis.call('SET', KEYS[1], ARGV[1], 'PX', ARGV[2])
				return {ARGV[1], 1}
				""";

			RedisResult[] result = (RedisResult[])(await db.ScriptEvaluateAsync(GetOrCreateSegmentScript,
				[redisKey], [DataStoreSegmentId.NewId().ToString(), (long)segmentIdTTL.TotalMilliseconds]))!;
			foundSegmentId = DataStoreSegmentId.Parse((string)result[0]!);
			newSegmentAllocated = (int)result[1] == 1;
		}

		if (newSegmentAllocated)
		{
			// publish the new segment id so that any new writes start happening against this new segment
			DataStoreNewSegmentIdMessage message = new DataStoreNewSegmentIdMessage(Keyspace, Type, Prefix, foundSegmentId);
			await _cloudEventPublisher.PublishMessageAsync(message);
		}

		return foundSegmentId;
	}

	public Task DownloadLogSegmentAsync(DataStoreSegmentId segmentId, CancellationToken cancellationToken)
	{
		return _filesystemTableLog.DownloadLogSegmentAsync(segmentId, cancellationToken);
	}

	public async Task DropPartitionAsync(CancellationToken cancellationToken)
	{
		IDatabase db = _redisConnection.GetDatabase();

		// loop over all recent values in redis and delete them so that any subsequent request does not find them
		StringBuilder sb = new StringBuilder(128);
		sb.Append("v.");
		sb.Append(Type);
		sb.Append('.');
		sb.Append(Keyspace);
		sb.Append('.');
		sb.Append(Prefix);
		sb.Append('.');
		sb.Append('*');

		// we assume each server are redundant copies of each other
		IServer server = _redisConnection.GetServers().First();
		await foreach (RedisKey key in server.KeysAsync(db.Database, new RedisValue(sb.ToString())).WithCancellation(cancellationToken))
		{
			// drop all recent values for this key
			await db.KeyDeleteAsync(key);
		}

		await _filesystemTableLog.DropPartitionAsync(cancellationToken);
	}

	public Task ReconcileLogEntriesAsync(bool allowUploads = true, CancellationToken cancellationToken = default)
	{
		return _filesystemTableLog.ReconcileLogEntriesAsync(allowUploads: false, cancellationToken);
	}

	public IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> GetEntriesAsync(DataStoreSegmentId? startSegment = null, Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null, CancellationToken cancellationToken = default)
	{
		return _filesystemTableLog.GetEntriesAsync(startSegment, onSegmentSkipped, cancellationToken);
	}

	Task IDataStoreHydrationSource.ReplayPayloadsAsync(DataStorePayloadSink sink, DataStoreSegmentId? startSegment,
		Action<DataStoreSegmentId, Exception>? onSegmentSkipped, CancellationToken cancellationToken)
		=> _filesystemTableLog.ReplayPayloadsAsync(sink, startSegment, onSegmentSkipped, cancellationToken);

	public Task<int> RunGarbageCollectionAsync(CancellationToken cancellationToken)
	{
		return _filesystemTableLog.RunGarbageCollectionAsync(cancellationToken);
	}

	private static RedisKey BuildRedisKey(KeyspaceId keyspace, TableType type, string prefix, DataStorePartitionKey key)
	{
		StringBuilder sb = new StringBuilder(128);
		sb.Append("v.");
		sb.Append(type);
		sb.Append('.');
		sb.Append(keyspace);
		sb.Append('.');
		sb.Append(prefix);
		sb.Append('.');
		sb.Append(key);

		return sb.ToString();
	}

	private static RedisKey BuildRedisKeyForSegment(KeyspaceId keyspace, TableType type, string prefix, DataStoreSegmentId currentSegmentId)
	{
		StringBuilder sb = new StringBuilder(128);
		sb.Append("s.");
		sb.Append(type);
		sb.Append('.');
		sb.Append(keyspace);
		sb.Append('.');
		sb.Append(prefix);
		sb.Append('.');
		sb.Append(currentSegmentId);

		return sb.ToString();
	}

	private static RedisKey BuildRedisKeyForCurrentSegment(KeyspaceId keyspace, TableType type, string prefix)
	{
		StringBuilder sb = new StringBuilder(128);
		sb.Append("current.");
		sb.Append(type);
		sb.Append('.');
		sb.Append(keyspace);
		sb.Append('.');
		sb.Append(prefix);

		return sb.ToString();
	}

	private static RedisKey BuildRedisKeyForSegmentFlushLock(KeyspaceId keyspace, TableType type, string prefix, DataStoreSegmentId segmentId)
	{
		StringBuilder sb = new StringBuilder(128);
		sb.Append("flush.");
		sb.Append(type);
		sb.Append('.');
		sb.Append(keyspace);
		sb.Append('.');
		sb.Append(prefix);
		sb.Append('.');
		sb.Append(segmentId);
		return sb.ToString();
	}
	private static async Task QueryRedisWithRetriesAsync(Func<Task> action)
	{
		const int MaxRetries = 3;
		Exception? lastException = null;
		for (int i = 0; i < MaxRetries; i++)
		{
			lastException = null;
			try
			{
				await action();
				break;
			}
			catch (RedisTimeoutException e)
			{
				// we retry on timeouts
				lastException = e;
			}
			catch (RedisException e)
			{
				// unknown exception so we just give up without any more retries
				lastException = e;
				break;
			}
		}

		if (lastException != null)
		{
			throw new RemoteServiceException("Exception raised from redis", lastException);
		}
	}

	public TableType Type { get; }
	public KeyspaceId Keyspace { get; }
	public string Prefix { get; }
	public bool ReadRecentValueSupported { get; } = true;
}
