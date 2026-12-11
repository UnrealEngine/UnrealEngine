// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	private static readonly TimeSpan s_segmentWriteLifetime = TimeSpan.FromMinutes(15);
	// Guards the cached ID and its revision; acquired after _flushGate and before filesystem retention.
	private readonly object _segmentIdLock = new();
	private DataStoreSegmentId? _currentSegmentId;
	private long _currentSegmentIdRevision;
	// Accessed under _flushGate; survives failed flushes, but not process loss after rotation.
	private DataStoreSegmentId? _pendingFlushSegmentId;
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
			// Announcements can arrive after a later rotation; Redis remains authoritative.
			InvalidateCurrentSegmentId();
		}
	}

	private (DataStoreSegmentId? SegmentId, long Revision) CurrentSegmentState
	{
		get
		{
			lock (_segmentIdLock)
			{
				return (_currentSegmentId, _currentSegmentIdRevision);
			}
		}
	}

	private void InvalidateCurrentSegmentId()
	{
		lock (_segmentIdLock)
		{
			_currentSegmentId = null;
			_currentSegmentIdRevision++;
		}
	}

	private void UpdateCurrentSegmentId(long expectedRevision, DataStoreSegmentId segmentId)
	{
		lock (_segmentIdLock)
		{
			// An intervening invalidation also matters when the cached ID was already null.
			if (_currentSegmentIdRevision == expectedRevision)
			{
				_currentSegmentId = segmentId;
				_currentSegmentIdRevision++;
				_filesystemTableLog.SegmentId = segmentId;
			}
		}
	}

	private async ValueTask<DataStoreSegmentId> GetCurrentSegmentIdAsync()
	{
		while (true)
		{
			DataStoreSegmentId? segmentId = CurrentSegmentState.SegmentId;
			if (segmentId.HasValue)
			{
				return segmentId.Value;
			}
			await AllocateSegmentIdAsync();
		}
	}

	public async Task InsertAsync(DataStorePartitionKey key, byte[] data, CancellationToken cancellationToken = default)
	{
		IDatabase db = _redisConnection.GetDatabase();

		DataStoreSegmentId currentSegmentId = await GetCurrentSegmentIdAsync();
		// Segment timestamps bound replication eligibility, including the first write after a long idle period.
		if (DateTimeOffset.UtcNow - currentSegmentId.AsTimeOffset() > s_segmentWriteLifetime)
		{
			await FlushAsync();
		}
		await QueryRedisWithRetriesAsync(async () =>
		{
			// we assume something will flush this hashset into S3 within 30 minutes thus a longer TTL then normal but still a TTL
			DataStoreSegmentId segmentId = await GetCurrentSegmentIdAsync();
			RedisKey hashSetKey = BuildRedisKeyForSegment(Keyspace, Type, Prefix, segmentId);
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
				// An inherited hash expiry must not delete later writes before their field expiry.
				const string InsertWithFieldExpiryScript = """
					local written = redis.call('HSETEX', KEYS[1], 'EX', ARGV[3], 'FIELDS', 1, ARGV[1], ARGV[2])
					redis.call('EXPIRE', KEYS[1], ARGV[3], 'XX')
					return written
					""";
				await db.ScriptEvaluateAsync(InsertWithFieldExpiryScript, [hashSetKey], [key.ToByteArray(), data, 30 * 60]);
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

	private async Task<DataStoreSegmentId?> GetPendingSegmentForFlushAsync(IDatabase db)
	{
		// A replacement may have hydrated the partition without writing or receiving its allocation event.
		// Expiring pointers can coexist during rollout; preserve discovery until the pending segment is flushed.
		const string ReadCurrentSegmentScript = """
			local current = redis.call('GET', KEYS[1])
			if current then redis.call('PERSIST', KEYS[1]) end
			return current
			""";
		(DataStoreSegmentId? cachedSegmentId, long revision) = CurrentSegmentState;
		DataStoreSegmentId? pendingSegmentId = cachedSegmentId;
		RedisValue current = (RedisValue)await db.ScriptEvaluateAsync(ReadCurrentSegmentScript, [BuildRedisKeyForCurrentSegment(Keyspace, Type, Prefix)]);
		if (pendingSegmentId.HasValue && current.HasValue && current.ToString() != pendingSegmentId.Value.ToString()
			&& !await db.KeyExistsAsync(BuildRedisKeyForSegment(Keyspace, Type, Prefix, pendingSegmentId.Value)))
		{
			// A missed notification can leave the local ID pointing at an already completed segment.
			pendingSegmentId = null;
		}
		bool recovered = pendingSegmentId == null;
		if (current.HasValue)
		{
			DataStoreSegmentId currentSegmentId = DataStoreSegmentId.Parse(current.ToString());
			UpdateCurrentSegmentId(revision, currentSegmentId);
			pendingSegmentId ??= currentSegmentId;
		}
		if (pendingSegmentId == null)
		{
			return null;
		}

		DataStoreSegmentId oldSegmentId = pendingSegmentId.Value;
		long pendingEntries = await db.HashLengthAsync(BuildRedisKeyForSegment(Keyspace, Type, Prefix, oldSegmentId));
		if (pendingEntries == 0)
		{
			// Aged empty segments still need the normal rotation and drain: an insert may be in flight.
			return DateTimeOffset.UtcNow - oldSegmentId.AsTimeOffset() > s_segmentWriteLifetime ? oldSegmentId : null;
		}
		if (!current.HasValue)
		{
			_logger.LogError("Redis current pointer is missing for pending DataStore segment {SegmentId} with {PendingEntries} entries in {Type} {Keyspace} {Prefix}; attempting recovery during flush", oldSegmentId, pendingEntries, Type, Keyspace, Prefix);
		}
		if (recovered)
		{
			_logger.LogInformation("Recovered Redis DataStore segment {SegmentId} for flush of {Type} {Keyspace} {Prefix}: {PendingEntries} pending entries", oldSegmentId, Type, Keyspace, Prefix, pendingEntries);
		}
		return oldSegmentId;
	}

	private async Task FlushCoreAsync()
	{
		IDatabase db = _redisConnection.GetDatabase();
		_pendingFlushSegmentId ??= await GetPendingSegmentForFlushAsync(db);
		if (_pendingFlushSegmentId == null)
		{
			return;
		}
		DataStoreSegmentId oldSegmentId = _pendingFlushSegmentId.Value;
		using IDisposable protection = _filesystemTableLog.ProtectSegment(oldSegmentId);

		RedisKey lockKey = BuildRedisKeyForSegmentFlushLock(Keyspace, Type, Prefix, oldSegmentId);
		string identity = System.Net.Dns.GetHostName();
		bool lockAcquired = false;

		bool segmentWasWritten = false;
		DataStoreSegmentId? newSegmentId = null;
		long entryCount = 0;
		string stage = "lock";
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
			stage = "rotate";
			newSegmentId = await AllocateSegmentIdAsync(oldSegmentId);
			_logger.LogDebug("Flushing Redis DataStore segment {SegmentId} with current segment {NextSegmentId} for {Type} {Keyspace} {Prefix}", oldSegmentId, newSegmentId, Type, Keyspace, Prefix);

			{
				// we wait a while to make sure any write that needed to happen has happened
				await Task.Delay(TimeSpan.FromMilliseconds(100));

				using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.flush_segment").SetAttribute("resource.name", oldSegmentId.ToString()).
					SetAttribute("keyspace", Keyspace.ToString()).SetAttribute("type", Type.ToString()).SetAttribute("prefix", Prefix);

				_logger.LogDebug("Attempting to move segment {SegmentId} from Redis to Object Store for Keyspace {Type} {Keyspace} {Prefix}", oldSegmentId, Type, Keyspace, Prefix);
				stage = "materialize";
				async IAsyncEnumerable<(DataStorePartitionKey, byte[])> ReadPendingEntriesAsync()
				{
					await foreach (HashEntry entry in db.HashScanAsync(BuildRedisKeyForSegment(Keyspace, Type, Prefix, oldSegmentId)))
					{
						// Empty payloads are deletion markers and must survive durable replay.
						if (!entry.Name.HasValue || entry.Value.IsNull)
						{
							continue;
						}
						entryCount++;
						yield return (new DataStorePartitionKey((byte[])entry.Name!), (byte[])entry.Value!);
					}
				}
				bool tableItemFound = await _filesystemTableLog.WriteStagedSegmentAsync(oldSegmentId, ReadPendingEntriesAsync(), CancellationToken.None);

				if (tableItemFound)
				{
					_logger.LogInformation("Moving segment {SegmentId} from Redis to Object Store for Keyspace {Type} {Keyspace} {Prefix}: {EntryCount} entries, current segment {NextSegmentId}", oldSegmentId, Type, Keyspace, Prefix, entryCount, newSegmentId);
					stage = "upload";
					await UploadSegmentWithRetriesAsync(oldSegmentId);

					segmentWasWritten = true;
					_logger.LogInformation("Uploaded Redis DataStore segment {SegmentId} for {Type} {Keyspace} {Prefix}: {EntryCount} entries, current segment {NextSegmentId}", oldSegmentId, Type, Keyspace, Prefix, entryCount, newSegmentId);
				}

				if (segmentWasWritten)
				{
					stage = "announce_upload";
					await _cloudEventPublisher.PublishMessageAsync(new DataStoreNewSegmentMessage(Keyspace, Type, Prefix, oldSegmentId));
				}

				// Keep the pending payload available until both upload and announcement can be retried.
				stage = "delete_pending";
				await db.KeyDeleteAsync(BuildRedisKeyForSegment(Keyspace, Type, Prefix, oldSegmentId));
				_pendingFlushSegmentId = null;

				if (DateTime.Now - lockedAcquiredAt > TimeSpan.FromMinutes(lockDurationMinutes))
				{
					_logger.LogWarning("Redis lock was held for more then the lock expire duration of {Duration} minutes. Increase the lock duration.", lockDurationMinutes);
				}
			}
		}
		catch (Exception exception)
		{
			if (stage == "rotate")
			{
				try
				{
					await RenewPendingSegmentExpiryAsync(db, oldSegmentId);
				}
				catch (Exception renewalException)
				{
					_logger.LogError(renewalException, "Could not renew pending Redis DataStore segment {SegmentId} after rotation failed for {Type} {Keyspace} {Prefix}", oldSegmentId, Type, Keyspace, Prefix);
				}
			}
			_logger.LogError(exception, "Redis DataStore segment flush failed at {Stage} for {SegmentId} in {Type} {Keyspace} {Prefix}: {EntryCount} entries read, current segment {NextSegmentId}, uploaded {Uploaded}", stage, oldSegmentId, Type, Keyspace, Prefix, entryCount, newSegmentId, segmentWasWritten);
			throw;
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
			await ShortenUploadedValueTTLsAsync(oldSegmentId);
		}
	}

	private async Task RenewPendingSegmentExpiryAsync(IDatabase db, DataStoreSegmentId segmentId)
	{
		RedisKey key = BuildRedisKeyForSegment(Keyspace, Type, Prefix, segmentId);
		TimeSpan expiry = TimeSpan.FromMinutes(30);
		// Match InsertAsync: newer servers expire individual fields, independently of the hash key.
		bool supportsFieldExpiry = new RedisFeatures(_redisConnection.GetServers().First().Version).SetWithValueCheck;
		// Do not give a field-expiring hash a key expiry that could truncate later writes' lifetimes.
		await db.KeyExpireAsync(key, expiry, supportsFieldExpiry ? ExpireWhen.HasExpiry : ExpireWhen.Always);
		if (!supportsFieldExpiry)
		{
			return;
		}
		// Bound command size and memory while leaving payloads untouched during concurrent writes.
		const int BatchSize = 128;
		List<RedisValue> fields = new(BatchSize);
		await foreach (RedisValue field in db.HashScanNoValuesAsync(key, pageSize: BatchSize))
		{
			fields.Add(field);
			if (fields.Count == BatchSize)
			{
				await db.HashFieldExpireAsync(key, fields.ToArray(), expiry, ExpireWhen.GreaterThanCurrentExpiry);
				fields.Clear();
			}
		}
		if (fields.Count > 0)
		{
			await db.HashFieldExpireAsync(key, fields.ToArray(), expiry, ExpireWhen.GreaterThanCurrentExpiry);
		}
	}

	private async Task UploadSegmentWithRetriesAsync(DataStoreSegmentId segmentId)
	{
		const int MaxAttempts = 3;
		for (int attempt = 1; ; attempt++)
		{
			try
			{
				await _filesystemTableLog.UploadLogSegmentAsync(segmentId, CancellationToken.None);
				return;
			}
			catch (Exception exception) when (exception is not OperationCanceledException && attempt < MaxAttempts)
			{
				_logger.LogWarning(exception, "Retrying upload of Redis DataStore segment {SegmentId} for {Type} {Keyspace} {Prefix} after attempt {Attempt}", segmentId, Type, Keyspace, Prefix, attempt);
				await Task.Delay(TimeSpan.FromSeconds(attempt));
			}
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

	private async Task<DataStoreSegmentId> AllocateSegmentIdAsync(DataStoreSegmentId? previousSegmentId = null)
	{
		IDatabase db = _redisConnection.GetDatabase();
		long revision = CurrentSegmentState.Revision;
		RedisKey redisKey = BuildRedisKeyForCurrentSegment(Keyspace, Type, Prefix);
		(DataStoreSegmentId foundSegmentId, bool newSegmentAllocated) = await GetOrRotateSegmentAsync(db, redisKey,
			DataStoreSegmentId.NewId(), previousSegmentId);

		if (newSegmentAllocated)
		{
			_logger.LogInformation("Allocated Redis DataStore segment {SegmentId} for {Type} {Keyspace} {Prefix}, previous segment {PreviousSegmentId}", foundSegmentId, Type, Keyspace, Prefix, previousSegmentId);
		}
		// A previous rotation may have committed before its announcement failed.
		if (newSegmentAllocated || previousSegmentId.HasValue)
		{
			// publish the new segment id so that any new writes start happening against this new segment
			DataStoreNewSegmentIdMessage message = new DataStoreNewSegmentIdMessage(Keyspace, Type, Prefix, foundSegmentId);
			await _cloudEventPublisher.PublishMessageAsync(message);
		}

		UpdateCurrentSegmentId(revision, foundSegmentId);
		return foundSegmentId;
	}

	internal static async Task<(DataStoreSegmentId SegmentId, bool Allocated)> GetOrRotateSegmentAsync(
		IDatabase db, RedisKey redisKey, DataStoreSegmentId candidate, DataStoreSegmentId? previousSegmentId)
	{
		// Compare only the fixed-width timestamp prefix; serial/run ordering within one second is unrestricted.
		// Normalize legacy IDs for timestamp comparison and expected-predecessor equality without Lua numeric rounding.
		const string GetOrRotateSegmentScript = """
			local function canonical(id)
				if #id == 24 then id = '00000000' .. id end
				return string.lower(id)
			end
			local current = redis.call('GET', KEYS[1])
			local previous = canonical(ARGV[2])
			if current and (previous == '' or canonical(current) ~= previous) then
				redis.call('PERSIST', KEYS[1])
				return {current, 0}
			end
			local candidate = canonical(ARGV[1])
			if previous ~= '' and (candidate == previous or string.sub(candidate, 1, 16) < string.sub(previous, 1, 16)) then
				return {current or ARGV[2], -1}
			end
			redis.call('SET', KEYS[1], ARGV[1])
			return {ARGV[1], 1}
			""";
		RedisResult[] result = (RedisResult[])(await db.ScriptEvaluateAsync(GetOrRotateSegmentScript,
			[redisKey], [candidate.ToString(), previousSegmentId?.ToString() ?? String.Empty]))!;
		if ((int)result[1] == -1)
		{
			// Returning the predecessor as an adopted segment would allow the flush to drain its active segment.
			throw new InvalidOperationException($"Cannot rotate DataStore segment {previousSegmentId} to {candidate}: the candidate has an earlier timestamp or repeats the same ID.");
		}
		return (DataStoreSegmentId.Parse((string)result[0]!), (int)result[1] == 1);
	}

	public Task DownloadLogSegmentAsync(DataStoreSegmentId segmentId, CancellationToken cancellationToken)
	{
		return _filesystemTableLog.DownloadLogSegmentAsync(segmentId, cancellationToken);
	}

	public async Task DropPartitionAsync(CancellationToken cancellationToken)
	{
		await _flushGate.WaitAsync(cancellationToken);
		try
		{
			IDatabase db = _redisConnection.GetDatabase();
			foreach (IServer server in _redisConnection.GetServers().Where(server => !server.IsReplica))
			{
				foreach (string keyPrefix in new[] { "v", "s" })
				{
					string partitionKeyPrefix = $"{keyPrefix}.{Type}.{Keyspace}.{Prefix}.";
					await foreach (RedisKey key in server.KeysAsync(db.Database, partitionKeyPrefix + "*").WithCancellation(cancellationToken))
					{
						// IDs contain no dots; the glob also matches longer partition prefixes.
						string keyText = key.ToString();
						if (keyText.StartsWith(partitionKeyPrefix, StringComparison.Ordinal) && keyText.LastIndexOf('.') == partitionKeyPrefix.Length - 1)
						{
							await db.KeyDeleteAsync(key);
						}
					}
				}
			}
			await db.KeyDeleteAsync(BuildRedisKeyForCurrentSegment(Keyspace, Type, Prefix));
			InvalidateCurrentSegmentId();
			_pendingFlushSegmentId = null;
			await _filesystemTableLog.DropPartitionAsync(cancellationToken);
		}
		finally
		{
			_flushGate.Release();
		}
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
