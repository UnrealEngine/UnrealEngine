// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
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
using StackExchange.Redis;
using Logger = Serilog.Core.Logger;

namespace Jupiter.FunctionalTests.Replication
{
	/// <summary>
	/// Real-infrastructure integration test for the DataStore replicator. Like the other DataStore functional tests this
	/// requires a local minio (S3) and Redis to be running. The remote region is still mocked with Moq, but the local
	/// region uses the real AmazonS3Store object store and the real Redis cloud event publisher/source, so this verifies
	/// the segment is actually pulled into local S3 and the event round-trips through Redis.
	/// </summary>
	[TestClass]
	[DoNotParallelize]
	public class DataStoreReplicatorIntegrationTests : FunctionalTestBase
	{
		private const string TestNamespace = "test-datastore-replication-integration";

		private IHost? _host;
		private TestServer? Server { get; set; }
		private string? _redisConnectionString;

		[TestInitialize]
		public async Task SetupAsync()
		{
			IConfigurationRoot configuration = new ConfigurationBuilder()
				.AddJsonFile("appsettings.Testing.json", true)
				.AddInMemoryCollection(GetSettings(Guid.NewGuid()))
				.AddEnvironmentVariables()
				.Build();

			_redisConnectionString = configuration["Redis:ConnectionString"];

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
						.UseStartup<JupiterStartup>();
				}).Build());

			await _host.StartAsync();
			Server = _host.GetTestServer();
		}

		[TestCleanup]
		public async Task TeardownAsync()
		{
			await CleanupHostsAsync();

			if (!string.IsNullOrEmpty(_redisConnectionString))
			{
				await using IConnectionMultiplexer redisConnection = await ConnectionMultiplexer.ConnectAsync(_redisConnectionString!);
				await redisConnection.GetServers().First().FlushDatabaseAsync();
			}
		}

		private static IEnumerable<KeyValuePair<string, string?>> GetSettings(Guid storeStateFolderId)
		{
			return new[]
			{
				new KeyValuePair<string, string?>("UnrealCloudDDC:ReferencesDbImplementation", UnrealCloudDDCSettings.ReferencesDbImplementations.DataStore.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:ContentIdStoreImplementation", UnrealCloudDDCSettings.ContentIdStoreImplementations.DataStore.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:BlobIndexImplementation", UnrealCloudDDCSettings.BlobIndexImplementations.DataStore.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:ReplicationLogWriterImplementation", UnrealCloudDDCSettings.ReplicationLogWriterImplementations.Memory.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:StorageImplementations:0", UnrealCloudDDCSettings.StorageBackendImplementations.S3.ToString()),
				new KeyValuePair<string, string?>("DataStore:RootDir", $"$(ExecutableLocation)/DataStore/{storeStateFolderId:N}"),
				new KeyValuePair<string, string?>("DataStore:Enabled", bool.TrueString),
				new KeyValuePair<string, string?>("S3:BucketName", $"tests-{TestNamespace}"),
				new KeyValuePair<string, string?>("S3:SiteBucketsPerStoragePool:default:test", $"tests-{TestNamespace}"),
				new KeyValuePair<string, string?>("CacheRef:Enabled", bool.FalseString),
				new KeyValuePair<string, string?>("UnrealCloudDDC:DataStoreImplementation", UnrealCloudDDCSettings.DataStoreImplementations.Redis.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:EventImplementation", UnrealCloudDDCSettings.EventImplementations.Redis.ToString()),
				new KeyValuePair<string, string?>("Redis:Enabled", bool.TrueString),
			};
		}

		[TestMethod]
		public async Task ReplicateSegmentToRealObjectStoreAsync()
		{
			KeyspaceId keyspace = new KeyspaceId("default");
			// the blob table type is replicated by the blob replicator, so the data store replicator skips it - use Cid here
			TableType type = TableType.Cid;
			const string Prefix = "ab";
			DataStoreSegmentId segmentId = DataStoreSegmentId.NewId();
			byte[] segmentBytes = DataStoreSegmentTestData.CreateEmptySegmentBytes();
			string remotePath = $"Objects/{type}/{keyspace}/{Prefix}/{segmentId}.bulk";

			ReplicatorSettings replicatorSettings = new()
			{
				ConnectionString = "http://localhost",
				MaxParallelReplications = 4,
				NamespaceToReplicate = "datastore",
				ReplicatorName = "test-datastore-replicator-integration",
				Version = ReplicatorVersion.DataStore,
				DataStoreTableTypes = new[] { type.ToString() },
			};
			ClusterSettings clusterSettings = new();

			DataStoreSegmentReplicationLogEvents listResponse = new(new List<DataStoreSegmentReplicationLogEvent>
			{
				new DataStoreSegmentReplicationLogEvent(keyspace, type, Prefix, segmentId, segmentBytes.LongLength),
			});

			Mock<HttpMessageHandler> handler = new Mock<HttpMessageHandler>();
			handler.SetupRequest($"http://localhost/api/v1/replication-log/datastore/{type}/segments").ReturnsResponse(JsonSerializer.Serialize(listResponse), "application/json");
			handler.SetupRequest($"http://localhost/api/v1/replication-log/datastore/{type}/{keyspace}/{Prefix}/{segmentId}").ReturnsResponse(segmentBytes, "application/octet-stream").Verifiable();

			IHttpClientFactory httpClientFactory = handler.CreateClientFactory();
			using DataStoreReplicator replicator = ActivatorUtilities.CreateInstance<DataStoreReplicator>(Server!.Services, replicatorSettings, clusterSettings, httpClientFactory);

			bool didRun = await replicator.TriggerNewReplicationsAsync();

			Assert.IsTrue(didRun);
			handler.Verify();

			// verify the segment actually landed in the real (local) object store
			IDataStoreObjectStore objectStore = Server.Services.GetRequiredService<IDataStoreObjectStore>();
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

			// the published event reaches this instance via Redis and the consumer downloads + hydrates asynchronously
			IDataStoreTableService tableService = Server.Services.GetRequiredService<IDataStoreTableService>();
			bool hydrated = await TestWait.UntilAsync(() => tableService.IsPrefixHydrated(type, keyspace, Prefix), TimeSpan.FromSeconds(30));
			Assert.IsTrue(hydrated, "the published event should have caused the prefix to be hydrated");
		}
	}
}
