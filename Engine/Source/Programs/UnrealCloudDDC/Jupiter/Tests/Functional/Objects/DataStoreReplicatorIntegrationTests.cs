// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Controllers;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using Moq.Contrib.HttpClient;
using Serilog;
using StackExchange.Redis;
using StackExchange.Redis.Profiling;
using Logger = Serilog.Core.Logger;

namespace Jupiter.FunctionalTests.Replication
{
	/// <summary>Verifies cross-pod Ref/CID merges, retries and replay through real Redis and S3.</summary>
	[TestClass]
	[DoNotParallelize]
	public class DataStoreReplicatorIntegrationTests : FunctionalTestBase
	{
		private const string TestNamespace = "test-datastore-replication-integration";

		private IHost? _host;
		private TestServer? Server { get; set; }
		private string? _redisConnectionString;
		private readonly KeyspaceId _keyspace = new("test-merge-live-" + Guid.NewGuid().ToString("N"));
		private readonly List<string> _roots = new();
		public TestContext TestContext { get; set; } = null!;

		[TestInitialize]
		public async Task SetupAsync()
		{
			_host = await CreateHostAsync();
			Server = _host.GetTestServer();
		}

		private async Task<IHost> CreateHostAsync()
		{
			string root = Directory.CreateTempSubdirectory("datastore-merge-live-").FullName;
			_roots.Add(root);
			IConfigurationRoot configuration = new ConfigurationBuilder()
				.AddJsonFile("appsettings.Testing.json", true)
				.AddInMemoryCollection(GetSettings(root))
				.AddEnvironmentVariables()
				.Build();

			_redisConnectionString = configuration["Redis:ConnectionString"];

			Logger logger = new LoggerConfiguration()
				.ReadFrom.Configuration(configuration)
				.CreateLogger();

			IHost host = TrackHost(new HostBuilder()
				.ConfigureWebHost(webHostBuilder =>
				{
					webHostBuilder.UseTestServer()
						.UseConfiguration(configuration)
						.UseEnvironment("Testing")
						.ConfigureServices(collection => collection.AddSerilog(logger, dispose: true))
						.UseStartup<JupiterStartup>()
						.ConfigureTestServices(services =>
						{
							services.AddSingleton<ILeaderElection>(new LeaderElectionStub(true));
							// Delay inter-pod notifications: recent Redis values must be sufficient before replay.
							services.AddSingleton(Mock.Of<ICloudEventPublisher>());
							services.AddSingleton(Mock.Of<ICloudEventSource>());
						});
				}).Build());

			await host.StartAsync();
			return host;
		}

		[TestCleanup]
		public async Task TeardownAsync()
		{
			try
			{
				if (Server != null)
				{
					IDataStoreObjectStore objects = Server.Services.GetRequiredService<IDataStoreObjectStore>();
					foreach (TableType type in new[] { TableType.Ref, TableType.Cid, TableType.ImportReceipt })
					{
						await objects.DeleteFilesAsync(_keyspace, $"Objects/{type}/{_keyspace}/", default);
					}
				}
			}
			finally
			{
				await CleanupHostsAsync();
				if (!string.IsNullOrEmpty(_redisConnectionString))
				{
					await using IConnectionMultiplexer connection = await ConnectionMultiplexer.ConnectAsync(_redisConnectionString);
					foreach (IServer server in connection.GetServers())
					{
						await foreach (RedisKey key in server.KeysAsync(pattern: $"*.{_keyspace}.*"))
						{
							await connection.GetDatabase().KeyDeleteAsync(key);
						}
					}
				}
				foreach (string root in _roots)
				{
					Directory.Delete(root, true);
				}
			}
		}

		private IEnumerable<KeyValuePair<string, string?>> GetSettings(string root)
		{
			return new[]
			{
				new KeyValuePair<string, string?>("UnrealCloudDDC:ReferencesDbImplementation", UnrealCloudDDCSettings.ReferencesDbImplementations.DataStore.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:ContentIdStoreImplementation", UnrealCloudDDCSettings.ContentIdStoreImplementations.DataStore.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:BlobIndexImplementation", UnrealCloudDDCSettings.BlobIndexImplementations.DataStore.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:ReplicationLogWriterImplementation", UnrealCloudDDCSettings.ReplicationLogWriterImplementations.Memory.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:StorageImplementations:0", UnrealCloudDDCSettings.StorageBackendImplementations.S3.ToString()),
				new KeyValuePair<string, string?>("DataStore:RootDir", root),
				new KeyValuePair<string, string?>("DataStore:Enabled", bool.FalseString),
				new KeyValuePair<string, string?>("S3:BucketName", $"tests-{TestNamespace}"),
				new KeyValuePair<string, string?>("S3:SiteBucketsPerStoragePool:default:test", $"tests-{TestNamespace}"),
				new KeyValuePair<string, string?>($"S3:SiteBucketsPerStoragePool:{_keyspace}:test", $"tests-{TestNamespace}"),
				new KeyValuePair<string, string?>($"Namespaces:Policies:{_keyspace}:StoragePool", _keyspace.ToString()),
				new KeyValuePair<string, string?>("DataStore:RefMergeWritesEnabled", bool.TrueString),
				new KeyValuePair<string, string?>("DataStore:DehydrationEnabled", bool.TrueString),
				new KeyValuePair<string, string?>("DataStore:BlockPartitions:Enabled", bool.TrueString),
				new KeyValuePair<string, string?>("DataStore:BlockPartitions:PayloadPaging:Enabled", bool.TrueString),
				new KeyValuePair<string, string?>("DataStore:BlockPartitions:PayloadPaging:RootDir", Path.Combine(root, "payloads")),
				new KeyValuePair<string, string?>("CacheRef:Enabled", bool.FalseString),
				new KeyValuePair<string, string?>("UnrealCloudDDC:DataStoreImplementation", UnrealCloudDDCSettings.DataStoreImplementations.Redis.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:EventImplementation", UnrealCloudDDCSettings.EventImplementations.Redis.ToString()),
				new KeyValuePair<string, string?>("Redis:Enabled", bool.TrueString),
			};
		}

		[TestMethod]
		[DataRow(TableType.Ref)]
		[DataRow(TableType.Cid)]
		public async Task CrossPodMergePreservesAcknowledgedWritesAndNoOpsAsync(TableType type)
		{
			IHost second = await CreateHostAsync();
			IDataStoreTableService secondTables = second.Services.GetRequiredService<IDataStoreTableService>();
			byte[] bytes = CreateSegment(type, 256);
			DataStoreSegmentReplicationLogEvent segment = new(_keyspace, type, "ab", DataStoreSegmentId.NewId(), bytes.Length);
			TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
			DataStoreMergeImporter importer = Server!.Services.GetRequiredService<DataStoreMergeImporter>();
			Task<bool> import = importer.ImportAsync("source", segment, async (file, token) =>
			{
				await File.WriteAllBytesAsync(file.FullName, bytes, token);
				entered.SetResult();
				await release.Task.WaitAsync(token);
				return true;
			}, null, default);
			IConnectionMultiplexer redis = Server.Services.GetRequiredService<IConnectionMultiplexer>();
			ProfilingSession profiling = new();
			try
			{
				await entered.Task.WaitAsync(TimeSpan.FromSeconds(20));
				// This write is acknowledged on another pod before the importer compares its older source record.
				if (type == TableType.Ref)
				{
					CbObject local = CbObject.Build(writer => writer.WriteString("local", "winner"));
					await second.Services.GetRequiredService<IReferencesStore>().PutAsync(_keyspace.ToNamespaceId(), new BucketId("ab"), new RefId(Key(0).ToByteArray()), BlobId.FromBlob(local.GetView().ToArray()), local.GetView().ToArray(), true);
				}
				else
				{
					await secondTables.GetLocalTableByType<DataStoreCidRecord>().InsertAsync(_keyspace, "ab", Key(0), new(BlobId.FromBlob(new byte[] { 255 })), true, default);
				}
				redis.RegisterProfiler(() => profiling);
			}
			finally
			{
				release.TrySetResult();
			}
			Stopwatch watch = Stopwatch.StartNew();
			Assert.IsTrue(await import.WaitAsync(TimeSpan.FromSeconds(30)));
			watch.Stop();
			redis.RegisterProfiler(() => null);
			int writes = CountAcknowledgedWrites(profiling.FinishProfiling());
			Assert.AreEqual(256, writes, "255 changed records and one completion receipt should write; the local winner is a no-op.");
			byte[] winner = (await ReadRecentAsync(redis, type, Key(0)))!;
			if (type == TableType.Ref)
			{
				DataStoreRefRecord.Deserialize(winner, out DataStoreRefRecord retained);
				Assert.AreEqual("winner", new CbObject(retained.Blob)["local"].AsString());
			}
			else
			{
				DataStoreCidRecord.Deserialize(winner, out DataStoreCidRecord retained);
				Assert.AreEqual(BlobId.FromBlob(new byte[] { 255 }).AsIoHash(), retained.Blob);
			}
			// A new physical segment containing the same data is downloaded, then produces only a receipt.
			IConnectionMultiplexer secondRedis = second.Services.GetRequiredService<IConnectionMultiplexer>();
			ProfilingSession repeated = new();
			secondRedis.RegisterProfiler(() => repeated);
			DataStoreSegmentReplicationLogEvent repacked = new(_keyspace, type, "ab", DataStoreSegmentId.NewId(), bytes.Length);
			Assert.IsTrue(await ImportAsync(second, repacked, bytes));
			secondRedis.RegisterProfiler(() => null);
			Assert.AreEqual(1, CountAcknowledgedWrites(repeated.FinishProfiling()));
			Assert.IsFalse(await ImportAsync(second, repacked, bytes));
			CollectionAssert.AreEqual(winner, (await ReadRecentAsync(secondRedis, type, Key(0)))!);
			await Server.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(_keyspace, type, "ab").FlushAsync();
			IDataStoreObjectStore objects = Server.Services.GetRequiredService<IDataStoreObjectStore>();
			string remotePrefix = $"Objects/{type}/{_keyspace}/ab/";
			List<DataStoreFile> files = await objects.EnumerateFilesAsync(_keyspace, remotePrefix, default).ToListAsync();
			Assert.AreEqual(1, files.Count);
			TestContext.WriteLine(JsonSerializer.Serialize(new { table = type.ToString(), records = 256, sourceBytes = bytes.Length, outputBytes = files.Sum(file => file.Size), pendingWrites = writes, repackedPendingWrites = 1, elapsedMs = watch.Elapsed.TotalMilliseconds }));
			// Fresh disk state plus absent Redis recent data must replay the actual S3 segment.
			await redis.GetDatabase().KeyDeleteAsync($"v.{type}.{_keyspace}.ab.{Key(0)}");
			IHost restarted = await CreateHostAsync();
			// Scheduling is disabled in this fixture, so explicitly run the startup download pass.
			await restarted.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(_keyspace, type, "ab").ReconcileLogEntriesAsync(allowUploads: false);
			IDataStoreTableService restartedTables = restarted.Services.GetRequiredService<IDataStoreTableService>();
			DataStorePartitionValue? replayed = type == TableType.Ref
				? await restartedTables.GetLocalTableByType<DataStoreRefRecord>().ReadWithoutRefreshAsync(_keyspace, "ab", Key(0), default)
				: await restartedTables.GetLocalTableByType<DataStoreCidRecord>().ReadWithoutRefreshAsync(_keyspace, "ab", Key(0), default);
			Assert.IsNotNull(replayed);
			CollectionAssert.AreEqual(winner, replayed.Value.GetFirstRow());
		}

		[TestMethod]
		[DataRow(TableType.Ref)]
		[DataRow(TableType.Cid)]
		public async Task PartialRedisFailureRetriesWithoutRewritingCommittedRecordsAsync(TableType type)
		{
			IConnectionMultiplexer redis = Server!.Services.GetRequiredService<IConnectionMultiplexer>();
			IDatabase db = redis.GetDatabase();
			byte[] bytes = CreateSegment(type, 8);
			DataStoreSegmentReplicationLogEvent segment = new(_keyspace, type, "ab", DataStoreSegmentId.NewId(), bytes.Length);
			RedisKey broken = $"v.{type}.{_keyspace}.ab.{Key(4)}";
			await db.HashSetAsync(broken, "invalid", "type");
			await Assert.ThrowsAsync<RedisServerException>(() => ImportAsync(_host!, segment, bytes));
			DataStorePartitionKey receipt = DataStoreImportReceipt.CreateKey("source", type.ToString(), _keyspace.ToString(), "ab", segment.SegmentId.ToString());
			Assert.IsFalse(await db.KeyExistsAsync($"v.ImportReceipt.{_keyspace}.{receipt.ToString()[..2]}.{receipt}"));
			for (int index = 0; index < 4; index++)
			{
				Assert.IsNotNull(await ReadRecentAsync(redis, type, Key(index)));
			}
			await db.KeyDeleteAsync(broken);
			ProfilingSession retry = new();
			redis.RegisterProfiler(() => retry);
			Assert.IsTrue(await ImportAsync(_host!, segment, bytes));
			redis.RegisterProfiler(() => null);
			Assert.AreEqual(5, CountAcknowledgedWrites(retry.FinishProfiling()), "Only the four unfinished records and receipt should write on retry.");
			Assert.IsFalse(await ImportAsync(_host!, segment, bytes));
			// Receipt persistence does not require a data flush barrier.
			await Server.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(_keyspace, TableType.ImportReceipt, receipt.ToString()[..2]).FlushAsync();
			IDataStoreObjectStore objects = Server.Services.GetRequiredService<IDataStoreObjectStore>();
			Assert.AreEqual(0, await objects.EnumerateFilesAsync(_keyspace, $"Objects/{type}/{_keyspace}/ab/", default).CountAsync());
			await db.KeyDeleteAsync($"v.ImportReceipt.{_keyspace}.{receipt.ToString()[..2]}.{receipt}");
			IHost restarted = await CreateHostAsync();
			await restarted.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(_keyspace, TableType.ImportReceipt, receipt.ToString()[..2]).ReconcileLogEntriesAsync(allowUploads: false);
			Assert.IsFalse(await ImportAsync(restarted, segment, bytes), "A receipt replayed from S3 must suppress another import while data remains in Redis.");
			Assert.IsNotNull(await ReadRecentAsync(redis, type, Key(7)));
		}

		private int CountAcknowledgedWrites(IEnumerable<IProfiledCommand> profiledCommands)
		{
			IProfiledCommand[] commands = profiledCommands.ToArray();
			TestContext.WriteLine(JsonSerializer.Serialize(commands.GroupBy(command => command.Command).ToDictionary(group => group.Key, group => group.Count())));
			// Both append paths publish one recent value only after acknowledging the pending write.
			// Counting EVAL would also include segment allocation and TTL maintenance.
			return commands.Count(command => command.Command == "SETEX");
		}

		private async Task<byte[]?> ReadRecentAsync(IConnectionMultiplexer redis, TableType type, DataStorePartitionKey key)
			=> (byte[]?)await redis.GetDatabase().StringGetAsync($"v.{type}.{_keyspace}.ab.{key}");

		private static DataStorePartitionKey Key(int index)
		{
			byte[] bytes = new byte[20];
			BinaryPrimitives.WriteInt32LittleEndian(bytes, index);
			return new(bytes);
		}

		private static byte[] CreateSegment(TableType type, int count)
		{
			using MemoryStream stream = new();
			new CbObjectStreamHeader().WriteToStream(stream);
			using BinaryWriter writer = new(stream);
			for (int index = 0; index < count; index++)
			{
				CbObject payload = CbObject.Build(cb =>
				{
					cb.WriteInteger("index", index);
					cb.WriteString("data", new string('x', 512));
				});
				byte[] data = type == TableType.Ref
					? DataStoreRefRecord.Serialize(new(BlobId.FromBlob(payload.GetView().ToArray()), payload.GetView().ToArray())
					{
						Metadata = new(new CbObjectId(1, 0, (uint)index), DateTime.UtcNow.AddDays(-8).Ticks, false, false),
					})
					: DataStoreCidRecord.Serialize(new(BlobId.FromBlob(payload.GetView().ToArray())));
				writer.Write(Key(index).ToByteArray());
				writer.Write(data.Length);
				writer.Write(data);
			}
			return stream.ToArray();
		}

		private static Task<bool> ImportAsync(IHost host, DataStoreSegmentReplicationLogEvent segment, byte[] bytes)
			=> host.Services.GetRequiredService<DataStoreMergeImporter>().ImportAsync("source", segment, async (file, token) =>
			{
				await File.WriteAllBytesAsync(file.FullName, bytes, token);
				return true;
			}, null, default);

		[TestMethod]
		public async Task LegacyRedisAppendAcknowledgesAtomicExpiryBeforeRecentPublicationAsync()
		{
			IConnectionMultiplexer redis = Server!.Services.GetRequiredService<IConnectionMultiplexer>();
			IDatabase database = redis.GetDatabase();
			Mock<IConnectionMultiplexer> legacyConnection = new();
			legacyConnection.Setup(connection => connection.GetDatabase(It.IsAny<int>(), It.IsAny<object>())).Returns(database);
			legacyConnection.Setup(connection => connection.GetServers()).Returns(new[] { Mock.Of<IServer>(server => server.Version == new Version(7, 2)) });
			using RedisDataStoreTableLog log = ActivatorUtilities.CreateInstance<RedisDataStoreTableLog>(Server.Services, legacyConnection.Object, _keyspace, TableType.Cid, "fallback");
			byte[] payload = DataStoreCidRecord.Serialize(new(BlobId.FromBlob(new byte[] { 1 })));
			ProfilingSession profiling = new();
			redis.RegisterProfiler(() => profiling);
			try
			{
				await log.InsertAsync(Key(0), payload);
			}
			finally
			{
				redis.RegisterProfiler(() => null);
			}
			IProfiledCommand[] commands = profiling.FinishProfiling().ToArray();
			Assert.AreEqual(1, CountAcknowledgedWrites(commands), "The shared write counter must include the acknowledged Lua append and exclude allocation.");
			Assert.AreEqual(2, commands.Count(command => command.Command == "EVAL"), "Allocation and the atomic append should each be one server operation.");
			Assert.AreEqual(1, commands.Count(command => command.Command == "SETEX"));
			RedisValue segment = await database.StringGetAsync($"current.Cid.{_keyspace}.fallback");
			RedisKey pending = $"s.Cid.{_keyspace}.fallback.{segment}";
			CollectionAssert.AreEqual(payload, (byte[])(await database.HashGetAsync(pending, Key(0).ToByteArray()))!);
			TimeSpan? expiry = await database.KeyTimeToLiveAsync(pending);
			Assert.IsNotNull(expiry);
			Assert.IsTrue(expiry.Value > TimeSpan.FromMinutes(29) && expiry.Value <= TimeSpan.FromMinutes(30));
			CollectionAssert.AreEqual(payload, (byte[])(await database.StringGetAsync($"v.Cid.{_keyspace}.fallback.{Key(0)}"))!);
			await log.FlushAsync();
			Assert.IsFalse(await database.KeyExistsAsync(pending));
			IDataStoreObjectStore objects = Server.Services.GetRequiredService<IDataStoreObjectStore>();
			Assert.AreEqual(1, await objects.EnumerateFilesAsync(_keyspace, $"Objects/Cid/{_keyspace}/fallback/", default).CountAsync());
		}

		[TestMethod]
		public async Task SourceApiDiscoversListsAndDownloadsRealPoolPartitionAsync()
		{
			DataStoreTable<DataStoreCidRecord> table = Server!.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreCidRecord>();
			await table.InsertAsync(_keyspace, "discovery", Key(0), new DataStoreCidRecord(BlobId.FromBlob(new byte[] { 4 })), true, default);
			await Server.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(_keyspace, TableType.Cid, "discovery").FlushAsync();
			using HttpClient client = Server.CreateClient();
			JsonSerializerOptions options = new() { PropertyNameCaseInsensitive = true };
			BaseStartup.ConfigureJsonOptions(options);
			using HttpResponseMessage discoveryResponse = await client.GetAsync(new Uri($"api/v1/replication-log/datastore/Cid/prefixes?namespace={_keyspace}", UriKind.Relative));
			discoveryResponse.EnsureSuccessStatusCode();
			DataStoreReplicationPartitions? discovery = JsonSerializer.Deserialize<DataStoreReplicationPartitions>(await discoveryResponse.Content.ReadAsStringAsync(), options);
			Assert.IsNotNull(discovery);
			CollectionAssert.AreEqual(new[] { new DataStoreReplicationPartition(_keyspace, "discovery") }, discovery.Partitions);
			using HttpResponseMessage inventoryResponse = await client.GetAsync(new Uri($"api/v1/replication-log/datastore/Cid/{_keyspace}/discovery/segments", UriKind.Relative));
			inventoryResponse.EnsureSuccessStatusCode();
			DataStoreSegmentReplicationLogEvents? inventory = JsonSerializer.Deserialize<DataStoreSegmentReplicationLogEvents>(await inventoryResponse.Content.ReadAsStringAsync(), options);
			Assert.IsNotNull(inventory);
			Assert.HasCount(1, inventory.Events);
			DataStoreSegmentReplicationLogEvent segment = inventory.Events[0];
			using HttpResponseMessage download = await client.GetAsync(new Uri($"api/v1/replication-log/datastore/Cid/{_keyspace}/discovery/{segment.SegmentId}", UriKind.Relative));
			download.EnsureSuccessStatusCode();
			Assert.AreEqual(segment.Size, (await download.Content.ReadAsByteArrayAsync()).LongLength);
		}

		[TestMethod]
		[DataRow(DataStoreReplicationMode.Merge)]
		[DataRow(DataStoreReplicationMode.Seed)]
		public async Task ReplicateSegmentToRealObjectStoreAsync(DataStoreReplicationMode mode)
		{
			KeyspaceId keyspace = _keyspace;
			// Merge uses a new regional log; Seed preserves the original physical segment.
			TableType type = TableType.Cid;
			const string Prefix = "ab";
			DataStoreSegmentId segmentId = DataStoreSegmentId.NewId();
			DataStoreCidRecord record = new(BlobId.FromBlob(new byte[] { 1 }));
			DataStorePartitionKey key = new(BlobId.FromBlob(new byte[] { 2 }).AsIoHash().ToByteArray());
			byte[] segmentBytes = DataStoreSegmentTestData.CreateRecordSegmentBytes(key, DataStoreCidRecord.Serialize(record));
			string remotePrefix = $"Objects/{type}/{keyspace}/{Prefix}/";

			ReplicatorSettings replicatorSettings = new()
			{
				ConnectionString = "http://localhost",
				MaxParallelReplications = 4,
				NamespaceToReplicate = _keyspace.ToString(),
				ReplicatorName = "test-datastore-replicator-integration",
				DataStoreReplicationMode = mode,
				Version = ReplicatorVersion.DataStore,
				DataStoreTableTypes = new[] { type.ToString() },
			};
			ClusterSettings clusterSettings = new();

			DataStoreSegmentReplicationLogEvents listResponse = new(new List<DataStoreSegmentReplicationLogEvent>
			{
				new DataStoreSegmentReplicationLogEvent(keyspace, type, Prefix, segmentId, segmentBytes.LongLength),
			});

			Mock<HttpMessageHandler> handler = new Mock<HttpMessageHandler>();
			handler.SetupRequest($"http://localhost/api/v1/replication-log/datastore/{type}/prefixes?namespace={replicatorSettings.NamespaceToReplicate}")
				.ReturnsResponse(JsonSerializer.Serialize(new DataStoreReplicationPartitions(new List<DataStoreReplicationPartition> { new(keyspace, Prefix) })), "application/json");
			handler.SetupRequest($"http://localhost/api/v1/replication-log/datastore/{type}/{keyspace}/{Prefix}/segments").ReturnsResponse(JsonSerializer.Serialize(listResponse), "application/json");
			handler.SetupRequest($"http://localhost/api/v1/replication-log/datastore/{type}/{keyspace}/{Prefix}/{segmentId}").ReturnsResponse(segmentBytes, "application/octet-stream").Verifiable();

			IHttpClientFactory httpClientFactory = handler.CreateClientFactory();
			using DataStoreReplicator replicator = ActivatorUtilities.CreateInstance<DataStoreReplicator>(Server!.Services, replicatorSettings, clusterSettings, httpClientFactory);

			bool didRun = await replicator.TriggerNewReplicationsAsync();

			Assert.IsTrue(didRun);
			handler.Verify();

			IDataStoreTableService tableService = Server.Services.GetRequiredService<IDataStoreTableService>();
			if (mode == DataStoreReplicationMode.Seed)
			{
				Assert.IsFalse(tableService.IsPrefixHydrated(type, keyspace, Prefix));
				Assert.IsFalse(await replicator.TriggerNewReplicationsAsync(), "Seed should skip the existing object before any reader hydration.");
				await Server.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, type, Prefix).ReconcileLogEntriesAsync(allowUploads: false);
			}
			DataStorePartitionValue value = (await tableService.GetLocalTableByType<DataStoreCidRecord>().ReadWithoutRefreshAsync(keyspace, Prefix, key, default))!.Value;
			value.AsObject(out DataStoreCidRecord actual);
			Assert.AreEqual(record, actual);
			await Server.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, type, Prefix).FlushAsync();
			IDataStoreObjectStore objectStore = Server.Services.GetRequiredService<IDataStoreObjectStore>();
			List<DataStoreFile> files = await objectStore.EnumerateFilesAsync(keyspace, remotePrefix, default).ToListAsync();
			Assert.AreEqual(1, files.Count);
			if (mode == DataStoreReplicationMode.Seed)
			{
				Assert.AreEqual(segmentId + ".bulk", files[0].Path);
			}
			else
			{
				Assert.AreNotEqual(segmentId + ".bulk", files[0].Path);
			}
			string remotePath = remotePrefix + files[0].Path;
			FileInfo verifyFile = new FileInfo(Path.Combine(Path.GetTempPath(), $"verify-{Guid.NewGuid():N}.bulk"));
			try
			{
				bool exists = await objectStore.GetFileAsync(keyspace, remotePath, verifyFile, CancellationToken.None);
				Assert.IsTrue(exists, "segment should be present in the local object store after replication");
				byte[] downloaded = await File.ReadAllBytesAsync(verifyFile.FullName);
				CollectionAssert.AreEqual(segmentBytes, downloaded);
			}
			finally
			{
				if (verifyFile.Exists)
				{
					verifyFile.Delete();
				}
			}

			Assert.IsFalse(await replicator.TriggerNewReplicationsAsync(), "A durable import receipt or copied segment should suppress another download.");
		}
	}
}
