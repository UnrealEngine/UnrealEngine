// Copyright Epic Games, Inc. All Rights Reserved.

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
using Jupiter.DataStore;
using Jupiter.FunctionalTests.Replication;
using Jupiter.Implementation;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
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
		Assert.IsNotNull(ttl);
		Assert.IsTrue(ttl.Value > TimeSpan.FromMinutes(14) && ttl.Value <= TimeSpan.FromMinutes(15));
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
	public async Task ExistingRedisSegmentKeepsItsExpiryAndExpiredSegmentIsRecreatedAsync()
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
		Assert.IsNotNull(ttl);
		Assert.IsTrue(ttl.Value > TimeSpan.FromMinutes(2) && ttl.Value <= TimeSpan.FromMinutes(3), "Joining a segment must not renew its lifetime.");
		publisher.Verify(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>()), Times.Never);
		await db.KeyExpireAsync(currentKey, TimeSpan.Zero);
		Assert.IsFalse(await db.KeyExistsAsync(currentKey));
		await secondLogs.GetLogFor(keyspace, TableType.Blob, "first").InsertAsync(Key(2), new byte[] { 2 });
		Assert.AreNotEqual(existing.ToString(), (await db.StringGetAsync(currentKey)).ToString());
		ttl = await db.KeyTimeToLiveAsync(currentKey);
		Assert.IsNotNull(ttl);
		Assert.IsTrue(ttl.Value > TimeSpan.FromMinutes(14) && ttl.Value <= TimeSpan.FromMinutes(15));
		publisher.Verify(p => p.PublishMessageAsync(It.IsAny<DataStoreNewSegmentIdMessage>()), Times.Once);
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
			if (failUpload)
			{
				await Assert.ThrowsAsync<IOException>(() => first.WaitAsync(s_timeout));
			}
			else
			{
				await first.WaitAsync(s_timeout);
			}
			await second.WaitAsync(s_timeout);
			Assert.AreEqual(1, await log.RunGarbageCollectionAsync(default));
			Assert.AreEqual(failUpload ? 1 : 2, store.Inner.StoredPaths.Count);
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
		// Cross more than one expiry-update batch, and retain the existing handling of empty tombstones.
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
			if (index == 0)
			{
				// The existing flusher omits empty values; TTL reduction only covers serialized entries.
				Assert.IsTrue(ttl > TimeSpan.FromMinutes(59));
				CollectionAssert.AreEqual(Array.Empty<byte>(), (byte[]?)(await db.StringGetAsync(valueKey)));
			}
			else
			{
				Assert.IsTrue(ttl > TimeSpan.FromMinutes(4) && ttl <= TimeSpan.FromMinutes(5));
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
		await Assert.ThrowsExactlyAsync<IOException>(() => log.FlushAsync());
		store.BeforePut = null;
		IDatabase db = host.Services.GetRequiredService<IConnectionMultiplexer>().GetDatabase();
		Assert.IsTrue(await db.KeyTimeToLiveAsync($"v.Ref.{keyspace}.bucket.{Key(1)}") > TimeSpan.FromMinutes(59));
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
		(ContentId[] missingContent, BlobId[] missingBlobs) = await writer.Services.GetRequiredService<IRefService>().PutAsync(ns, bucket, key, hash, payload);
		Assert.AreEqual(0, missingContent.Length);
		CollectionAssert.AreEqual(new[] { attachmentId }, missingBlobs);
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
		(ContentId[] unresolved, BlobId[] absent) = await reader.Services.GetRequiredService<IRefService>().FinalizeAsync(ns, bucket, key, hash);
		Assert.AreEqual(0, unresolved.Length);
		Assert.AreEqual(0, absent.Length);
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

	private async Task<IHost> CreateHostAsync(BlockingStore store, bool redis, ICloudEventPublisher? publisher = null, bool paged = false)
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
				// Withhold notifications to make delayed replay explicit in these tests.
				services.AddSingleton(publisher ?? Mock.Of<ICloudEventPublisher>());
				services.AddSingleton(Mock.Of<ICloudEventSource>());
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
		await CleanupHostsAsync();
		foreach (IDataStoreTableLogService registry in _registries)
		{
			foreach (IDisposable log in registry.GetAllLogs().Cast<IDisposable>())
			{
				log.Dispose();
			}
		}
		foreach (string root in _roots)
		{
			Directory.Delete(root, true);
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
