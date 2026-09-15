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
	/// <summary>
	/// Infra-light tests for the DataStore replicator. The remote region is mocked with Moq and the local object store is
	/// replaced with an in-process fake, so these tests require no external services (no S3, Redis or Scylla). Local
	/// (in-process) cloud events are used so the segment the replicator publishes is download + hydrated by the real
	/// DataStoreTableLogService within the same instance - exercising the full "list -> download -> write to local object
	/// store -> publish -> pull down + hydrate" path.
	/// </summary>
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
						.ConfigureTestServices(services => services.AddSingleton<IDataStoreObjectStore>(objectStore));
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
			handler.SetupRequest($"http://localhost/api/v1/replication-log/datastore/{type}/segments").ReturnsResponse(JsonSerializer.Serialize(listResponse), "application/json");
			handler.SetupRequest($"http://localhost/api/v1/replication-log/datastore/{type}/{keyspace}/{Prefix}/{segmentId}").ReturnsResponse(segmentBytes, "application/octet-stream").Verifiable();

			IHttpClientFactory httpClientFactory = handler.CreateClientFactory();
			using DataStoreReplicator replicator = ActivatorUtilities.CreateInstance<DataStoreReplicator>(Server!.Services, replicatorSettings, clusterSettings, httpClientFactory);

			bool didRun = await replicator.TriggerNewReplicationsAsync();

			Assert.IsTrue(didRun);
			handler.Verify();

			// the segment was written into the local object store as if it had been written locally
			Assert.IsTrue(_objectStore!.Contains(remotePath), "segment should have been written to the local object store");
			Assert.IsTrue(_objectStore.StoredPaths.Contains(remotePath));

			// publishing is handled in-process by the local cloud event publisher, but the consumer downloads + hydrates
			// asynchronously, so wait for that to complete
			IDataStoreTableService tableService = Server.Services.GetRequiredService<IDataStoreTableService>();
			bool hydrated = await TestWait.UntilAsync(() => tableService.IsPrefixHydrated(type, keyspace, Prefix), TimeSpan.FromSeconds(15));

			Assert.IsTrue(hydrated, "the published event should have caused the prefix to be hydrated");
			Assert.IsTrue(_objectStore.FetchedPaths.Contains(remotePath), "segment should have been pulled down to the local file system");
		}

		[TestMethod]
		public async Task ReplicateSkipsExistingSegmentAsync()
		{
			KeyspaceId keyspace = new KeyspaceId("default");
			TableType type = TableType.Cid;
			const string Prefix = "cd";
			DataStoreSegmentId segmentId = DataStoreSegmentId.NewId();
			byte[] segmentBytes = DataStoreSegmentTestData.CreateEmptySegmentBytes();
			string remotePath = $"Objects/{type}/{keyspace}/{Prefix}/{segmentId}.bulk";

			// the segment already exists in the local object store
			_objectStore!.Seed(remotePath, segmentBytes);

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
			handler.SetupRequest($"http://localhost/api/v1/replication-log/datastore/{type}/segments").ReturnsResponse(JsonSerializer.Serialize(listResponse), "application/json");
			// note: we deliberately do not set up the segment download - it must not be requested

			IHttpClientFactory httpClientFactory = handler.CreateClientFactory();
			using DataStoreReplicator replicator = ActivatorUtilities.CreateInstance<DataStoreReplicator>(Server!.Services, replicatorSettings, clusterSettings, httpClientFactory);

			bool didRun = await replicator.TriggerNewReplicationsAsync();

			Assert.IsFalse(didRun, "no segment should have been replicated as it already existed locally");
			Assert.IsFalse(_objectStore.FetchedPaths.Contains(remotePath), "an already present segment should not be downloaded");

			IDataStoreTableService tableService = Server.Services.GetRequiredService<IDataStoreTableService>();
			Assert.IsFalse(tableService.IsPrefixHydrated(type, keyspace, Prefix), "nothing should be hydrated when nothing new was replicated");
		}
	}
}
