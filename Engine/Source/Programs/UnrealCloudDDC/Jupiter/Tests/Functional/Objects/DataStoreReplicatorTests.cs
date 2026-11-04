// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Net.Http;
using System.Text.Json;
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
	/// <summary>Exercises CID record imports, regional flushes and receipts without external services.</summary>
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
			DataStorePartitionValue value = (await tableService.GetTableByType<DataStoreCidRecord>().ReadWithoutRefreshAsync(keyspace, Prefix, key, default))!.Value;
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
			await tableService.GetTableByType<DataStoreCidRecord>().InsertAsync(keyspace, Prefix, key, record, true, default);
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
	}
}
