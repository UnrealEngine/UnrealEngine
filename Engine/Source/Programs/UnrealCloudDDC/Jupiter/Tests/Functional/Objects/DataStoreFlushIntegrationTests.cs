// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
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
		Assert.IsTrue(remaining.Value > TimeSpan.FromMinutes(59) && remaining.Value <= TimeSpan.FromHours(1), "Flush and retention must preserve the configured hour; do not shorten TTL after upload.");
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

	private async Task<IHost> CreateHostAsync(BlockingStore store, bool redis, ICloudEventPublisher? publisher = null)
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
