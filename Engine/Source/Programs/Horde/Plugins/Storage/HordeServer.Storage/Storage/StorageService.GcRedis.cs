// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Horde.Storage;
using HordeServer.Server;
using MongoDB.Bson;
using StackExchange.Redis;

namespace HordeServer.Storage
{
	public sealed partial class StorageService
	{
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

			local entries = {}
			for index = 2, #ARGV do
				entries[#entries + 1] = score
				entries[#entries + 1] = ARGV[index]
				if #entries == 1024 or index == #ARGV then
					redis.call('ZADD', KEYS[2], unpack(entries))
					entries = {}
				end
			end
			return score
			""";

		const string RemoveGcCheckScript = """
			local score = redis.call('ZSCORE', KEYS[1], ARGV[1])
			if score and tonumber(score) == tonumber(ARGV[2]) then
				return redis.call('ZREM', KEYS[1], ARGV[1])
			end
			return 0
			""";

		internal async Task PublishGcChecksAsync(NamespaceId namespaceId, IReadOnlyCollection<ObjectId> blobIds, CancellationToken cancellationToken)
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
			await _redisService.GetDatabase().ScriptEvaluateAsync(PublishGcChecksScript, keys, arguments).WaitAsync(cancellationToken);
		}

		internal async Task<bool> RemoveGcCheckIfScoreMatchesAsync(NamespaceId namespaceId, ObjectId blobId, double score, CancellationToken cancellationToken)
		{
			// A transaction watches the whole sorted set, causing unrelated publications and acknowledgments to conflict.
			RedisKey[] keys = [GetGcCheckSet(namespaceId).Inner];
			RedisValue[] arguments = [blobId.ToByteArray(), score];
			return (long)await _redisService.GetDatabase().ScriptEvaluateAsync(RemoveGcCheckScript, keys, arguments).WaitAsync(cancellationToken) != 0;
		}
	}
}
