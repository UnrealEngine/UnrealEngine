// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Storage;
using EpicGames.Redis;
using HordeServer.Server;
using MongoDB.Bson;
using StackExchange.Redis;

namespace HordeServer.Storage
{
	public sealed partial class StorageService
	{
		internal enum GcRepairAdmissionThrottle
		{
			None,
			Queue,
			TotalRate,
			Capacity,
		}

		internal sealed record GcRepairAdmissionResult(
			bool Throttled,
			GcRepairAdmissionThrottle Throttle,
			TimeSpan RetryAfter,
			long QueueDepth);

		const string PublishGcChecksScript = """
			if redis.call('EXISTS', KEYS[1]) == 0 then
				local seed = tonumber(ARGV[1])
				local latest = redis.call('ZREVRANGE', KEYS[2], 0, 0, 'WITHSCORES')
				if #latest > 0 then
					seed = math.max(seed, tonumber(latest[2]))
				end
				redis.call('SET', KEYS[1], string.format('%.0f', seed))
			end
			local score = redis.call('INCR', KEYS[1])

			local added = 0
			local entries = {}
			for index = 2, #ARGV do
				entries[#entries + 1] = score
				entries[#entries + 1] = ARGV[index]
				if #entries == 1024 or index == #ARGV then
					added = added + redis.call('ZADD', KEYS[2], unpack(entries))
					entries = {}
				end
			end
			return { score, added }
			""";

		const string AdmitGcRepairCandidatesScript = """
			local queueKeyType = redis.call('TYPE', KEYS[2]).ok
			if queueKeyType ~= 'none' and queueKeyType ~= 'zset' then
				return redis.error_reply('GC queue key has an invalid type')
			end

			local queueDepth = redis.call('ZCARD', KEYS[2])
			local newMembers = {}
			for index = 5, #ARGV do
				if not redis.call('ZSCORE', KEYS[2], ARGV[index]) then
					newMembers[#newMembers + 1] = ARGV[index]
				end
			end

			local newCount = #newMembers
			if newCount == 0 then
				return { 0, queueDepth, 0, 0, 0 }
			end

			local queueCeiling = tonumber(ARGV[2])
			if queueDepth + newCount > queueCeiling then
				return { 1, queueDepth, 1000, 1 }
			end

			local totalRate = tonumber(ARGV[3])
			local totalCapacity = tonumber(ARGV[4])
			if totalRate <= 0 or newCount > totalCapacity then
				return { 1, queueDepth, 1000, 4 }
			end

			local scoreKeyType = redis.call('TYPE', KEYS[1]).ok
			if scoreKeyType ~= 'none' and scoreKeyType ~= 'string' then
				return redis.error_reply('GC generation key has an invalid type')
			end
			local totalBucketType = redis.call('TYPE', KEYS[3]).ok
			if totalBucketType ~= 'none' and totalBucketType ~= 'hash' then
				return redis.error_reply('GC repair total admission bucket has an invalid type')
			end

			local redisTime = redis.call('TIME')
			local nowMilliseconds = tonumber(redisTime[1]) * 1000 + math.floor(tonumber(redisTime[2]) / 1000)
			local function available_tokens(key, rate, capacity)
				local capacityUnits = capacity * 1000
				local bucket = redis.call('HMGET', key, 'tokens', 'timestamp')
				if bucket[1] or bucket[2] then
					if not bucket[1] or not bucket[2] or not tonumber(bucket[1]) or not tonumber(bucket[2]) then
						return redis.error_reply('GC repair admission bucket has invalid state')
					end
					local elapsedMilliseconds = math.max(0, nowMilliseconds - tonumber(bucket[2]))
					return math.min(capacityUnits, tonumber(bucket[1]) + math.floor(elapsedMilliseconds * rate))
				end
				return capacityUnits
			end

			local required = newCount * 1000
			local totalAvailable = available_tokens(KEYS[3], totalRate, totalCapacity)
			if type(totalAvailable) ~= 'number' then
				return totalAvailable
			end
			if totalAvailable < required then
				return { 1, queueDepth, math.max(1, math.ceil((required - totalAvailable) / totalRate)), 2 }
			end

			if redis.call('EXISTS', KEYS[1]) == 0 then
				local seed = tonumber(ARGV[1])
				local latest = redis.call('ZREVRANGE', KEYS[2], 0, 0, 'WITHSCORES')
				if #latest > 0 then
					seed = math.max(seed, tonumber(latest[2]))
				end
				redis.call('SET', KEYS[1], string.format('%.0f', seed))
			end
			local score = redis.call('INCR', KEYS[1])

			-- Allocate the generation before consuming tokens: INCR may reject an invalid counter.
			local totalTtl = math.max(3600000, math.ceil(totalCapacity * 1000 / totalRate) + 60000)
			redis.call('HSET', KEYS[3],
				'tokens', string.format('%.0f', totalAvailable - required),
				'timestamp', string.format('%.0f', nowMilliseconds))
			redis.call('PEXPIRE', KEYS[3], totalTtl)

			local entries = {}
			for index = 1, #newMembers do
				entries[#entries + 1] = score
				entries[#entries + 1] = newMembers[index]
				if #entries == 1024 or index == #newMembers then
					redis.call('ZADD', KEYS[2], 'NX', unpack(entries))
					entries = {}
				end
			end

			return { 0, queueDepth + newCount, 0, 0, newCount }
			""";

		const string RemoveGcCheckScript = """
			local score = redis.call('ZSCORE', KEYS[1], ARGV[1])
			if score and tonumber(score) == tonumber(ARGV[2]) then
				return redis.call('ZREM', KEYS[1], ARGV[1])
			end
			return 0
			""";

		const string RemoveGcChecksScript = """
			local removed = 0
			for index = 1, #ARGV, 2 do
				local score = redis.call('ZSCORE', KEYS[1], ARGV[index])
				if score and tonumber(score) == tonumber(ARGV[index + 1]) then
					removed = removed + redis.call('ZREM', KEYS[1], ARGV[index])
				end
			end
			return removed
			""";

		internal async Task PublishGcChecksAsync(NamespaceId namespaceId, IReadOnlyCollection<ObjectId> blobIds, GcQueueSource source, CancellationToken cancellationToken)
		{
			ObjectId[] uniqueBlobIds = blobIds.Distinct().ToArray();
			if (uniqueBlobIds.Length == 0)
			{
				return;
			}

			RedisValue[] arguments = new RedisValue[uniqueBlobIds.Length + 1];
			arguments[0] = (long)(_clock.UtcNow - DateTime.UnixEpoch).TotalMilliseconds;
			for (int idx = 0; idx < uniqueBlobIds.Length; idx++)
			{
				arguments[idx + 1] = uniqueBlobIds[idx].ToByteArray();
			}

			// Allocate a generation and publish atomically. If only the counter was lost, seed it above every queued generation.
			RedisKey[] keys = [GetRedisKey(namespaceId, "gc-score"), GetGcCheckSet(namespaceId).Inner];
			RedisResult[] values = ((RedisResult[]?)await _redisService.GetDatabase().ScriptEvaluateAsync(PublishGcChecksScript, keys, arguments).WaitAsync(cancellationToken))!;

			// Members which were already queued get the new generation and are checked again.
			long added = (long)values[1];
			_gcMetrics.RecordPublished(namespaceId, source, added, uniqueBlobIds.Length - added);
		}

		internal async Task<GcRepairAdmissionResult> AdmitGcRepairCandidatesAsync(
			NamespaceId namespaceId,
			IReadOnlyCollection<ObjectId> blobIds,
			int queueCeiling,
			int maxNewEntriesPerSecond,
			int capacity,
			CancellationToken cancellationToken)
		{
			ObjectId[] candidateIds = blobIds.ToArray();
			if (candidateIds.Length > MaxGcRepairAdmissionBatchSize || candidateIds.Length > capacity)
			{
				throw new ArgumentOutOfRangeException(nameof(blobIds));
			}
			if (candidateIds.Distinct().Count() != candidateIds.Length)
			{
				throw new ArgumentException("GC repair candidates must be unique.", nameof(blobIds));
			}
			if (queueCeiling < 0 || maxNewEntriesPerSecond < 0 || capacity is < 1 or > MaxGcRepairAdmissionBatchSize)
			{
				throw new ArgumentOutOfRangeException(nameof(capacity));
			}

			RedisValue[] arguments = new RedisValue[candidateIds.Length + 4];
			arguments[0] = (long)(_clock.UtcNow - DateTime.UnixEpoch).TotalMilliseconds;
			arguments[1] = queueCeiling;
			arguments[2] = maxNewEntriesPerSecond;
			arguments[3] = capacity;
			for (int idx = 0; idx < candidateIds.Length; idx++)
			{
				arguments[idx + 4] = candidateIds[idx].ToByteArray();
			}

			RedisKey[] keys =
			[
				GetRedisKey(namespaceId, "gc-score"),
				GetGcCheckSet(namespaceId).Inner,
				GetGcRepairTotalAdmissionBucket(),
			];
			cancellationToken.ThrowIfCancellationRequested();
			// A timed-out admission may still be applied; replaying it keeps the original queue scores.
			RedisResult scriptResult = await _redisService.GetDatabase()
				.ScriptEvaluateAsync(AdmitGcRepairCandidatesScript, keys, arguments)
				.WaitAsync(s_gcRepairQueryTimeout, cancellationToken);
			RedisResult[] values = ((RedisResult[]?)scriptResult)!;
			long queueDepth = (long)values[1];
			if ((long)values[0] != 0)
			{
				GcRepairAdmissionThrottle reason = (long)values[3] switch
				{
					1 => GcRepairAdmissionThrottle.Queue,
					2 => GcRepairAdmissionThrottle.TotalRate,
					4 => GcRepairAdmissionThrottle.Capacity,
					long other => throw new RedisException($"Unexpected GC repair admission throttle reason {other}."),
				};
				return new GcRepairAdmissionResult(true, reason, TimeSpan.FromMilliseconds((long)values[2]), queueDepth);
			}

			_gcMetrics.RecordPublished(namespaceId, GcQueueSource.Repair, (long)values[4], 0);
			return new GcRepairAdmissionResult(false, GcRepairAdmissionThrottle.None, TimeSpan.Zero, queueDepth);
		}

		internal static RedisKey GetGcRepairTotalAdmissionBucket()
			=> GetRedisKey("gc-repair-admission");

		internal async Task<bool> RemoveGcCheckIfScoreMatchesAsync(NamespaceId namespaceId, ObjectId blobId, double score, CancellationToken cancellationToken)
		{
			// A transaction watches the whole sorted set, causing unrelated publications and acknowledgments to conflict.
			RedisKey[] keys = [GetGcCheckSet(namespaceId).Inner];
			RedisValue[] arguments = [blobId.ToByteArray(), score];
			long removed = (long)await _redisService.GetDatabase().ScriptEvaluateAsync(RemoveGcCheckScript, keys, arguments).WaitAsync(cancellationToken);
			_gcMetrics.RecordRemoved(namespaceId, removed);
			return removed != 0;
		}

		/// <summary>
		/// Batch form of <see cref="RemoveGcCheckIfScoreMatchesAsync"/>.
		/// </summary>
		async Task RemoveGcChecksIfScoresMatchAsync(NamespaceId namespaceId, IReadOnlyCollection<SortedSetEntry<ObjectId>> entries, CancellationToken cancellationToken)
		{
			if (entries.Count == 0)
			{
				return;
			}

			RedisKey[] keys = [GetGcCheckSet(namespaceId).Inner];
			RedisValue[] arguments = new RedisValue[entries.Count * 2];
			int idx = 0;
			foreach (SortedSetEntry<ObjectId> entry in entries)
			{
				arguments[idx++] = entry.Element.ToByteArray();
				arguments[idx++] = entry.Score;
			}
			long removed = (long)await _redisService.GetDatabase().ScriptEvaluateAsync(RemoveGcChecksScript, keys, arguments).WaitAsync(cancellationToken);
			_gcMetrics.RecordRemoved(namespaceId, removed);
		}
	}
}
