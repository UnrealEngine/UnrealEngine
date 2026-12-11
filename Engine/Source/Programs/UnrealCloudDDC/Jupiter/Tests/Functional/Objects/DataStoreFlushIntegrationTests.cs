// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Common.Implementation;
using Jupiter.DataStore;
using Jupiter.FunctionalTests.Replication;
using Jupiter.Implementation;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;
using Serilog;
using StackExchange.Redis;

namespace Jupiter.FunctionalTests.References;

[TestClass]
[DoNotParallelize]
public class DataStoreFlushIntegrationTests : FunctionalTestBase
{
	private static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(20);
	private readonly List<string> _roots = new();
	private readonly List<IDataStoreTableLogService> _registries = new();
	private static TaskCompletionSource Signal() => new(TaskCreationOptions.RunContinuationsAsynchronously);
	private static DataStorePartitionKey Key(byte value)
	{
		byte[] bytes = new byte[DataStorePartitionKey.Length];
		bytes[0] = value;
		return new DataStorePartitionKey(bytes);
	}

	private static string RedisConnection()
	{
		string? connection = Environment.GetEnvironmentVariable("JUPITER_FLUSH_TEST_REDIS");
		if (String.IsNullOrWhiteSpace(connection))
		{
			Assert.Inconclusive("Set JUPITER_FLUSH_TEST_REDIS to a dedicated test Redis. Tests use unique keyspaces and never flush a database.");
		}
		return connection;
	}

	[TestMethod]
	[DataRow(TableType.Blob)]
	[DataRow(TableType.Cid)]
	[DataRow(TableType.Ref)]
	public async Task RedisFlushPersistsDeletionOnlySegmentAsync(TableType type)
	{
		BlockingStore store = new();
		IHost host = await CreateHostAsync(store, redis: true, automaticFlush: false);
		KeyspaceId keyspace = new("deletion-only-" + Guid.NewGuid().ToString("N"));
		IDataStoreTableLog log = host.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, type, "first");
		await log.InsertAsync(Key(1), Array.Empty<byte>());
		IDatabase db = host.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		DataStoreSegmentId segment = DataStoreSegmentId.Parse((await db.StringGetAsync($"current.{type}.{keyspace}.first")).ToString());
		await log.FlushAsync();
		using FilesystemDataStoreTableLog reader = CreateReader(store, keyspace, "first", type);
		await reader.DownloadLogSegmentAsync(segment, default);
		int entries = 0;
		await foreach ((DataStoreSegmentId replayedSegment, DataStorePartitionKey key, byte[] payload) in reader.GetEntriesAsync())
		{
			Assert.AreEqual(segment, replayedSegment);
			Assert.AreEqual(Key(1), key);
			Assert.IsEmpty(payload);
			entries++;
		}
		Assert.AreEqual(1, entries);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task RedisTimestampRotationPreservesColdAndIncrementalHistoryAsync(int engine)
	{
		BlockingStore store = new();
		IHost firstHost = await CreateHostAsync(store, redis: true, automaticFlush: false);
		IHost secondHost = await CreateHostAsync(store, redis: true, automaticFlush: false);
		DataStoreTableLogService firstLogs = (DataStoreTableLogService)firstHost.Services.GetRequiredService<IDataStoreTableLogService>();
		DataStoreTableLogService secondLogs = (DataStoreTableLogService)secondHost.Services.GetRequiredService<IDataStoreTableLogService>();
		KeyspaceId keyspace = new("rotation-history-" + Guid.NewGuid().ToString("N"));
		IDatabase db = firstHost.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		RedisKey currentKey = $"current.Ref.{keyspace}.first";
		uint timestamp = (uint)(DateTimeOffset.UtcNow.ToUnixTimeSeconds() - 1_609_459_200 - 5);
		DataStoreSegmentId predecessor = new(0, timestamp, 9000, 10);
		await db.StringSetAsync(currentKey, predecessor.ToString());
		IDataStoreTableLog first = firstLogs.GetLogFor(keyspace, TableType.Ref, "first");
		foreach (byte key in new byte[] { 1, 2, 4, 6 })
		{
			await first.InsertAsync(Key(key), Payload(1));
		}
		await first.InsertAsync(Key(3), Array.Empty<byte>());
		await first.InsertAsync(Key(5), Payload(9, mutation: 2));
		// A later timestamp must win even when its serial/run suffix sorts lower.
		(DataStoreSegmentId successor, bool allocated) = await RedisDataStoreTableLog.GetOrRotateSegmentAsync(db, currentKey,
			new(0, timestamp + 1, 1000, 5), predecessor);
		Assert.IsTrue(allocated);
		Assert.AreEqual(new DataStoreSegmentId(0, timestamp + 1, 1000, 5), successor);
		await first.FlushAsync();

		using FilesystemDataStoreTableLog reader = CreateReader(store, keyspace, "first", TableType.Ref);
		await reader.DownloadLogSegmentAsync(predecessor, default);
		string root = Directory.CreateTempSubdirectory("rotation-history-replay-").FullName;
		_roots.Add(root);
		DataStoreSettings settings = new()
		{
			CompactPartitionsEnabled = engine != 0,
			BlockPartitions = new() { Enabled = engine >= 2, PayloadPaging = new() { Enabled = engine == 3, RootDir = Path.Combine(root, "pages") } },
		};
		ServiceCollection services = new();
		services.AddLogging();
		services.AddSingleton(Mock.Of<IOptionsMonitor<DataStoreSettings>>(options => options.CurrentValue == settings));
		services.Configure<BufferedPayloadOptions>(options => options.FilesystemTempPayloadRoot = Path.Combine(root, "temp"));
		services.AddSingleton<BlockPayloadStorage>();
		services.AddSingleton(TracerProvider.Default.GetTracer("rotation-history"));
		services.AddSingleton(Mock.Of<IDataStoreTableLogService>(logs => logs.GetLogFor(It.IsAny<KeyspaceId>(), It.IsAny<TableType>(), It.IsAny<string>()) == reader));
		await using ServiceProvider provider = services.BuildServiceProvider();
		Assert.IsFalse(reader.ReadRecentValueSupported, "Replay must not be masked by Redis recent values.");
		using (DataStoreTablePartition<DataStoreRefRecord> incremental = new(provider, keyspace, TableType.Ref, "first", settings.CompactPartitionsEnabled))
		{
			await CheckValueAsync(incremental, 1, 1);
			IDataStoreTableLog second = secondLogs.GetLogFor(keyspace, TableType.Ref, "first");
			await second.InsertAsync(Key(1), Payload(2));
			await second.InsertAsync(Key(2), Array.Empty<byte>());
			await second.InsertAsync(Key(3), Payload(2));
			await second.InsertAsync(Key(4), Array.Empty<byte>());
			await second.InsertAsync(Key(5), Payload(8, mutation: 1));
			await second.InsertAsync(Key(6), Payload(2, mutation: 1));
			await second.FlushAsync();
			await reader.DownloadLogSegmentAsync(successor, default);
			await incremental.IncrementallyHydrateAsync(successor, default);
			await CheckHistoryAsync(incremental, readded: false);

			DataStoreSegmentId third = DataStoreSegmentId.Parse((await db.StringGetAsync(currentKey)).ToString());
			Assert.IsTrue(third.CompareTo(successor) > 0);
			await second.InsertAsync(Key(4), Payload(3));
			await second.FlushAsync();
			await reader.DownloadLogSegmentAsync(third, default);
			await incremental.IncrementallyHydrateAsync(third, default);
			await incremental.IncrementallyHydrateAsync(predecessor, default);
			await CheckHistoryAsync(incremental, readded: true);
		}
		using DataStoreTablePartition<DataStoreRefRecord> cold = new(provider, keyspace, TableType.Ref, "first", settings.CompactPartitionsEnabled);
		await CheckHistoryAsync(cold, readded: true);
		Assert.AreEqual(3, store.Inner.StoredPaths.Count);

		static byte[] Payload(byte value, byte mutation = 0)
		{
			DataStoreRefRecord record = new() { Blob = new byte[] { value }, BlobHash = BlobId.FromBlob(new byte[] { value }).AsIoHash() };
			if (mutation != 0)
			{
				byte[] id = new byte[12];
				id[^1] = mutation;
				record.Metadata = new(new CbObjectId(id), DateTime.UtcNow.Ticks, false, true);
			}
			return DataStoreRefRecord.Serialize(record);
		}

		static async Task CheckHistoryAsync(DataStoreTablePartition<DataStoreRefRecord> partition, bool readded)
		{
			await CheckValueAsync(partition, 1, 2);
			await CheckValueAsync(partition, 2, null);
			await CheckValueAsync(partition, 3, 2);
			await CheckValueAsync(partition, 4, readded ? (byte)3 : null);
			await CheckValueAsync(partition, 5, 9);
			await CheckValueAsync(partition, 6, 2);
			Assert.IsFalse(partition.IsDegraded);
		}

		static async Task CheckValueAsync(DataStoreTablePartition<DataStoreRefRecord> partition, byte key, byte? expected)
		{
			DataStorePartitionValue? value = await partition.ReadWithoutRefreshAsync(Key(key), default);
			if (expected == null)
			{
				Assert.IsTrue(value == null || value.Value.IsDeleted(), $"Key {key} must remain deleted.");
				return;
			}
			Assert.IsNotNull(value);
			value.Value.AsObject(out DataStoreRefRecord actual);
			CollectionAssert.AreEqual(new byte[] { expected.Value }, actual.Blob, $"Unexpected replay result for key {key}.");
		}
	}

	[TestMethod]
	[DataRow(0u, 100u, 0u, 99u, false)]
	[DataRow(0u, 100u, 0u, 101u, true)]
	[DataRow(1u, 0u, 0u, UInt32.MaxValue, false)]
	[DataRow(0u, UInt32.MaxValue, 1u, 0u, true)]
	[DataRow(0x200000u, 1u, 0x200000u, 0u, false)]
	[DataRow(0x200000u, 0u, 0x200000u, 1u, true)]
	public async Task RedisRotationComparesTimestampWordsAsync(uint previousUpper, uint previousLower, uint candidateUpper, uint candidateLower, bool accepted)
	{
		await using ConnectionMultiplexer connection = await ConnectionMultiplexer.ConnectAsync(RedisConnection());
		IDatabase db = connection.GetDatabase();
		RedisKey key = "rotation-time-" + Guid.NewGuid().ToString("N");
		DataStoreSegmentId previous = new(previousUpper, previousLower, 9000, 20);
		DataStoreSegmentId candidate = new(candidateUpper, candidateLower, 1000, 10);
		try
		{
			await db.StringSetAsync(key, previous.ToString());
			if (accepted)
			{
				(DataStoreSegmentId segment, bool allocated) = await RedisDataStoreTableLog.GetOrRotateSegmentAsync(db, key, candidate, previous);
				Assert.IsTrue(allocated);
				Assert.AreEqual(candidate, segment);
			}
			else
			{
				await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => RedisDataStoreTableLog.GetOrRotateSegmentAsync(db, key, candidate, previous));
			}
			Assert.AreEqual((accepted ? candidate : previous).ToString(), (await db.StringGetAsync(key)).ToString());
		}
		finally
		{
			await db.KeyDeleteAsync(key);
		}
	}

	[TestMethod]
	[DataRow(false, 1000u, 30u)]
	[DataRow(true, 1000u, 30u)]
	[DataRow(false, 9000u, 10u)]
	[DataRow(true, 9000u, 10u)]
	public async Task RedisRotationAllowsSameTimestampWithLowerSerialOrRunAsync(bool legacy, uint serial, uint run)
	{
		await using ConnectionMultiplexer connection = await ConnectionMultiplexer.ConnectAsync(RedisConnection());
		IDatabase db = connection.GetDatabase();
		RedisKey key = "rotation-same-time-" + Guid.NewGuid().ToString("N");
		DataStoreSegmentId previous = new(0, 0xabcdef, 9000, 20);
		DataStoreSegmentId candidate = new(0, 0xabcdef, serial, run);
		try
		{
			string stored = (legacy ? previous.ToString()[8..] : previous.ToString()).ToUpperInvariant();
			await db.StringSetAsync(key, stored, TimeSpan.FromMinutes(1));
			(DataStoreSegmentId segment, bool allocated) = await RedisDataStoreTableLog.GetOrRotateSegmentAsync(db, key, candidate, previous);
			Assert.IsTrue(allocated);
			Assert.AreEqual(candidate, segment);
			Assert.IsTrue(candidate.CompareTo(previous) < 0, "The serial/run suffix must not enforce rotation order within one second.");
			Assert.AreEqual(candidate.ToString(), (await db.StringGetAsync(key)).ToString());
			Assert.IsNull(await db.KeyTimeToLiveAsync(key));
		}
		finally
		{
			await db.KeyDeleteAsync(key);
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task RedisMissingPointerStillHonorsKnownPredecessorAsync(bool repeatId)
	{
		await using ConnectionMultiplexer connection = await ConnectionMultiplexer.ConnectAsync(RedisConnection());
		IDatabase db = connection.GetDatabase();
		RedisKey key = "rotation-missing-" + Guid.NewGuid().ToString("N");
		DataStoreSegmentId previous = new(0, 101, 9000, 20);
		DataStoreSegmentId candidate = repeatId ? previous : new(0, 100, UInt32.MaxValue, UInt32.MaxValue);
		try
		{
			await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => RedisDataStoreTableLog.GetOrRotateSegmentAsync(db, key, candidate, previous));
			Assert.IsFalse(await db.KeyExistsAsync(key));
			await db.StringSetAsync(key, previous.ToString());
			await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => RedisDataStoreTableLog.GetOrRotateSegmentAsync(db, key, candidate, previous));
			Assert.AreEqual(previous.ToString(), (await db.StringGetAsync(key)).ToString());
		}
		finally
		{
			await db.KeyDeleteAsync(key);
		}
	}

	[TestMethod]
	[DataRow(99u)]
	[DataRow(102u)]
	public async Task RedisStaleRotationAdoptsCurrentRegardlessOfCandidateTimestampAsync(uint candidateTime)
	{
		await using ConnectionMultiplexer connection = await ConnectionMultiplexer.ConnectAsync(RedisConnection());
		IDatabase db = connection.GetDatabase();
		RedisKey key = "rotation-stale-" + Guid.NewGuid().ToString("N");
		DataStoreSegmentId previous = new(0, 100, 9000, 20);
		DataStoreSegmentId current = new(0, 101, 1000, 10);
		try
		{
			await db.StringSetAsync(key, current.ToString(), TimeSpan.FromMinutes(1));
			(DataStoreSegmentId segment, bool allocated) = await RedisDataStoreTableLog.GetOrRotateSegmentAsync(db, key,
				new(0, candidateTime, 1, 1), previous);
			Assert.IsFalse(allocated);
			Assert.AreEqual(current, segment);
			Assert.AreEqual(current.ToString(), (await db.StringGetAsync(key)).ToString());
			Assert.IsNull(await db.KeyTimeToLiveAsync(key));
		}
		finally
		{
			await db.KeyDeleteAsync(key);
		}
	}

	[TestMethod]
	public async Task RedisEarlierClockFailsFlushWithoutLosingPendingDataAsync()
	{
		BlockingStore store = new();
		IHost host = await CreateHostAsync(store, redis: true);
		KeyspaceId keyspace = new("rotation-clock-" + Guid.NewGuid().ToString("N"));
		IDatabase db = host.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		RedisKey currentKey = $"current.Cid.{keyspace}.first";
		uint timestamp = (uint)(DateTimeOffset.UtcNow.ToUnixTimeSeconds() - 1_609_459_200 + 60);
		DataStoreSegmentId previous = new(0, timestamp, 9000, 20);
		await db.StringSetAsync(currentKey, previous.ToString());
		IDataStoreTableLog log = host.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, TableType.Cid, "first");
		await log.InsertAsync(Key(1), new byte[] { 1 });
		await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => log.FlushAsync());
		Assert.AreEqual(previous.ToString(), (await db.StringGetAsync(currentKey)).ToString());
		CollectionAssert.AreEqual(new byte[] { 1 }, (byte[]?)(await db.HashGetAsync($"s.Cid.{keyspace}.first.{previous}", Key(1).ToByteArray())));
		Assert.IsEmpty(store.Inner.StoredPaths);
		DataStoreSegmentId next = new(0, timestamp + 1, 1000, 10);
		await RedisDataStoreTableLog.GetOrRotateSegmentAsync(db, currentKey, next, previous);
		await log.FlushAsync();
		Assert.AreEqual(next.ToString(), (await db.StringGetAsync(currentKey)).ToString());
		Assert.IsFalse(await db.KeyExistsAsync($"s.Cid.{keyspace}.first.{previous}"));
		await AssertReplayedValuesAsync(store, keyspace, 1);
	}

	[TestMethod]
	[DataRow(TableType.Blob)]
	[DataRow(TableType.Cid)]
	[DataRow(TableType.Ref)]
	public async Task RedisStaleFlushPreservesLaterTimestampAndReplayOrderAsync(TableType type)
	{
		BlockingStore store = new();
		IHost firstHost = await CreateHostAsync(store, redis: true, automaticFlush: false);
		IHost secondHost = await CreateHostAsync(store, redis: true, automaticFlush: false);
		KeyspaceId keyspace = new("rotation-replay-" + Guid.NewGuid().ToString("N"));
		IDatabase db = firstHost.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		RedisKey currentKey = $"current.{type}.{keyspace}.first";
		uint timestamp = (uint)(DateTimeOffset.UtcNow.ToUnixTimeSeconds() - 1_609_459_200 - 5);
		DataStoreSegmentId previous = new(0, timestamp, 9000, 20);
		DataStoreSegmentId next = new(0, timestamp + 1, 1000, 10);
		await db.StringSetAsync(currentKey, previous.ToString());
		IDataStoreTableLog first = firstHost.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, type, "first");
		await first.InsertAsync(Key(1), new byte[] { 1 });
		await RedisDataStoreTableLog.GetOrRotateSegmentAsync(db, currentKey, next, previous);
		IDataStoreTableLog second = secondHost.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, type, "first");
		await second.InsertAsync(Key(1), new byte[] { 2 });
		await first.FlushAsync();
		Assert.AreEqual(next.ToString(), (await db.StringGetAsync(currentKey)).ToString());
		CollectionAssert.AreEqual(new byte[] { 2 }, (byte[]?)(await db.HashGetAsync($"s.{type}.{keyspace}.first.{next}", Key(1).ToByteArray())));
		await second.FlushAsync();
		using FilesystemDataStoreTableLog reader = CreateReader(store, keyspace, "first", type);
		await reader.DownloadLogSegmentAsync(previous, default);
		await reader.DownloadLogSegmentAsync(next, default);
		List<byte> replayed = new();
		await foreach ((DataStoreSegmentId _, DataStorePartitionKey key, byte[] payload) in reader.GetEntriesAsync())
		{
			Assert.AreEqual(Key(1), key);
			replayed.Add(payload[0]);
		}
		CollectionAssert.AreEqual(new byte[] { 1, 2 }, replayed);
	}

	[TestMethod]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task RedisRejectedRotationRenewsPendingExpiryAsync(bool fieldExpiry, bool keyExpiry)
	{
		BlockingStore store = new();
		IHost host = await CreateHostAsync(store, redis: true, automaticFlush: false);
		IConnectionMultiplexer connection = host.Services.GetRequiredService<IConnectionMultiplexer>();
		bool supportsFieldExpiry = new RedisFeatures(connection.GetServers().First().Version).SetWithValueCheck;
		if (fieldExpiry && !supportsFieldExpiry)
		{
			Assert.Inconclusive("Field-expiry coverage requires a Redis server supporting HSETEX.");
		}
		IDatabase db = connection.GetDatabase();
		KeyspaceId keyspace = new("rotation-expiry-" + Guid.NewGuid().ToString("N"));
		RedisKey currentKey = $"current.Ref.{keyspace}.first";
		uint timestamp = (uint)(DateTimeOffset.UtcNow.ToUnixTimeSeconds() - 1_609_459_200 + 3600);
		DataStoreSegmentId previous = new(0, timestamp, 9000, 20);
		RedisKey pendingKey = $"s.Ref.{keyspace}.first.{previous}";
		await db.StringSetAsync(currentKey, previous.ToString());
		IDataStoreTableLog log = host.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, TableType.Ref, "first");
		// Exercise multiple renewal batches, including a deletion marker.
		RedisValue[] fields = new RedisValue[130];
		for (int index = 0; index < fields.Length; index++)
		{
			fields[index] = Key((byte)index).ToByteArray();
			await log.InsertAsync(Key((byte)index), index == 0 ? Array.Empty<byte>() : new byte[] { 1 });
		}
		if (!fieldExpiry && supportsFieldExpiry)
		{
			await db.HashFieldPersistAsync(pendingKey, fields);
		}
		TimeSpan shortExpiry = TimeSpan.FromSeconds(3);
		for (int attempt = 0; attempt < 2; attempt++)
		{
			if (fieldExpiry)
			{
				await db.KeyPersistAsync(pendingKey);
				await db.HashFieldExpireAsync(pendingKey, fields, shortExpiry);
			}
			if (keyExpiry)
			{
				await db.KeyExpireAsync(pendingKey, shortExpiry);
			}
			await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => log.FlushAsync());
			Assert.AreEqual(previous.ToString(), (await db.StringGetAsync(currentKey)).ToString());
			if (keyExpiry)
			{
				Assert.IsTrue(await db.KeyTimeToLiveAsync(pendingKey) > TimeSpan.FromMinutes(25));
			}
			else
			{
				Assert.IsNull(await db.KeyTimeToLiveAsync(pendingKey));
			}
			if (fieldExpiry)
			{
				long[] remaining = await db.HashFieldGetTimeToLiveAsync(pendingKey, fields);
				Assert.IsTrue(remaining.All(milliseconds => milliseconds > TimeSpan.FromMinutes(25).TotalMilliseconds));
			}
			// Cross the original expiry boundary; rejection must leave live values and deletions intact.
			await Task.Delay(shortExpiry + TimeSpan.FromMilliseconds(100));
			Assert.AreEqual((long)fields.Length, await db.HashLengthAsync(pendingKey));
			Assert.IsEmpty(store.Inner.StoredPaths);
		}
		// Model a later write near the inherited hash deadline without waiting for the full retention window.
		if (keyExpiry)
		{
			await db.KeyExpireAsync(pendingKey, shortExpiry);
		}
		await log.InsertAsync(Key(200), new byte[] { 1 });
		await log.InsertAsync(Key(201), Array.Empty<byte>());
		if (keyExpiry)
		{
			Assert.IsTrue(await db.KeyTimeToLiveAsync(pendingKey) > TimeSpan.FromMinutes(25));
		}
		else
		{
			Assert.IsNull(await db.KeyTimeToLiveAsync(pendingKey));
		}
		if (supportsFieldExpiry)
		{
			long[] remaining = await db.HashFieldGetTimeToLiveAsync(pendingKey, new RedisValue[] { Key(200).ToByteArray(), Key(201).ToByteArray() });
			Assert.AreEqual(2, remaining.Length);
			Assert.IsTrue(remaining.All(milliseconds => milliseconds > TimeSpan.FromMinutes(25).TotalMilliseconds && milliseconds <= TimeSpan.FromMinutes(30).TotalMilliseconds));
		}
		await Task.Delay(shortExpiry + TimeSpan.FromMilliseconds(100));
		CollectionAssert.AreEqual(new byte[] { 1 }, (byte[]?)(await db.HashGetAsync(pendingKey, Key(200).ToByteArray())));
		RedisValue deletion = await db.HashGetAsync(pendingKey, Key(201).ToByteArray());
		Assert.IsFalse(deletion.IsNull);
		Assert.IsEmpty((byte[])deletion!);
		await RedisDataStoreTableLog.GetOrRotateSegmentAsync(db, currentKey, new(0, timestamp + 1, 1000, 10), previous);
		await log.FlushAsync();
		Assert.IsFalse(await db.KeyExistsAsync(pendingKey));
		using FilesystemDataStoreTableLog reader = CreateReader(store, keyspace, "first", TableType.Ref);
		await reader.DownloadLogSegmentAsync(previous, default);
		int replayed = 0;
		await foreach ((DataStoreSegmentId segment, DataStorePartitionKey key, byte[] payload) in reader.GetEntriesAsync())
		{
			Assert.AreEqual(previous, segment);
			CollectionAssert.AreEqual(key.Equals(Key(0)) || key.Equals(Key(201)) ? Array.Empty<byte>() : new byte[] { 1 }, payload);
			replayed++;
		}
		Assert.AreEqual(fields.Length + 2, replayed);
	}

	[TestMethod]
	[DataRow(TableType.Blob)]
	[DataRow(TableType.Cid)]
	[DataRow(TableType.Ref)]
	public async Task ConcurrentFirstWritersShareOneRedisSegmentAsync(TableType type)
	{
		BlockingStore store = new();
		ConcurrentQueue<DataStoreNewSegmentIdMessage> allocations = new();
		Mock<ICloudEventPublisher> publisher = new();
		publisher.Setup(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>()))
			.Callback<DataStoreNewSegmentIdMessage>(allocations.Enqueue).Returns(Task.CompletedTask);
		IHost firstHost = await CreateHostAsync(store, redis: true, publisher.Object);
		IHost secondHost = await CreateHostAsync(store, redis: true, publisher.Object);
		DataStoreTableLogService firstLogs = (DataStoreTableLogService)firstHost.Services.GetRequiredService<IDataStoreTableLogService>();
		DataStoreTableLogService secondLogs = (DataStoreTableLogService)secondHost.Services.GetRequiredService<IDataStoreTableLogService>();
		await RunFlushPassAsync(firstLogs);
		await RunFlushPassAsync(secondLogs);
		KeyspaceId keyspace = new("allocate-" + Guid.NewGuid().ToString("N"));
		IDataStoreTableLog first = firstLogs.GetLogFor(keyspace, type, "first");
		IDataStoreTableLog second = secondLogs.GetLogFor(keyspace, type, "first");
		TaskCompletionSource start = Signal();
		List<Task> writes = new();
		for (byte value = 0; value < 32; value++)
		{
			writes.Add(InsertWhenReleasedAsync(value % 2 == 0 ? first : second, value));
		}
		start.SetResult();
		await Task.WhenAll(writes).WaitAsync(s_timeout);
		IDatabase db = firstHost.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		RedisKey currentKey = $"current.{type}.{keyspace}.first";
		RedisValue current = await db.StringGetAsync(currentKey);
		Assert.IsFalse(current.IsNull);
		Assert.AreEqual(1, allocations.Count, "Only the creator should announce an initial segment, even without event delivery.");
		Assert.AreEqual(current.ToString(), allocations.Single().NewSegmentId.ToString());
		Assert.AreEqual(32L, await db.HashLengthAsync($"s.{type}.{keyspace}.first.{current}"), "All first writes must reach the same pending segment.");
		TimeSpan? ttl = await db.KeyTimeToLiveAsync(currentKey);
		Assert.IsNull(ttl, "The current segment must remain discoverable until it is flushed.");
		await first.FlushAsync();
		Assert.AreEqual(1, store.Inner.StoredPaths.Count);
		using FilesystemDataStoreTableLog reader = CreateReader(store, keyspace, "first", type);
		await reader.DownloadLogSegmentAsync(DataStoreSegmentId.Parse(current.ToString()), default);
		List<byte> replayed = new();
		await foreach ((DataStoreSegmentId _, DataStorePartitionKey _, byte[] payload) in reader.GetEntriesAsync())
		{
			replayed.Add(payload[0]);
		}
		CollectionAssert.AreEquivalent(Enumerable.Range(0, 32).Select(v => (byte)v).ToArray(), replayed);

		async Task InsertWhenReleasedAsync(IDataStoreTableLog log, byte value)
		{
			await start.Task;
			await log.InsertAsync(Key(value), new byte[] { value });
		}
	}

	[TestMethod]
	public async Task NewRedisWritersPreserveLegacyPendingSegmentAsync()
	{
		BlockingStore store = new();
		Mock<ICloudEventPublisher> publisher = new();
		IHost firstHost = await CreateHostAsync(store, redis: true, publisher.Object);
		IHost secondHost = await CreateHostAsync(store, redis: true, publisher.Object);
		DataStoreTableLogService firstLogs = (DataStoreTableLogService)firstHost.Services.GetRequiredService<IDataStoreTableLogService>();
		DataStoreTableLogService secondLogs = (DataStoreTableLogService)secondHost.Services.GetRequiredService<IDataStoreTableLogService>();
		await RunFlushPassAsync(firstLogs);
		await RunFlushPassAsync(secondLogs);
		KeyspaceId keyspace = new("allocate-" + Guid.NewGuid().ToString("N"));
		IDatabase db = firstHost.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		RedisKey currentKey = $"current.Blob.{keyspace}.first";
		DataStoreSegmentId existing = DataStoreSegmentId.NewId();
		await db.StringSetAsync(currentKey, existing.ToString(), expiry: TimeSpan.FromMinutes(3));
		await firstLogs.GetLogFor(keyspace, TableType.Blob, "first").InsertAsync(Key(1), new byte[] { 1 });
		Assert.AreEqual(existing.ToString(), (await db.StringGetAsync(currentKey)).ToString());
		TimeSpan? ttl = await db.KeyTimeToLiveAsync(currentKey);
		Assert.IsNull(ttl, "Joining a legacy segment must remove its discovery deadline.");
		publisher.Verify(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>()), Times.Never);
		await secondLogs.GetLogFor(keyspace, TableType.Blob, "first").InsertAsync(Key(2), new byte[] { 2 });
		Assert.AreEqual(existing.ToString(), (await db.StringGetAsync(currentKey)).ToString());
		Assert.AreEqual(2L, await db.HashLengthAsync($"s.Blob.{keyspace}.first.{existing}"));
		ttl = await db.KeyTimeToLiveAsync(currentKey);
		Assert.IsNull(ttl);
		publisher.Verify(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>()), Times.Never);
	}

	[TestMethod]
	[DataRow(TableType.Blob)]
	[DataRow(TableType.Cid)]
	[DataRow(TableType.Ref)]
	public async Task ReplacementFlushFindsPendingSegmentWithoutLocalWritesAsync(TableType type)
	{
		BlockingStore store = new();
		IHost writer = await CreateHostAsync(store, redis: true);
		IHost replacement = await CreateHostAsync(store, redis: true);
		DataStoreTableLogService writerLogs = (DataStoreTableLogService)writer.Services.GetRequiredService<IDataStoreTableLogService>();
		DataStoreTableLogService replacementLogs = (DataStoreTableLogService)replacement.Services.GetRequiredService<IDataStoreTableLogService>();
		await RunFlushPassAsync(writerLogs);
		await RunFlushPassAsync(replacementLogs);
		KeyspaceId keyspace = new("recover-" + Guid.NewGuid().ToString("N"));
		await writerLogs.GetLogFor(keyspace, type, "first").InsertAsync(Key(1), new byte[] { 1, 2, 3 });
		IDatabase db = writer.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		RedisKey currentKey = $"current.{type}.{keyspace}.first";
		RedisValue original = await db.StringGetAsync(currentKey);
		// Model a pointer written by an older pod during a rolling deployment.
		await db.KeyExpireAsync(currentKey, TimeSpan.FromMinutes(3));
		replacementLogs.GetLogFor(keyspace, type, "first");
		await RunFlushPassAsync(replacementLogs);
		Assert.IsFalse(await db.KeyExistsAsync($"s.{type}.{keyspace}.first.{original}"));
		Assert.IsTrue(await db.KeyExistsAsync(currentKey));
		Assert.IsNull(await db.KeyTimeToLiveAsync(currentKey));
		using FilesystemDataStoreTableLog reader = CreateReader(store, keyspace, "first", type);
		await reader.DownloadLogSegmentAsync(DataStoreSegmentId.Parse(original.ToString()), default);
		List<byte[]> replayed = new();
		await foreach ((DataStoreSegmentId _, DataStorePartitionKey key, byte[] payload) in reader.GetEntriesAsync())
		{
			Assert.AreEqual(Key(1), key);
			replayed.Add(payload);
		}
		Assert.AreEqual(1, replayed.Count);
		CollectionAssert.AreEqual(new byte[] { 1, 2, 3 }, replayed.Single());
	}

	[TestMethod]
	public async Task EmptyRedisFlushDoesNotAllocateOrRotateAsync()
	{
		BlockingStore store = new();
		Mock<ICloudEventPublisher> publisher = new();
		SegmentLogger logger = new();
		IHost host = await CreateHostAsync(store, redis: true, publisher.Object, segmentLogger: logger);
		KeyspaceId keyspace = new("empty-" + Guid.NewGuid().ToString("N"));
		IDataStoreTableLog log = host.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, TableType.Cid, "first");
		IDatabase db = host.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		RedisKey currentKey = $"current.Cid.{keyspace}.first";
		await log.FlushAsync();
		Assert.IsFalse(await db.KeyExistsAsync(currentKey));
		DataStoreSegmentId empty = DataStoreSegmentId.NewId();
		await db.StringSetAsync(currentKey, empty.ToString(), expiry: TimeSpan.FromMinutes(3));
		await log.FlushAsync();
		Assert.AreEqual(empty.ToString(), (await db.StringGetAsync(currentKey)).ToString());
		Assert.IsNull(await db.KeyTimeToLiveAsync(currentKey));
		Assert.AreEqual(0, store.Inner.StoredPaths.Count);
		publisher.Verify(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>()), Times.Never);
		Assert.IsFalse(logger.Messages.Any(entry => entry.Level >= LogLevel.Warning));
	}

	[TestMethod]
	public async Task MissingRedisPointerLogsErrorAndFlushesKnownPendingDataAsync()
	{
		BlockingStore store = new();
		SegmentLogger logger = new();
		IHost host = await CreateHostAsync(store, redis: true, segmentLogger: logger);
		DataStoreTableLogService logs = (DataStoreTableLogService)host.Services.GetRequiredService<IDataStoreTableLogService>();
		await RunFlushPassAsync(logs);
		KeyspaceId keyspace = new("missing-" + Guid.NewGuid().ToString("N"));
		IDataStoreTableLog log = logs.GetLogFor(keyspace, TableType.Cid, "first");
		await log.InsertAsync(Key(1), new byte[] { 1 });
		IDatabase db = host.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		RedisKey currentKey = $"current.Cid.{keyspace}.first";
		RedisValue original = await db.StringGetAsync(currentKey);
		await db.KeyExpireAsync(currentKey, TimeSpan.Zero);
		await log.FlushAsync();
		Assert.IsTrue(logger.Messages.Any(entry => entry.Level == LogLevel.Error
			&& entry.Message.Contains("current pointer is missing", StringComparison.Ordinal)
			&& entry.Message.Contains(original.ToString(), StringComparison.Ordinal)));
		Assert.IsTrue(logger.Messages.Any(entry => entry.Level == LogLevel.Information
			&& entry.Message.Contains("Uploaded Redis DataStore segment " + original, StringComparison.Ordinal)));
		Assert.IsTrue(store.Inner.StoredPaths.Contains($"Objects/Cid/{keyspace}/first/{original}.bulk"));
		Assert.IsFalse(await db.KeyExistsAsync($"s.Cid.{keyspace}.first.{original}"));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task StaleRedisFlusherPreservesNewerPendingSegmentAsync(bool failFirstUpload)
	{
		BlockingStore store = new();
		SegmentLogger logger = new();
		IHost firstHost = await CreateHostAsync(store, redis: true, segmentLogger: logger);
		IHost secondHost = await CreateHostAsync(store, redis: true);
		DataStoreTableLogService firstLogs = (DataStoreTableLogService)firstHost.Services.GetRequiredService<IDataStoreTableLogService>();
		DataStoreTableLogService secondLogs = (DataStoreTableLogService)secondHost.Services.GetRequiredService<IDataStoreTableLogService>();
		await RunFlushPassAsync(firstLogs);
		await RunFlushPassAsync(secondLogs);
		KeyspaceId keyspace = new("stale-" + Guid.NewGuid().ToString("N"));
		IDataStoreTableLog first = firstLogs.GetLogFor(keyspace, TableType.Cid, "first");
		IDataStoreTableLog second = secondLogs.GetLogFor(keyspace, TableType.Cid, "first");
		await first.InsertAsync(Key(1), new byte[] { 1 });
		await second.InsertAsync(Key(2), new byte[] { 2 });
		IDatabase db = firstHost.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		RedisKey currentKey = $"current.Cid.{keyspace}.first";
		RedisValue original = await db.StringGetAsync(currentKey);
		if (failFirstUpload)
		{
			store.BeforePut = _ => throw new IOException("injected failed export");
			try
			{
				await Assert.ThrowsExactlyAsync<IOException>(() => first.FlushAsync());
				Assert.IsTrue(logger.Messages.Any(entry => entry.Level == LogLevel.Error
					&& entry.Message.Contains("flush failed at upload", StringComparison.Ordinal)
					&& entry.Message.Contains(original.ToString(), StringComparison.Ordinal)));
			}
			finally
			{
				store.BeforePut = null;
			}
		}
		else
		{
			await first.FlushAsync();
		}
		RedisValue rotated = await db.StringGetAsync(currentKey);
		await first.InsertAsync(Key(3), new byte[] { 3 });
		// Notifications are withheld; the second pod still remembers the original segment.
		await second.FlushAsync();
		if (failFirstUpload)
		{
			Assert.AreEqual(rotated, await db.StringGetAsync(currentKey), "Flushing an older pending segment must not displace the newer one.");
		}
		await second.FlushAsync();
		using FilesystemDataStoreTableLog reader = CreateReader(store, keyspace, "first", TableType.Cid);
		foreach (string path in store.Inner.StoredPaths)
		{
			await reader.DownloadLogSegmentAsync(DataStoreSegmentId.Parse(Path.GetFileNameWithoutExtension(path)), default);
		}
		List<byte> replayed = new();
		await foreach ((DataStoreSegmentId _, DataStorePartitionKey _, byte[] payload) in reader.GetEntriesAsync())
		{
			replayed.Add(payload[0]);
		}
		CollectionAssert.AreEquivalent(new byte[] { 1, 2, 3 }, replayed);
	}

	[TestMethod]
	[DataRow(1)]
	[DataRow(2)]
	public async Task RedisUploadRetriesTransientFailuresAsync(int failures)
	{
		BlockingStore store = new();
		IHost host = await CreateHostAsync(store, redis: true);
		DataStoreTableLogService logs = (DataStoreTableLogService)host.Services.GetRequiredService<IDataStoreTableLogService>();
		await RunFlushPassAsync(logs);
		KeyspaceId keyspace = new("retry-" + Guid.NewGuid().ToString("N"));
		IDataStoreTableLog log = logs.GetLogFor(keyspace, TableType.Cid, "first");
		await log.InsertAsync(Key(1), new byte[] { 1 });
		int attempts = 0;
		store.BeforePut = _ => ++attempts <= failures ? throw new IOException("transient upload failure") : Task.CompletedTask;
		try
		{
			await log.FlushAsync();
			Assert.AreEqual(failures + 1, attempts);
			await AssertReplayedValuesAsync(store, keyspace, 1);
		}
		finally
		{
			store.BeforePut = null;
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task RecoveredRedisUploadSurvivesRetryExhaustionAsync(bool shutdown)
	{
		BlockingStore store = new();
		IHost host = await CreateHostAsync(store, redis: true);
		DataStoreTableLogService logs = (DataStoreTableLogService)host.Services.GetRequiredService<IDataStoreTableLogService>();
		await RunFlushPassAsync(logs);
		KeyspaceId keyspace = new("retry-" + Guid.NewGuid().ToString("N"));
		IDatabase db = host.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		DataStoreSegmentId original = DataStoreSegmentId.NewId();
		RedisKey pendingKey = $"s.Cid.{keyspace}.first.{original}";
		await db.StringSetAsync($"current.Cid.{keyspace}.first", original.ToString());
		await db.HashSetAsync(pendingKey, Key(1).ToByteArray(), new byte[] { 1 });
		await db.KeyExpireAsync(pendingKey, TimeSpan.FromMinutes(30));
		IDataStoreTableLog log = logs.GetLogFor(keyspace, TableType.Cid, "first");
		int attempts = 0;
		store.BeforePut = _ =>
		{
			attempts++;
			throw new IOException("persistent upload failure");
		};
		try
		{
			await Assert.ThrowsExactlyAsync<IOException>(() => log.FlushAsync());
			Assert.AreEqual(3, attempts);
			Assert.IsTrue(await db.KeyExistsAsync(pendingKey));
			store.BeforePut = null;
			if (shutdown)
			{
				await host.StopAsync();
				await AssertReplayedValuesAsync(store, keyspace, 1);
			}
			else
			{
				await log.InsertAsync(Key(2), new byte[] { 2 });
				await log.FlushAsync();
				await log.FlushAsync();
				await AssertReplayedValuesAsync(store, keyspace, 1, 2);
			}
			Assert.IsFalse(await db.KeyExistsAsync(pendingKey));
		}
		finally
		{
			store.BeforePut = null;
		}
	}

	[TestMethod]
	public async Task EmptyRecoveryUpdatesRedisWriterSegmentAsync()
	{
		BlockingStore store = new();
		IHost host = await CreateHostAsync(store, redis: true);
		IHost otherHost = await CreateHostAsync(store, redis: true);
		DataStoreTableLogService logs = (DataStoreTableLogService)host.Services.GetRequiredService<IDataStoreTableLogService>();
		DataStoreTableLogService otherLogs = (DataStoreTableLogService)otherHost.Services.GetRequiredService<IDataStoreTableLogService>();
		await RunFlushPassAsync(logs);
		await RunFlushPassAsync(otherLogs);
		KeyspaceId keyspace = new("empty-recovery-" + Guid.NewGuid().ToString("N"));
		IDataStoreTableLog first = logs.GetLogFor(keyspace, TableType.Cid, "first");
		IDataStoreTableLog stale = otherLogs.GetLogFor(keyspace, TableType.Cid, "first");
		await first.InsertAsync(Key(1), new byte[] { 1 });
		await stale.InsertAsync(Key(2), new byte[] { 2 });
		await first.FlushAsync();
		await stale.FlushAsync();
		await stale.InsertAsync(Key(3), new byte[] { 3 });
		await stale.FlushAsync();
		await AssertReplayedValuesAsync(store, keyspace, 1, 2, 3);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task IdleRedisSegmentIsRefreshedBeforeWritingAsync(bool flushBeforeWrite)
	{
		BlockingStore store = new();
		IHost host = await CreateHostAsync(store, redis: true);
		DataStoreTableLogService logs = (DataStoreTableLogService)host.Services.GetRequiredService<IDataStoreTableLogService>();
		await RunFlushPassAsync(logs);
		KeyspaceId keyspace = new("idle-" + Guid.NewGuid().ToString("N"));
		IDatabase db = host.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		DataStoreSegmentId old = new(0, (uint)(DateTimeOffset.UtcNow.AddDays(-8).ToUnixTimeSeconds() - 1_609_459_200), 0, 0);
		RedisKey currentKey = $"current.Cid.{keyspace}.first";
		await db.StringSetAsync(currentKey, old.ToString());
		IDataStoreTableLog log = logs.GetLogFor(keyspace, TableType.Cid, "first");
		if (flushBeforeWrite)
		{
			await log.FlushAsync();
		}
		await log.InsertAsync(Key(1), new byte[] { 1 });
		DataStoreSegmentId current = DataStoreSegmentId.Parse((await db.StringGetAsync(currentKey)).ToString());
		Assert.IsTrue(current.AsTimeOffset() > DateTimeOffset.UtcNow.AddMinutes(-1));
		Assert.IsFalse(await db.KeyExistsAsync($"s.Cid.{keyspace}.first.{old}"));
		await log.FlushAsync();
		await AssertReplayedValuesAsync(store, keyspace, 1);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task IdleEmptyRedisSegmentDrainsDelayedWriteAsync(bool failAnnouncement)
	{
		BlockingStore store = new();
		Mock<ICloudEventPublisher> publisher = new();
		LocalCloudEventPublisher events = new();
		IHost host = await CreateHostAsync(store, redis: true, publisher.Object, eventSource: events);
		DataStoreTableLogService logs = (DataStoreTableLogService)host.Services.GetRequiredService<IDataStoreTableLogService>();
		await RunFlushPassAsync(logs);
		KeyspaceId keyspace = new("idle-drain-" + Guid.NewGuid().ToString("N"));
		IDatabase db = host.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		DataStoreSegmentId old = new(0, (uint)(DateTimeOffset.UtcNow.AddMinutes(-20).ToUnixTimeSeconds() - 1_609_459_200), 0, 0);
		RedisKey pendingKey = $"s.Cid.{keyspace}.first.{old}";
		await db.StringSetAsync($"current.Cid.{keyspace}.first", old.ToString());
		IDataStoreTableLog log = logs.GetLogFor(keyspace, TableType.Cid, "first");
		publisher.Setup(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>())).Returns(async (DataStoreNewSegmentIdMessage message) =>
		{
			// Complete an insert that selected the old key before the empty-hash observation.
			await db.HashSetAsync(pendingKey, Key(1).ToByteArray(), new byte[] { 1 });
			await db.KeyExpireAsync(pendingKey, TimeSpan.FromMinutes(30));
			await events.PublishMessageAsync(message);
			if (failAnnouncement)
			{
				throw new IOException("announcement failed after delayed insert");
			}
		});
		try
		{
			if (failAnnouncement)
			{
				await Assert.ThrowsExactlyAsync<IOException>(() => log.FlushAsync());
				publisher.Setup(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>())).Returns(Task.CompletedTask);
			}
			await log.FlushAsync();
			Assert.IsFalse(await db.KeyExistsAsync(pendingKey));
			await AssertReplayedValuesAsync(store, keyspace, 1);
		}
		finally
		{
			publisher.Setup(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>())).Returns(Task.CompletedTask);
		}
	}

	[TestMethod]
	public async Task StaleRedisReannouncementDoesNotRewindWritersAsync()
	{
		BlockingStore store = new();
		LocalCloudEventPublisher events = new();
		Mock<ICloudEventPublisher> firstPublisher = new();
		Mock<ICloudEventPublisher> secondPublisher = new();
		firstPublisher.Setup(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>()))
			.Returns((DataStoreNewSegmentIdMessage message) => events.PublishMessageAsync(message));
		secondPublisher.Setup(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>()))
			.Returns((DataStoreNewSegmentIdMessage message) => events.PublishMessageAsync(message));
		IHost firstHost = await CreateHostAsync(store, redis: true, firstPublisher.Object, eventSource: events);
		IHost secondHost = await CreateHostAsync(store, redis: true, secondPublisher.Object, eventSource: events);
		DataStoreTableLogService firstLogs = (DataStoreTableLogService)firstHost.Services.GetRequiredService<IDataStoreTableLogService>();
		DataStoreTableLogService secondLogs = (DataStoreTableLogService)secondHost.Services.GetRequiredService<IDataStoreTableLogService>();
		await RunFlushPassAsync(firstLogs);
		await RunFlushPassAsync(secondLogs);
		KeyspaceId keyspace = new("late-announcement-" + Guid.NewGuid().ToString("N"));
		IDataStoreTableLog first = firstLogs.GetLogFor(keyspace, TableType.Cid, "first");
		IDatabase db = firstHost.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		RedisKey currentKey = $"current.Cid.{keyspace}.first";
		await first.InsertAsync(Key(1), new byte[] { 1 });
		TaskCompletionSource announcementEntered = Signal();
		TaskCompletionSource releaseAnnouncement = Signal();
		Task? staleFlush = null;
		try
		{
			firstPublisher.Setup(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>())).ThrowsAsync(new IOException("failed rotation announcement"));
			await Assert.ThrowsExactlyAsync<IOException>(() => first.FlushAsync());
			RedisValue middle = await db.StringGetAsync(currentKey);
			IDataStoreTableLog second = secondLogs.GetLogFor(keyspace, TableType.Cid, "first");
			await second.InsertAsync(Key(2), new byte[] { 2 });
			firstPublisher.Setup(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>())).Returns(async (DataStoreNewSegmentIdMessage message) =>
			{
				announcementEntered.TrySetResult();
				await releaseAnnouncement.Task.WaitAsync(s_timeout);
				await events.PublishMessageAsync(message);
			});
			staleFlush = first.FlushAsync();
			await announcementEntered.Task.WaitAsync(s_timeout);
			await second.FlushAsync();
			RedisValue newest = await db.StringGetAsync(currentKey);
			Assert.AreNotEqual(middle, newest);
			releaseAnnouncement.TrySetResult();
			await staleFlush.WaitAsync(s_timeout);
			await first.InsertAsync(Key(3), new byte[] { 3 });
			Assert.IsTrue(await db.HashExistsAsync($"s.Cid.{keyspace}.first.{newest}", Key(3).ToByteArray()));
			Assert.IsFalse(await db.KeyExistsAsync($"s.Cid.{keyspace}.first.{middle}"));
			await first.FlushAsync();
			await AssertReplayedValuesAsync(store, keyspace, 1, 2, 3);
		}
		finally
		{
			releaseAnnouncement.TrySetResult();
			firstPublisher.Setup(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>())).Returns(Task.CompletedTask);
			if (staleFlush != null)
			{
				await staleFlush.WaitAsync(s_timeout);
			}
		}
	}

	[TestMethod]
	public async Task RedisNotificationDuringInitialLookupDoesNotRestoreObsoleteSegmentAsync()
	{
		BlockingStore store = new();
		LocalCloudEventPublisher events = new();
		Mock<ICloudEventPublisher> publisher = new();
		IHost host = await CreateHostAsync(store, redis: true, publisher.Object, eventSource: events);
		DataStoreTableLogService logs = (DataStoreTableLogService)host.Services.GetRequiredService<IDataStoreTableLogService>();
		await RunFlushPassAsync(logs);
		KeyspaceId keyspace = new("lookup-notification-" + Guid.NewGuid().ToString("N"));
		IDatabase db = host.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		DataStoreSegmentId newest = DataStoreSegmentId.NewId();
		DataStoreSegmentId? obsolete = null;
		publisher.Setup(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>())).Returns(async (DataStoreNewSegmentIdMessage message) =>
		{
			obsolete = message.NewSegmentId;
			await db.StringSetAsync($"current.Cid.{keyspace}.first", newest.ToString());
			await events.PublishMessageAsync(new DataStoreNewSegmentIdMessage(keyspace, TableType.Cid, "first", newest));
		});
		IDataStoreTableLog log = logs.GetLogFor(keyspace, TableType.Cid, "first");
		try
		{
			await log.InsertAsync(Key(1), new byte[] { 1 });
			Assert.IsNotNull(obsolete);
			Assert.IsTrue(await db.HashExistsAsync($"s.Cid.{keyspace}.first.{newest}", Key(1).ToByteArray()));
			Assert.IsFalse(await db.KeyExistsAsync($"s.Cid.{keyspace}.first.{obsolete}"));
		}
		finally
		{
			publisher.Setup(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>())).Returns(Task.CompletedTask);
		}
		await log.FlushAsync();
		await AssertReplayedValuesAsync(store, keyspace, 1);
	}

	[TestMethod]
	public async Task DroppingRedisPartitionPreservesDottedSiblingAsync()
	{
		BlockingStore store = new();
		IHost host = await CreateHostAsync(store, redis: true);
		DataStoreTableLogService logs = (DataStoreTableLogService)host.Services.GetRequiredService<IDataStoreTableLogService>();
		await RunFlushPassAsync(logs);
		KeyspaceId keyspace = new("drop-sibling-" + Guid.NewGuid().ToString("N"));
		IDataStoreTableLog dropped = logs.GetLogFor(keyspace, TableType.Cid, "first");
		IDataStoreTableLog sibling = logs.GetLogFor(keyspace, TableType.Cid, "first.other");
		await dropped.InsertAsync(Key(1), new byte[] { 1 });
		await sibling.InsertAsync(Key(2), new byte[] { 2 });
		IDatabase db = host.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		RedisValue siblingSegment = await db.StringGetAsync($"current.Cid.{keyspace}.first.other");
		await dropped.DropPartitionAsync(default);
		Assert.IsNull(await dropped.ReadRecentValueAsync(Key(1)));
		CollectionAssert.AreEqual(new byte[] { 2 }, await sibling.ReadRecentValueAsync(Key(2)));
		Assert.IsTrue(await db.HashExistsAsync($"s.Cid.{keyspace}.first.other.{siblingSegment}", Key(2).ToByteArray()));
		await sibling.FlushAsync();
		using FilesystemDataStoreTableLog reader = CreateReader(store, keyspace, "first.other", TableType.Cid);
		await reader.DownloadLogSegmentAsync(DataStoreSegmentId.Parse(siblingSegment.ToString()), default);
		List<byte> replayed = new();
		await foreach ((DataStoreSegmentId _, DataStorePartitionKey key, byte[] payload) in reader.GetEntriesAsync())
		{
			Assert.AreEqual(Key(2), key);
			CollectionAssert.AreEqual(new byte[] { 2 }, payload);
			replayed.Add(payload[0]);
		}
		CollectionAssert.AreEqual(new byte[] { 2 }, replayed);
	}

	[TestMethod]
	public async Task RedisRotationAnnouncementIsRetriedWithoutRotatingAgainAsync()
	{
		BlockingStore store = new();
		Mock<ICloudEventPublisher> publisher = new();
		IHost host = await CreateHostAsync(store, redis: true, publisher.Object);
		DataStoreTableLogService logs = (DataStoreTableLogService)host.Services.GetRequiredService<IDataStoreTableLogService>();
		await RunFlushPassAsync(logs);
		KeyspaceId keyspace = new("announce-" + Guid.NewGuid().ToString("N"));
		IDataStoreTableLog log = logs.GetLogFor(keyspace, TableType.Cid, "first");
		await log.InsertAsync(Key(1), new byte[] { 1 });
		publisher.Setup(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>())).ThrowsAsync(new IOException("announcement failed"));
		try
		{
			await Assert.ThrowsExactlyAsync<IOException>(() => log.FlushAsync());
			IDatabase db = host.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
			RedisKey currentKey = $"current.Cid.{keyspace}.first";
			RedisValue rotated = await db.StringGetAsync(currentKey);
			publisher.Setup(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>())).Returns(Task.CompletedTask);
			await log.FlushAsync();
			Assert.AreEqual(rotated, await db.StringGetAsync(currentKey));
			publisher.Verify(p => p.PublishMessageAsync(It.Is<DataStoreNewSegmentIdMessage>(m => m.NewSegmentId.ToString() == rotated.ToString())), Times.Exactly(2));
			await AssertReplayedValuesAsync(store, keyspace, 1);
		}
		finally
		{
			publisher.Setup(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>())).Returns(Task.CompletedTask);
		}
	}

	[TestMethod]
	public async Task DroppedRedisPartitionDoesNotRestorePendingRecordsAsync()
	{
		BlockingStore store = new();
		IHost host = await CreateHostAsync(store, redis: true);
		DataStoreTableLogService logs = (DataStoreTableLogService)host.Services.GetRequiredService<IDataStoreTableLogService>();
		await RunFlushPassAsync(logs);
		KeyspaceId keyspace = new("drop-" + Guid.NewGuid().ToString("N"));
		IDataStoreTableLog log = logs.GetLogFor(keyspace, TableType.Cid, "first");
		await log.InsertAsync(Key(1), new byte[] { 1 });
		await logs.GetLogFor(keyspace, TableType.Cid, "second").InsertAsync(Key(3), new byte[] { 3 });
		store.BeforePut = _ => throw new IOException("failed before drop");
		try
		{
			await Assert.ThrowsExactlyAsync<IOException>(() => log.FlushAsync());
		}
		finally
		{
			store.BeforePut = null;
		}
		await log.InsertAsync(Key(2), new byte[] { 2 });
		await log.DropPartitionAsync(default);
		Assert.IsNull(await log.ReadRecentValueAsync(Key(1)));
		Assert.IsNull(await log.ReadRecentValueAsync(Key(2)));
		IDatabase db = host.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		Assert.IsFalse(await db.KeyExistsAsync($"current.Cid.{keyspace}.first"));
		Assert.IsTrue(await db.KeyExistsAsync($"current.Cid.{keyspace}.second"));
		IHost replacement = await CreateHostAsync(store, redis: true);
		IDataStoreTableLog recreated = replacement.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, TableType.Cid, "first");
		await recreated.FlushAsync();
		await recreated.InsertAsync(Key(4), new byte[] { 4 });
		await recreated.FlushAsync();
		await AssertReplayedValuesAsync(store, keyspace, 4);
	}

	private async Task AssertReplayedValuesAsync(BlockingStore store, KeyspaceId keyspace, params byte[] expected)
	{
		using FilesystemDataStoreTableLog reader = CreateReader(store, keyspace, "first", TableType.Cid);
		foreach (string path in store.Inner.StoredPaths.Where(path => path.StartsWith($"Objects/Cid/{keyspace}/first/", StringComparison.Ordinal)))
		{
			await reader.DownloadLogSegmentAsync(DataStoreSegmentId.Parse(Path.GetFileNameWithoutExtension(path)), default);
		}
		List<byte> values = new();
		await foreach ((DataStoreSegmentId _, DataStorePartitionKey key, byte[] payload) in reader.GetEntriesAsync())
		{
			Assert.AreEqual(1, payload.Length);
			Assert.AreEqual(Key(payload[0]), key);
			values.Add(payload[0]);
		}
		CollectionAssert.AreEquivalent(expected, values);
	}

	[TestMethod]
	public async Task NewRedisWriterJoinsRotatedSegmentAsync()
	{
		BlockingStore store = new();
		Mock<ICloudEventPublisher> publisher = new();
		IHost firstHost = await CreateHostAsync(store, redis: true, publisher.Object);
		IHost secondHost = await CreateHostAsync(store, redis: true, publisher.Object);
		DataStoreTableLogService firstLogs = (DataStoreTableLogService)firstHost.Services.GetRequiredService<IDataStoreTableLogService>();
		DataStoreTableLogService secondLogs = (DataStoreTableLogService)secondHost.Services.GetRequiredService<IDataStoreTableLogService>();
		await RunFlushPassAsync(firstLogs);
		await RunFlushPassAsync(secondLogs);
		KeyspaceId keyspace = new("allocate-" + Guid.NewGuid().ToString("N"));
		IDatabase db = firstHost.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		RedisKey currentKey = $"current.Blob.{keyspace}.first";
		IDataStoreTableLog first = firstLogs.GetLogFor(keyspace, TableType.Blob, "first");
		await first.InsertAsync(Key(1), new byte[] { 1 });
		RedisValue original = await db.StringGetAsync(currentKey);
		await first.FlushAsync();
		RedisValue rotated = await db.StringGetAsync(currentKey);
		Assert.AreNotEqual(original, rotated);
		await secondLogs.GetLogFor(keyspace, TableType.Blob, "first").InsertAsync(Key(2), new byte[] { 2 });
		Assert.AreEqual(rotated, await db.StringGetAsync(currentKey));
		Assert.IsTrue(await db.HashExistsAsync($"s.Blob.{keyspace}.first.{rotated}", Key(2).ToByteArray()));
		publisher.Verify(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>()), Times.Exactly(2));
	}

	[TestMethod]
	public async Task RedisAllocationFailureDoesNotPublishOrPoisonRetryAsync()
	{
		BlockingStore store = new();
		Mock<ICloudEventPublisher> publisher = new();
		IHost host = await CreateHostAsync(store, redis: true, publisher.Object);
		DataStoreTableLogService logs = (DataStoreTableLogService)host.Services.GetRequiredService<IDataStoreTableLogService>();
		await RunFlushPassAsync(logs);
		KeyspaceId keyspace = new("allocate-" + Guid.NewGuid().ToString("N"));
		IDatabase db = host.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		RedisKey currentKey = $"current.Blob.{keyspace}.first";
		IDataStoreTableLog log = logs.GetLogFor(keyspace, TableType.Blob, "first");
		await db.HashSetAsync(currentKey, "invalid", "type");
		try
		{
			await Assert.ThrowsAsync<RedisServerException>(() => log.InsertAsync(Key(1), new byte[] { 1 }));
			publisher.Verify(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>()), Times.Never);
		}
		finally
		{
			await db.KeyDeleteAsync(currentKey);
		}
		await log.InsertAsync(Key(1), new byte[] { 1 });
		RedisValue segment = await db.StringGetAsync(currentKey);
		Assert.IsTrue(await db.HashExistsAsync($"s.Blob.{keyspace}.first.{segment}", Key(1).ToByteArray()));
		publisher.Verify(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>()), Times.Once);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task NewWritesUploadAndReplayWhileRemoteRetentionIsBlockedAsync(bool redis)
	{
		BlockingStore store = new();
		IHost host = await CreateHostAsync(store, redis);
		DataStoreTableLogService logs = (DataStoreTableLogService)host.Services.GetRequiredService<IDataStoreTableLogService>();
		DataStoreRetentionService retention = host.Services.GetRequiredService<DataStoreRetentionService>();
		KeyspaceId keyspace = new("flush-" + Guid.NewGuid().ToString("N"));
		IDataStoreTableLog first = logs.GetLogFor(keyspace, TableType.Blob, "first");
		IDataStoreTableLog second = logs.GetLogFor(keyspace, TableType.Blob, "second");
		// Wait for the immediate startup polls before installing the controlled delete.
		await RunFlushPassAsync(logs);
		store.BlockDeletes = true;
		Task cleanup = RunRetentionPassAsync(retention);
		try
		{
			await store.DeleteEntered.Task.WaitAsync(s_timeout);
			for (byte batch = 1; batch <= 2; batch++)
			{
				await first.InsertAsync(Key(batch), new byte[] { batch });
				await second.InsertAsync(Key(batch), new byte[] { batch });
				await RunFlushPassAsync(logs);
			}
			Assert.IsFalse(cleanup.IsCompleted);
			foreach (string prefix in new[] { "first", "second" })
			{
				using FilesystemDataStoreTableLog reader = CreateReader(store, keyspace, prefix);
				foreach (string path in store.Inner.StoredPaths.Where(p => p.StartsWith($"Objects/Blob/{keyspace}/{prefix}/", StringComparison.Ordinal)))
				{
					await reader.DownloadLogSegmentAsync(DataStoreSegmentId.Parse(Path.GetFileNameWithoutExtension(path)), default);
				}
				List<byte> values = new();
				await foreach ((DataStoreSegmentId _, DataStorePartitionKey _, byte[] value) in reader.GetEntriesAsync())
				{
					values.Add(value[0]);
				}
				CollectionAssert.AreEquivalent(new byte[] { 1, 2 }, values);
			}
		}
		finally
		{
			store.ReleaseDelete.TrySetResult();
			await cleanup.WaitAsync(s_timeout);
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task RedisConcurrentFlushProtectsMaterializationAndReleasesAfterFailureAsync(bool failUpload)
	{
		BlockingStore store = new();
		IHost host = await CreateHostAsync(store, redis: true);
		IDataStoreTableLogService logs = host.Services.GetRequiredService<IDataStoreTableLogService>();
		KeyspaceId keyspace = new("flush-" + Guid.NewGuid().ToString("N"));
		IDataStoreTableLog log = logs.GetLogFor(keyspace, TableType.Blob, "first");
		await RunFlushPassAsync((DataStoreTableLogService)logs);
		await log.InsertAsync(Key(1), new byte[] { 1 });
		TaskCompletionSource entered = Signal(), release = Signal();
		int calls = 0;
		string? uploading = null;
		store.BeforePut = async file =>
		{
			if (Interlocked.Increment(ref calls) == 1)
			{
				uploading = file.FullName;
				File.SetLastWriteTimeUtc(file.FullName, DateTime.UtcNow.AddDays(-100));
				entered.TrySetResult();
				await release.Task;
				if (failUpload)
				{
					throw new IOException("injected Redis segment upload failure");
				}
			}
		};
		Task first = log.FlushAsync();
		try
		{
			await entered.Task.WaitAsync(s_timeout);
			await log.InsertAsync(Key(2), new byte[] { 2 });
			Task second = log.FlushAsync();
			Assert.IsFalse(second.IsCompleted);
			Assert.AreEqual(0, await log.RunGarbageCollectionAsync(default));
			Assert.IsTrue(File.Exists(uploading));
			release.TrySetResult();
			await first.WaitAsync(s_timeout);
			await second.WaitAsync(s_timeout);
			Assert.AreEqual(1, await log.RunGarbageCollectionAsync(default));
			Assert.AreEqual(2, store.Inner.StoredPaths.Count);
		}
		finally
		{
			release.TrySetResult();
		}
	}

	[TestMethod]
	public async Task UnfinalizedValueKeepsOneHourTtlAndFinalizesOnPodWithoutReplayAsync()
	{
		BlockingStore store = new();
		IHost writer = await CreateHostAsync(store, redis: true);
		writer.Services.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue.RedisValueTTLReductionEnabled = false;
		IHost reader = await CreateHostAsync(store, redis: true);
		NamespaceId ns = new("flush-" + Guid.NewGuid().ToString("N"));
		BucketId bucket = new("bucket");
		RefId key = RefId.FromName("delayed-finalize");
		byte[] payload = new byte[] { 1, 2, 3 };
		BlobId hash = BlobId.FromBlob(payload);
		IReferencesStore writerRefs = writer.Services.GetRequiredService<IReferencesStore>();
		IReferencesStore readerRefs = reader.Services.GetRequiredService<IReferencesStore>();
		DataStoreTableLogService logs = (DataStoreTableLogService)writer.Services.GetRequiredService<IDataStoreTableLogService>();
		await writerRefs.PutAsync(ns, bucket, key, hash, payload, isFinalized: false);
		await RunFlushPassAsync(logs);
		await RunRetentionPassAsync(writer.Services.GetRequiredService<DataStoreRetentionService>());
		await RunFlushPassAsync(logs);

		IConnectionMultiplexer connection = writer.Services.GetRequiredService<IConnectionMultiplexer>();
		TimeSpan? remaining = await connection.GetDatabase().KeyTimeToLiveAsync($"v.Ref.{KeyspaceId.FromNamespace(ns)}.{bucket}.{DataStoreRefRecord.GetPartitionKey(key)}");
		Assert.IsNotNull(remaining);
		Assert.IsTrue(remaining.Value > TimeSpan.FromMinutes(59) && remaining.Value <= TimeSpan.FromHours(1), "Flush and retention must preserve the configured hour when TTL reduction is disabled.");
		// Both hosts were started before this write, and cloud events are disabled. Suppress lazy remote
		// enumeration as well so the second pod must discover the unfinalized value in Redis.
		store.HideSegments = true;
		RefRecord? before = await readerRefs.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None);
		Assert.IsNotNull(before);
		Assert.IsFalse(before.IsFinalized);
		Assert.AreEqual(0, store.Inner.FetchedPaths.Count);
		await readerRefs.FinalizeAsync(ns, bucket, key, hash);
		RefRecord? after = await readerRefs.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None);
		Assert.IsNotNull(after);
		Assert.IsTrue(after.IsFinalized);
		CollectionAssert.AreEqual(payload, after.InlinePayload);
	}

	[TestMethod]
	[DataRow(TableType.Blob)]
	[DataRow(TableType.Cid)]
	[DataRow(TableType.Ref)]
	public async Task UploadedRedisValuesExpireAfterFiveMinuteGraceAsync(TableType type)
	{
		BlockingStore store = new BlockingStore();
		Mock<ICloudEventPublisher> publisher = new Mock<ICloudEventPublisher>();
		IHost host = await CreateHostAsync(store, redis: true, publisher.Object);
		DataStoreSettings settings = host.Services.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue;
		Assert.IsTrue(settings.RedisValueTTLReductionEnabled);
		KeyspaceId keyspace = new KeyspaceId("ttl-" + Guid.NewGuid().ToString("N"));
		IDataStoreTableLog log = host.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, type, "bucket");
		IDatabase db = host.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		RedisKey firstKey = $"v.{type}.{keyspace}.bucket.{Key(0)}";
		store.BeforePut = async _ => Assert.IsTrue(await db.KeyTimeToLiveAsync(firstKey) > TimeSpan.FromMinutes(59));
		bool announced = false;
		publisher.Setup(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentMessage>())).Returns(async () =>
		{
			Assert.IsTrue(await db.KeyTimeToLiveAsync(firstKey) > TimeSpan.FromMinutes(59));
			announced = true;
		});
		// Cross more than one expiry-update batch, including empty tombstones.
		for (byte index = 0; index < 70; index++)
		{
			await log.InsertAsync(Key(index), index == 0 ? Array.Empty<byte>() : new byte[] { index, 0, 255 });
		}
		await log.FlushAsync();
		Assert.IsTrue(announced);
		for (byte index = 0; index < 70; index++)
		{
			RedisKey valueKey = $"v.{type}.{keyspace}.bucket.{Key(index)}";
			TimeSpan? ttl = await db.KeyTimeToLiveAsync(valueKey);
			Assert.AreEqual(RedisType.String, await db.KeyTypeAsync(valueKey));
			Assert.IsTrue(ttl > TimeSpan.FromMinutes(4) && ttl <= TimeSpan.FromMinutes(5));
			if (index == 0)
			{
				CollectionAssert.AreEqual(Array.Empty<byte>(), (byte[]?)(await db.StringGetAsync(valueKey)));
			}
			else
			{
				CollectionAssert.AreEqual(new byte[] { index, 0, 255 }, await log.ReadRecentValueAsync(Key(index)));
			}
		}
	}

	[TestMethod]
	[DataRow("overwrite")]
	[DataRow("tombstone")]
	[DataRow("delete")]
	[DataRow("shorter")]
	[DataRow("persistent")]
	[DataRow("identical")]
	public async Task TtlReductionHonorsConcurrentRedisStateAsync(string operation)
	{
		BlockingStore store = new BlockingStore();
		IHost host = await CreateHostAsync(store, redis: true);
		host.Services.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue.RedisValueTTLReductionEnabled = true;
		KeyspaceId keyspace = new KeyspaceId("ttl-race-" + Guid.NewGuid().ToString("N"));
		IDataStoreTableLog log = host.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, TableType.Ref, "bucket");
		IDatabase db = host.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		RedisKey valueKey = $"v.Ref.{keyspace}.bucket.{Key(1)}";
		byte[] original = new byte[] { 1, 0, 255 };
		await log.InsertAsync(Key(1), original);
		store.BeforePut = async _ =>
		{
			switch (operation)
			{
				case "overwrite":
					await log.InsertAsync(Key(1), new byte[] { 2 });
					break;
				case "tombstone":
					await log.InsertAsync(Key(1), Array.Empty<byte>());
					break;
				case "delete":
					await db.KeyDeleteAsync(valueKey);
					break;
				case "shorter":
					await db.KeyExpireAsync(valueKey, TimeSpan.FromSeconds(30));
					break;
				case "persistent":
					await db.KeyPersistAsync(valueKey);
					break;
				case "identical":
					await log.InsertAsync(Key(1), original);
					break;
			}
		};
		await log.FlushAsync();
		store.BeforePut = null;
		TimeSpan? remaining = await db.KeyTimeToLiveAsync(valueKey);
		byte[]? current = await log.ReadRecentValueAsync(Key(1));
		switch (operation)
		{
			case "overwrite":
			case "tombstone":
				Assert.IsTrue(remaining > TimeSpan.FromMinutes(59));
				CollectionAssert.AreEqual(operation == "overwrite" ? new byte[] { 2 } : Array.Empty<byte>(), (byte[]?)(await db.StringGetAsync(valueKey)));
				break;
			case "delete":
				Assert.IsNull(current);
				break;
			case "persistent":
				Assert.IsNull(remaining);
				CollectionAssert.AreEqual(original, current);
				await db.KeyDeleteAsync(valueKey);
				break;
			default:
				Assert.IsTrue(remaining > TimeSpan.Zero && remaining <= TimeSpan.FromSeconds(operation == "shorter" ? 30 : 300));
				CollectionAssert.AreEqual(original, current);
				break;
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task UploadOrAnnouncementFailureRetainsOneHourTtlAsync(bool failAnnouncement)
	{
		BlockingStore store = new BlockingStore();
		Mock<ICloudEventPublisher> publisher = new Mock<ICloudEventPublisher>();
		IHost host = await CreateHostAsync(store, redis: true, publisher.Object);
		host.Services.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue.RedisValueTTLReductionEnabled = true;
		KeyspaceId keyspace = new KeyspaceId("ttl-failure-" + Guid.NewGuid().ToString("N"));
		IDataStoreTableLog log = host.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, TableType.Ref, "bucket");
		await log.InsertAsync(Key(1), new byte[] { 1 });
		store.BeforePut = _ => failAnnouncement ? Task.CompletedTask : throw new IOException("upload failed");
		publisher.Setup(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentMessage>())).ThrowsAsync(new IOException("announcement failed"));
		try
		{
			await Assert.ThrowsExactlyAsync<IOException>(() => log.FlushAsync());
			IDatabase db = host.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
			Assert.IsTrue(await db.KeyTimeToLiveAsync($"v.Ref.{keyspace}.bucket.{Key(1)}") > TimeSpan.FromMinutes(59));
		}
		finally
		{
			store.BeforePut = null;
			publisher.Setup(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentMessage>())).Returns(Task.CompletedTask);
		}
	}

	[TestMethod]
	public async Task TtlReductionToggleCanChangeDuringUploadAsync()
	{
		BlockingStore store = new BlockingStore();
		IHost host = await CreateHostAsync(store, redis: true);
		DataStoreSettings settings = host.Services.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue;
		settings.RedisValueTTLReductionEnabled = true;
		KeyspaceId keyspace = new KeyspaceId("ttl-toggle-" + Guid.NewGuid().ToString("N"));
		IDataStoreTableLog log = host.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, TableType.Ref, "bucket");
		IDatabase db = host.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		RedisKey valueKey = $"v.Ref.{keyspace}.bucket.{Key(1)}";
		await log.InsertAsync(Key(1), new byte[] { 1 });
		store.BeforePut = _ =>
		{
			settings.RedisValueTTLReductionEnabled = false;
			return Task.CompletedTask;
		};
		await log.FlushAsync();
		Assert.IsTrue(await db.KeyTimeToLiveAsync(valueKey) > TimeSpan.FromMinutes(59));
		store.BeforePut = null;
		settings.RedisValueTTLReductionEnabled = true;
		await log.InsertAsync(Key(1), new byte[] { 2 });
		await log.FlushAsync();
		Assert.IsTrue(await db.KeyTimeToLiveAsync(valueKey) <= TimeSpan.FromMinutes(5));
		settings.RedisValueTTLReductionEnabled = false;
		Assert.IsTrue(await db.KeyTimeToLiveAsync(valueKey) <= TimeSpan.FromMinutes(5));
		await log.InsertAsync(Key(1), new byte[] { 3 });
		await log.FlushAsync();
		Assert.IsTrue(await db.KeyTimeToLiveAsync(valueKey) > TimeSpan.FromMinutes(59));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task DelayedFinalizeUsesReplayedSegmentAfterRedisExpiryAsync(bool paged)
	{
		BlockingStore store = new BlockingStore();
		IHost writer = await CreateHostAsync(store, redis: true, paged: paged);
		IHost reader = await CreateHostAsync(store, redis: true, paged: paged);
		writer.Services.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue.RedisValueTTLReductionEnabled = true;
		NamespaceId ns = new NamespaceId("ttl-finalize-" + Guid.NewGuid().ToString("N"));
		KeyspaceId keyspace = KeyspaceId.FromNamespace(ns);
		BucketId bucket = new BucketId("bucket");
		RefId key = RefId.FromName("delayed");
		byte[] attachment = new byte[1024];
		BlobId attachmentId = BlobId.FromBlob(attachment);
		CbWriter cb = new CbWriter();
		cb.BeginObject();
		cb.WriteString("large", new string('x', 8192));
		cb.WriteBinaryAttachment("attachment", attachmentId.AsIoHash());
		cb.EndObject();
		CbObject payload = cb.ToObject();
		BlobId hash = BlobId.FromBlob(payload.GetView().ToArray());
		RefWriteResult putResult = await writer.Services.GetRequiredService<IRefService>().PutAsync(ns, bucket, key, hash, payload);
		CollectionAssert.AreEqual(new ContentHash[] { attachmentId }, putResult.Needs);
		await writer.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, TableType.Ref, bucket.ToString()).FlushAsync();
		IDatabase db = writer.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		RedisKey valueKey = $"v.Ref.{keyspace}.{bucket}.{DataStoreRefRecord.GetPartitionKey(key)}";
		Assert.IsTrue(await db.KeyTimeToLiveAsync(valueKey) <= TimeSpan.FromMinutes(5));
		// Drive the normal download/replay path before expiry; the feature deliberately relies on propagation.
		foreach (string path in store.Inner.StoredPaths.Where(path => path.StartsWith($"Objects/Ref/{keyspace}/{bucket}/", StringComparison.Ordinal)))
		{
			DataStoreSegmentId segment = DataStoreSegmentId.Parse(Path.GetFileNameWithoutExtension(path));
			await reader.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, TableType.Ref, bucket.ToString()).DownloadLogSegmentAsync(segment, default);
			await reader.Services.GetRequiredService<IDataStoreTableService>().IncrementallyHydratePrefixAsync(TableType.Ref, keyspace, bucket.ToString(), segment, default);
		}
		await db.KeyExpireAsync(valueKey, TimeSpan.FromMilliseconds(1));
		using CancellationTokenSource timeout = new CancellationTokenSource(s_timeout);
		while (await db.KeyExistsAsync(valueKey))
		{
			await Task.Delay(10, timeout.Token);
		}
		await reader.Services.GetRequiredService<IBlobService>().PutObjectAsync(ns, attachment, attachmentId);
		RefWriteResult finalizeResult = await reader.Services.GetRequiredService<IRefService>().FinalizeAsync(ns, bucket, key, hash);
		Assert.IsTrue(finalizeResult.IsComplete);
		RefRecord? finalized = await reader.Services.GetRequiredService<IReferencesStore>().TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None);
		Assert.IsNotNull(finalized);
		Assert.IsTrue(finalized.IsFinalized);
		Assert.AreEqual(hash, finalized.BlobIdentifier);
		CollectionAssert.AreEqual(payload.GetView().ToArray(), finalized.InlinePayload);
	}

	private static async Task RunRetentionPassAsync(DataStoreRetentionService retention)
	{
		// The initial hosted poll can win the sweep gate. Join the controlled work through a later
		// pass instead of treating a skipped direct invocation as completed retention.
		using CancellationTokenSource timeout = new(s_timeout);
		while (!await retention.OnPollAsync(retention.State, timeout.Token))
		{
			await Task.Delay(10, timeout.Token);
		}
	}

	private static async Task RunFlushPassAsync(DataStoreTableLogService logs)
	{
		using CancellationTokenSource timeout = new(s_timeout);
		while (!await logs.OnPollAsync(logs.State, timeout.Token))
		{
			await Task.Delay(10, timeout.Token);
		}
	}

	private async Task<IHost> CreateHostAsync(BlockingStore store, bool redis, ICloudEventPublisher? publisher = null, bool paged = false, ILogger<RedisDataStoreTableLog>? segmentLogger = null, ICloudEventSource? eventSource = null, bool automaticFlush = true)
	{
		string? connection = redis ? RedisConnection() : null;
		string root = Directory.CreateTempSubdirectory("datastore-flush-integration-").FullName;
		_roots.Add(root);
		Dictionary<string, string?> settings = new()
		{
			["UnrealCloudDDC:ReferencesDbImplementation"] = "DataStore",
			["UnrealCloudDDC:ContentIdStoreImplementation"] = "DataStore",
			["UnrealCloudDDC:BlobIndexImplementation"] = "DataStore",
			["UnrealCloudDDC:ReplicationLogWriterImplementation"] = "Memory",
			["UnrealCloudDDC:StorageImplementations:0"] = "Memory",
			["UnrealCloudDDC:DataStoreImplementation"] = redis ? "Redis" : "Filesystem",
			["UnrealCloudDDC:EventImplementation"] = "Local",
			["DataStore:Enabled"] = "true",
			["DataStore:RootDir"] = root,
			["DataStore:RebuildCron"] = "0 0 30 2 *",
			["DataStore:BlockPartitions:Enabled"] = paged.ToString(),
			["DataStore:BlockPartitions:PayloadPaging:Enabled"] = paged.ToString(),
			["DataStore:BlockPartitions:PayloadPaging:RootDir"] = Path.Combine(root, "pages"),
			["CacheRef:Enabled"] = "false",
			["Redis:Enabled"] = redis.ToString(),
			["Redis:ConnectionString"] = connection,
			["PayloadBuffering:FilesystemTempPayloadRoot"] = Path.Combine(root, "temp")
		};
		IConfigurationRoot configuration = new ConfigurationBuilder().AddJsonFile("appsettings.Testing.json", true).AddInMemoryCollection(settings).Build();
		Serilog.Core.Logger logger = new LoggerConfiguration().ReadFrom.Configuration(configuration).CreateLogger();
		IHost host = TrackHost(new HostBuilder().ConfigureWebHost(web => web.UseTestServer().UseConfiguration(configuration).UseEnvironment("Testing")
			.ConfigureServices(services => services.AddSerilog(logger, dispose: true)).UseStartup<JupiterStartup>()
			.ConfigureTestServices(services =>
			{
				services.AddSingleton<IDataStoreObjectStore>(store);
				if (!automaticFlush)
				{
					services.AddSingleton<IDataStoreTableLogService, ManuallyFlushedTableLogService>();
				}
				if (segmentLogger != null)
				{
					services.AddSingleton(segmentLogger);
				}
				// Withhold notifications to make delayed replay explicit in these tests.
				services.AddSingleton(publisher ?? Mock.Of<ICloudEventPublisher>());
				services.AddSingleton(eventSource ?? Mock.Of<ICloudEventSource>());
				Mock<INamespacePolicyResolver> policies = new();
				policies.Setup(p => p.GetPoliciesForNs(It.IsAny<NamespaceId>())).Returns(new NamespacePolicy());
				services.AddSingleton(policies.Object);
			})).Build());
		await host.StartAsync();
		IDataStoreTableLogService logs = host.Services.GetRequiredService<IDataStoreTableLogService>();
		_registries.Add(logs);
		List<IHostedService> hosted = host.Services.GetServices<IHostedService>().ToList();
		Assert.AreSame(logs, hosted.OfType<DataStoreTableLogService>().Single());
		Assert.IsTrue(hosted.FindIndex(s => s is DataStoreTableLogService) < hosted.FindIndex(s => s is DataStoreRetentionService));
		Assert.IsTrue(hosted.FindIndex(s => s is DataStoreRetentionService) < hosted.FindIndex(s => s is BlockMaintenanceService));
		return host;
	}

	private sealed class ManuallyFlushedTableLogService : DataStoreTableLogService
	{
		public ManuallyFlushedTableLogService(IServiceProvider provider, IDataStoreObjectStore objectStore, ICloudEventSource cloudEventSource,
			IOptionsMonitor<DataStoreSettings> settings, IOptionsMonitor<UnrealCloudDDCSettings> globalSettings, ILogger<DataStoreTableLogService> logger, Tracer tracer) : base(provider, objectStore, cloudEventSource, settings, globalSettings, logger, tracer)
		{
		}

		// Preserve hosted startup reconciliation and shutdown flushing, but let tests own each flush.
		protected override bool ShouldStartPolling() => false;
	}

	private FilesystemDataStoreTableLog CreateReader(IDataStoreObjectStore store, KeyspaceId keyspace, string prefix, TableType type = TableType.Blob)
	{
		string root = Directory.CreateTempSubdirectory("datastore-flush-replay-").FullName;
		_roots.Add(root);
		Mock<IOptionsMonitor<DataStoreSettings>> settings = new();
		settings.SetupGet(s => s.CurrentValue).Returns(new DataStoreSettings { RootDir = root });
		Mock<IOptionsMonitor<GCSettings>> gc = new();
		gc.SetupGet(s => s.CurrentValue).Returns(new GCSettings());
		return new FilesystemDataStoreTableLog(settings.Object, gc.Object, store, NullLogger<FilesystemDataStoreTableLog>.Instance, keyspace, type, prefix);
	}

	[TestCleanup]
	public async Task CleanupAsync()
	{
		try
		{
			await CleanupHostsAsync();
		}
		finally
		{
			List<IDataStoreTableLog> logs = _registries.SelectMany(registry => registry.GetAllLogs()).ToList();
			try
			{
				List<RedisDataStoreTableLog> redisLogs = logs.OfType<RedisDataStoreTableLog>().ToList();
				if (redisLogs.Count > 0)
				{
					await using ConnectionMultiplexer connection = await ConnectionMultiplexer.ConnectAsync(RedisConnection());
					IDatabase db = connection.GetDatabase();
					foreach (RedisDataStoreTableLog log in redisLogs)
					{
						await db.KeyDeleteAsync($"current.{log.Type}.{log.Keyspace}.{log.Prefix}");
						foreach (IServer server in connection.GetServers().Where(server => !server.IsReplica))
						{
							foreach (string keyPrefix in new[] { "s", "v", "flush" })
							{
								string partitionKeyPrefix = $"{keyPrefix}.{log.Type}.{log.Keyspace}.{log.Prefix}.";
								await foreach (RedisKey key in server.KeysAsync(db.Database, partitionKeyPrefix + "*"))
								{
									string keyText = key.ToString();
									if (keyText.StartsWith(partitionKeyPrefix, StringComparison.Ordinal) && keyText.LastIndexOf('.') == partitionKeyPrefix.Length - 1)
									{
										await db.KeyDeleteAsync(key);
									}
								}
							}
						}
					}
				}
			}
			finally
			{
				foreach (IDisposable log in logs.Cast<IDisposable>())
				{
					log.Dispose();
				}
				foreach (string root in _roots)
				{
					Directory.Delete(root, true);
				}
			}
		}
	}

	private sealed class SegmentLogger : ILogger<RedisDataStoreTableLog>
	{
		public ConcurrentQueue<(LogLevel Level, string Message)> Messages { get; } = new();
		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;
		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
		{
			Messages.Enqueue((logLevel, formatter(state, exception)));
		}
	}

	private sealed class BlockingStore : IDataStoreObjectStore
	{
		public InMemoryDataStoreObjectStore Inner { get; } = new();
		public TaskCompletionSource DeleteEntered { get; } = Signal();
		public TaskCompletionSource ReleaseDelete { get; } = Signal();
		public bool BlockDeletes { get; set; }
		public bool HideSegments { get; set; }
		public Func<FileInfo, Task>? BeforePut { get; set; }

		public async Task PutFileAsync(KeyspaceId keyspace, FileInfo localPath, string remotePath, CancellationToken cancellationToken)
		{
			if (BeforePut != null)
			{
				await BeforePut(localPath);
			}
			await Inner.PutFileAsync(keyspace, localPath, remotePath, cancellationToken);
		}

		public Task<bool> GetFileAsync(KeyspaceId keyspace, string remotePath, FileInfo localFile, CancellationToken token) => Inner.GetFileAsync(keyspace, remotePath, localFile, token);
		public IAsyncEnumerable<(KeyspaceId keyspace, string prefix)> EnumeratePrefixesAsync(TableType typeName, CancellationToken cancellationToken) => Inner.EnumeratePrefixesAsync(typeName, cancellationToken);

		public async IAsyncEnumerable<DataStoreFile> EnumerateFilesAsync(KeyspaceId keyspace, string remotePath, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			if (HideSegments)
			{
				yield break;
			}
			if (BlockDeletes)
			{
				yield return new DataStoreFile("expired.bulk", 0, DateTime.UtcNow.AddDays(-100));
			}
			await foreach (DataStoreFile file in Inner.EnumerateFilesAsync(keyspace, remotePath, cancellationToken))
			{
				yield return file;
			}
		}

		public async Task DeleteFilesAsync(KeyspaceId keyspace, string remotePath, CancellationToken cancellationToken)
		{
			if (BlockDeletes)
			{
				DeleteEntered.TrySetResult();
				await ReleaseDelete.Task.WaitAsync(cancellationToken);
			}
			await Inner.DeleteFilesAsync(keyspace, remotePath, cancellationToken);
		}
	}
}
