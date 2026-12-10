// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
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
using Logger = Serilog.Core.Logger;

namespace Jupiter.FunctionalTests.Replication
{
	/// <summary>Exercises segment seeding, record imports, regional flushes and receipts without external services.</summary>
	[TestClass]
	[DoNotParallelize]
	public class DataStoreReplicatorTests : FunctionalTestBase
	{
		private IHost? _host;
		private TestServer? Server { get; set; }
		private InMemoryDataStoreObjectStore? _objectStore;

		[TestInitialize]
		public async Task SetupAsync()
		{
			InMemoryDataStoreObjectStore objectStore = new InMemoryDataStoreObjectStore();
			_objectStore = objectStore;

			IConfigurationRoot configuration = new ConfigurationBuilder()
				.AddJsonFile("appsettings.Testing.json", true)
				.AddInMemoryCollection(GetSettings())
				.AddEnvironmentVariables()
				.Build();

			Logger logger = new LoggerConfiguration()
				.ReadFrom.Configuration(configuration)
				.CreateLogger();

			_host = TrackHost(new HostBuilder()
				.ConfigureWebHost(webHostBuilder =>
				{
					webHostBuilder.UseTestServer()
						.UseConfiguration(configuration)
						.UseEnvironment("Testing")
						.ConfigureServices(collection => collection.AddSerilog(logger, dispose: true))
						.UseStartup<JupiterStartup>()
						// ConfigureTestServices must be called after UseStartup so this override runs after the startup registrations
						.ConfigureTestServices(services =>
						{
							services.AddSingleton<IDataStoreObjectStore>(objectStore);
							services.AddSingleton<ILeaderElection>(new LeaderElectionStub(true));
						});
				}).Build());

			await _host.StartAsync();
			Server = _host.GetTestServer();
		}

		[TestCleanup]
		public async Task TeardownAsync()
		{
			await CleanupHostsAsync();
		}

		private static IEnumerable<KeyValuePair<string, string?>> GetSettings()
		{
			return new[]
			{
				new KeyValuePair<string, string?>("UnrealCloudDDC:DataStoreImplementation", UnrealCloudDDCSettings.DataStoreImplementations.Filesystem.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:EventImplementation", UnrealCloudDDCSettings.EventImplementations.Local.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:ReplicationLogWriterImplementation", UnrealCloudDDCSettings.ReplicationLogWriterImplementations.Memory.ToString()),
				new KeyValuePair<string, string?>("DataStore:Enabled", bool.FalseString),
				new KeyValuePair<string, string?>("DataStore:RootDir", $"$(ExecutableLocation)/DataStoreReplicatorTests/{Guid.NewGuid():N}"),
				new KeyValuePair<string, string?>("Redis:Enabled", bool.FalseString),
			};
		}

		[TestMethod]
		public async Task ReplicateNewSegmentAsync()
		{
			KeyspaceId keyspace = new KeyspaceId("default");
			// CIDs use the same record import path as Refs, with insert-or-skip merge semantics.
			TableType type = TableType.Cid;
			const string Prefix = "ab";
			DataStoreSegmentId segmentId = DataStoreSegmentId.NewId();
			DataStoreCidRecord record = new(BlobId.FromBlob(new byte[] { 1 }));
			DataStorePartitionKey key = new(BlobId.FromBlob(new byte[] { 2 }).AsIoHash().ToByteArray());
			byte[] segmentBytes = DataStoreSegmentTestData.CreateRecordSegmentBytes(key, DataStoreCidRecord.Serialize(record));
			string remotePath = $"Objects/{type}/{keyspace}/{Prefix}/{segmentId}.bulk";

			ReplicatorSettings replicatorSettings = new()
			{
				ConnectionString = "http://localhost",
				MaxParallelReplications = 4,
				NamespaceToReplicate = "datastore",
				ReplicatorName = "test-datastore-replicator",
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
			DataStorePartitionValue value = (await tableService.GetLocalTableByType<DataStoreCidRecord>().ReadWithoutRefreshAsync(keyspace, Prefix, key, default))!.Value;
			value.AsObject(out DataStoreCidRecord actual);
			Assert.AreEqual(record, actual);
			Assert.IsFalse(_objectStore!.Contains(remotePath), "The source segment must not be copied to the destination.");
			await Server.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, type, Prefix).FlushAsync();
			Assert.AreEqual(1, _objectStore.StoredPaths.Count(path => path.StartsWith($"Objects/{type}/", StringComparison.Ordinal)));
			Assert.IsFalse(_objectStore.Contains(remotePath));
			Assert.IsFalse(await replicator.TriggerNewReplicationsAsync(), "A completed segment must be skipped by its receipt.");
			handler.VerifyRequest($"http://localhost/api/v1/replication-log/datastore/{type}/{keyspace}/{Prefix}/{segmentId}", Times.Once());
		}

		[TestMethod]
		public async Task ReplicateSkipsExistingCidRecordsAsync()
		{
			KeyspaceId keyspace = new KeyspaceId("default");
			TableType type = TableType.Cid;
			const string Prefix = "cd";
			DataStoreSegmentId segmentId = DataStoreSegmentId.NewId();
			DataStoreCidRecord record = new(BlobId.FromBlob(new byte[] { 1 }));
			DataStorePartitionKey key = new(BlobId.FromBlob(new byte[] { 2 }).AsIoHash().ToByteArray());
			byte[] segmentBytes = DataStoreSegmentTestData.CreateRecordSegmentBytes(key, DataStoreCidRecord.Serialize(record));
			string remotePath = $"Objects/{type}/{keyspace}/{Prefix}/{segmentId}.bulk";

			IDataStoreTableService tableService = Server!.Services.GetRequiredService<IDataStoreTableService>();
			await tableService.GetLocalTableByType<DataStoreCidRecord>().InsertAsync(keyspace, Prefix, key, record, true, default);
			IDataStoreTableLog log = Server.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, type, Prefix);
			await log.FlushAsync();
			int segmentsBefore = _objectStore!.StoredPaths.Count(path => path.StartsWith($"Objects/{type}/", StringComparison.Ordinal));

			ReplicatorSettings replicatorSettings = new()
			{
				ConnectionString = "http://localhost",
				MaxParallelReplications = 4,
				NamespaceToReplicate = "datastore",
				ReplicatorName = "test-datastore-replicator-existing",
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
			handler.SetupRequest($"http://localhost/api/v1/replication-log/datastore/{type}/{keyspace}/{Prefix}/{segmentId}").ReturnsResponse(segmentBytes, "application/octet-stream");

			IHttpClientFactory httpClientFactory = handler.CreateClientFactory();
			using DataStoreReplicator replicator = ActivatorUtilities.CreateInstance<DataStoreReplicator>(Server!.Services, replicatorSettings, clusterSettings, httpClientFactory);

			bool didRun = await replicator.TriggerNewReplicationsAsync();

			Assert.IsTrue(didRun, "An unseen physical segment receives a receipt even if all records already exist.");
			await log.FlushAsync();
			Assert.AreEqual(segmentsBefore, _objectStore.StoredPaths.Count(path => path.StartsWith($"Objects/{type}/", StringComparison.Ordinal)));
			Assert.IsFalse(_objectStore.Contains(remotePath));
			Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
			handler.VerifyRequest($"http://localhost/api/v1/replication-log/datastore/{type}/{keyspace}/{Prefix}/{segmentId}", Times.Once());
		}
		private static string SegmentUrl(DataStoreSegmentReplicationLogEvent segment)
			=> $"http://localhost/api/v1/replication-log/datastore/{segment.Type}/{segment.Keyspace}/{segment.Prefix}/{segment.SegmentId}";

		private static Mock<HttpMessageHandler> SegmentHandler(DataStoreSegmentReplicationLogEvent segment, byte[] bytes)
		{
			Mock<HttpMessageHandler> handler = new();
			handler.SetupRequest($"http://localhost/api/v1/replication-log/datastore/{segment.Type}/prefixes?namespace=datastore")
				.ReturnsResponse(JsonSerializer.Serialize(new DataStoreReplicationPartitions(new List<DataStoreReplicationPartition> { new(segment.Keyspace, segment.Prefix) })), "application/json");
			handler.SetupRequest($"http://localhost/api/v1/replication-log/datastore/{segment.Type}/{segment.Keyspace}/{segment.Prefix}/segments")
				.ReturnsResponse(JsonSerializer.Serialize(new DataStoreSegmentReplicationLogEvents(new List<DataStoreSegmentReplicationLogEvent> { segment })), "application/json");
			handler.SetupRequest(SegmentUrl(segment)).ReturnsResponse(bytes, "application/octet-stream");
			return handler;
		}

		private DataStoreReplicator CreateReplicator(Mock<HttpMessageHandler> handler, TableType type, DataStoreReplicationMode mode = DataStoreReplicationMode.Seed, IDataStoreObjectStore? objects = null)
			=> ActivatorUtilities.CreateInstance<DataStoreReplicator>(Server!.Services, new ReplicatorSettings
			{
				ConnectionString = "http://localhost",
				NamespaceToReplicate = "datastore",
				ReplicatorName = "seed-test",
				Version = ReplicatorVersion.DataStore,
				DataStoreReplicationMode = mode,
				DataStoreTableTypes = new[] { type.ToString(), "Blob", "ImportReceipt" },
				MaxParallelReplications = 2,
			}, new ClusterSettings(), handler.CreateClientFactory(), objects ?? _objectStore!);

		[TestMethod]
		[DataRow(TableType.Ref)]
		[DataRow(TableType.Cid)]
		public async Task SeedPreservesBytesWithoutHydrationAndSkipsExistingSegmentsAsync(TableType type)
		{
			KeyspaceId keyspace = new(type == TableType.Ref ? "datastore" : "default");
			DataStorePartitionKey key = new(BlobId.FromBlob(new byte[] { 1 }).AsIoHash().ToByteArray());
			// Seed must not parse record payloads, even if a newer source writes an unknown record encoding.
			byte[] bytes = DataStoreSegmentTestData.CreateRecordSegmentBytes(key, new byte[] { 4, 3, 2, 1 });
			DataStoreSegmentReplicationLogEvent segment = new(keyspace, type, "ab", DataStoreSegmentId.NewId(), bytes.LongLength);
			string path = $"Objects/{type}/{keyspace}/ab/{segment.SegmentId}.bulk";
			Mock<HttpMessageHandler> handler = SegmentHandler(segment, bytes);
			using DataStoreReplicator replicator = CreateReplicator(handler, type);

			Assert.IsTrue(await replicator.TriggerNewReplicationsAsync());
			Assert.IsTrue(_objectStore!.Contains(path));
			Assert.AreEqual(0, _objectStore.FetchedPaths.Count, "Seed must not read destination record segments.");
			Assert.IsFalse(Server!.Services.GetRequiredService<IDataStoreTableService>().IsPrefixHydrated(type, keyspace, "ab"));
			Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
			handler.VerifyRequest(SegmentUrl(segment), Times.Once());
			Assert.AreEqual(1, _objectStore.StoredPaths.Count(stored => stored == path));
			FileInfo downloaded = new(Path.GetTempFileName());
			try
			{
				Assert.IsTrue(await _objectStore.GetFileAsync(keyspace, path, downloaded, default));
				CollectionAssert.AreEqual(bytes, await File.ReadAllBytesAsync(downloaded.FullName));
			}
			finally
			{
				File.Delete(downloaded.FullName);
			}
		}

		[TestMethod]
		public async Task SeedRepairsIncorrectSizeAndMergeStillImportsAsync()
		{
			KeyspaceId keyspace = new("default");
			DataStoreCidRecord record = new(BlobId.FromBlob(new byte[] { 7 }));
			DataStorePartitionKey key = new(BlobId.FromBlob(new byte[] { 8 }).AsIoHash().ToByteArray());
			byte[] bytes = DataStoreSegmentTestData.CreateRecordSegmentBytes(key, DataStoreCidRecord.Serialize(record));
			DataStoreSegmentReplicationLogEvent segment = new(keyspace, TableType.Cid, "ab", DataStoreSegmentId.NewId(), bytes.LongLength);
			string path = $"Objects/Cid/{keyspace}/ab/{segment.SegmentId}.bulk";
			_objectStore!.Seed(path, new byte[] { 0 });
			Mock<HttpMessageHandler> handler = SegmentHandler(segment, bytes);
			using (DataStoreReplicator seed = CreateReplicator(handler, TableType.Cid))
			{
				Assert.IsTrue(await seed.TriggerNewReplicationsAsync());
			}
			// Recreating the replicator must deduplicate using durable objects, not in-process state.
			using (DataStoreReplicator seed = CreateReplicator(handler, TableType.Cid))
			{
				Assert.IsFalse(await seed.TriggerNewReplicationsAsync());
			}
			Assert.AreEqual(DataStoreReplicationMode.Merge, new ReplicatorSettings().DataStoreReplicationMode);
			using DataStoreReplicator merge = CreateReplicator(handler, TableType.Cid, DataStoreReplicationMode.Merge);
			Assert.IsTrue(await merge.TriggerNewReplicationsAsync(), "Seed must not create a merge receipt or use its checkpoint to skip imports.");
			Assert.IsFalse(await merge.TriggerNewReplicationsAsync());
			handler.VerifyRequest(SegmentUrl(segment), Times.Exactly(2));
			DataStorePartitionValue value = (await Server!.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreCidRecord>()
				.ReadWithoutRefreshAsync(keyspace, "ab", key, default))!.Value;
			value.AsObject(out DataStoreCidRecord actual);
			Assert.AreEqual(record, actual);
		}

		[TestMethod]
		[DataRow(-1)]
		[DataRow(1)]
		[DataRow(404)]
		public async Task SeedRetriesInvalidOrMissingDownloadsAsync(int failure)
		{
			byte[] bytes = DataStoreSegmentTestData.CreateEmptySegmentBytes();
			DataStoreSegmentReplicationLogEvent segment = new(new KeyspaceId("default"), TableType.Cid, "ab", DataStoreSegmentId.NewId(), bytes.LongLength);
			Mock<HttpMessageHandler> handler = SegmentHandler(segment, bytes);
			if (failure == 404)
			{
				handler.SetupRequest(SegmentUrl(segment)).ReturnsResponse(HttpStatusCode.NotFound);
			}
			else
			{
				handler.SetupRequest(SegmentUrl(segment)).ReturnsResponse(new byte[bytes.Length + failure], "application/octet-stream");
			}
			using DataStoreReplicator replicator = CreateReplicator(handler, TableType.Cid);
			Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
			Assert.IsFalse(_objectStore!.StoredPaths.Any(path => path.StartsWith("Objects/Cid/", StringComparison.Ordinal)));
			handler.SetupRequest(SegmentUrl(segment)).ReturnsResponse(bytes, "application/octet-stream");
			Assert.IsTrue(await replicator.TriggerNewReplicationsAsync(), "A failed transfer must remain eligible on the next full sweep.");
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task SeedCleansTemporaryFilesAndRetriesUploadFailuresAsync(bool cancel)
		{
			byte[] bytes = DataStoreSegmentTestData.CreateEmptySegmentBytes();
			DataStoreSegmentReplicationLogEvent segment = new(new KeyspaceId("default"), TableType.Cid, "ab", DataStoreSegmentId.NewId(), bytes.LongLength);
			Mock<HttpMessageHandler> handler = SegmentHandler(segment, bytes);
			Mock<IDataStoreObjectStore> objects = new(MockBehavior.Strict);
			objects.Setup(store => store.EnumerateFilesAsync(segment.Keyspace, "Objects/Cid/default/ab/", It.IsAny<CancellationToken>()))
				.Returns((KeyspaceId keyspace, string path, CancellationToken token) => _objectStore!.EnumerateFilesAsync(keyspace, path, token));
			FileInfo? temporary = null;
			bool fail = true;
			objects.Setup(store => store.PutFileAsync(segment.Keyspace, It.IsAny<FileInfo>(), It.IsAny<string>(), It.IsAny<CancellationToken>()))
				.Returns(async (KeyspaceId keyspace, FileInfo file, string path, CancellationToken token) =>
				{
					temporary = file;
					Assert.IsTrue(File.Exists(file.FullName));
					if (fail)
					{
						if (cancel)
						{
							throw new OperationCanceledException("Simulated cancelled upload.", token);
						}
						throw new IOException("Simulated failed upload.");
					}
					await _objectStore!.PutFileAsync(keyspace, file, path, token);
				});
			using DataStoreReplicator replicator = CreateReplicator(handler, TableType.Cid, objects: objects.Object);
			if (cancel)
			{
				await Assert.ThrowsAsync<OperationCanceledException>(() => replicator.TriggerNewReplicationsAsync());
			}
			else
			{
				Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
			}
			Assert.IsNotNull(temporary);
			Assert.IsFalse(File.Exists(temporary.FullName));
			fail = false;
			Assert.IsTrue(await replicator.TriggerNewReplicationsAsync());
			Assert.IsFalse(File.Exists(temporary.FullName));
			handler.VerifyRequest(SegmentUrl(segment), Times.Exactly(2));
		}
	}
}
