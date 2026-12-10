// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Controllers;
using Jupiter.DataStore;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Serilog;
using Logger = Serilog.Core.Logger;

namespace Jupiter.FunctionalTests.Replication
{
	/// <summary>
	/// Tests for the data store segment endpoints on the ReplicationLogController, backed by an in-process object store
	/// so no external S3 backend is needed.
	/// </summary>
	[TestClass]
	[DoNotParallelize]
	public class DataStoreReplicationLogControllerTests : FunctionalTestBase
	{
		private IHost? _host;
		private HttpClient? _client;
		private InMemoryDataStoreObjectStore? _objectStore;

		private static readonly JsonSerializerOptions s_caseInsensitive = new JsonSerializerOptions
		{
			PropertyNameCaseInsensitive = true,
			Converters = { new JsonStringEnumConverter() },
		};

		[TestInitialize]
		public async Task SetupAsync()
		{
			InMemoryDataStoreObjectStore objectStore = new InMemoryDataStoreObjectStore();
			_objectStore = objectStore;

			IConfigurationRoot configuration = new ConfigurationBuilder()
				.AddJsonFile("appsettings.Testing.json", true)
				.AddInMemoryCollection(new[]
				{
					new KeyValuePair<string, string?>("UnrealCloudDDC:DataStoreImplementation", UnrealCloudDDCSettings.DataStoreImplementations.Filesystem.ToString()),
					new KeyValuePair<string, string?>("UnrealCloudDDC:EventImplementation", UnrealCloudDDCSettings.EventImplementations.Local.ToString()),
					new KeyValuePair<string, string?>("UnrealCloudDDC:ReplicationLogWriterImplementation", UnrealCloudDDCSettings.ReplicationLogWriterImplementations.Memory.ToString()),
					new KeyValuePair<string, string?>("DataStore:Enabled", bool.FalseString),
					new KeyValuePair<string, string?>("DataStore:RootDir", $"$(ExecutableLocation)/DataStoreControllerTests/{Guid.NewGuid():N}"),
					new KeyValuePair<string, string?>("Redis:Enabled", bool.FalseString),
				})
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
			_client = _host.GetTestServer().CreateClient();
		}

		[TestCleanup]
		public async Task TeardownAsync()
		{
			_client?.Dispose();
			await CleanupHostsAsync();
		}

		[TestMethod]
		public async Task ListAndDownloadSegmentAsync()
		{
			KeyspaceId keyspace = new KeyspaceId("default");
			TableType type = TableType.Blob;
			const string Prefix = "ab";
			DataStoreSegmentId segmentId = DataStoreSegmentId.NewId();
			byte[] segmentBytes = DataStoreSegmentTestData.CreateEmptySegmentBytes();
			string remotePath = $"Objects/{type}/{keyspace}/{Prefix}/{segmentId}.bulk";

			_objectStore!.Seed(remotePath, segmentBytes);

			// list
			{
				using HttpRequestMessage request = new(HttpMethod.Get, new Uri($"api/v1/replication-log/datastore/{type}/segments", UriKind.Relative));
				request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("application/json"));
				HttpResponseMessage response = await _client!.SendAsync(request);
				response.EnsureSuccessStatusCode();

				string body = await response.Content.ReadAsStringAsync();
				DataStoreSegmentReplicationLogEvents? events = JsonSerializer.Deserialize<DataStoreSegmentReplicationLogEvents>(body, s_caseInsensitive);
				Assert.IsNotNull(events);
				DataStoreSegmentReplicationLogEvent? found = events!.Events.FirstOrDefault(e => e.SegmentId == segmentId);
				Assert.IsNotNull(found, $"expected the seeded segment to be listed. Body: {body}");
				Assert.AreEqual(keyspace, found!.Keyspace);
				Assert.AreEqual(type, found.Type);
				Assert.AreEqual(Prefix, found.Prefix);
				Assert.AreEqual(segmentBytes.LongLength, found.Size);
			}

			// download
			{
				HttpResponseMessage response = await _client!.GetAsync(new Uri($"api/v1/replication-log/datastore/{type}/{keyspace}/{Prefix}/{segmentId}", UriKind.Relative));
				response.EnsureSuccessStatusCode();
				byte[] downloaded = await response.Content.ReadAsByteArrayAsync();
				CollectionAssert.AreEqual(segmentBytes, downloaded);
			}
		}

		[TestMethod]
		[DataRow("?namespace=ue.ddc", TableType.Ref, 1)]
		[DataRow("?namespace=ue.ddc", TableType.Cid, 1)]
		[DataRow("?namespace=*", TableType.Ref, 3)]
		[DataRow("", TableType.Ref, 3)]
		public async Task DiscoverySelectsNamespaceOrWholePoolAsync(string query, TableType type, int expected)
		{
			DataStoreSegmentId segment = DataStoreSegmentId.NewId();
			foreach (string keyspace in new[] { "ue.ddc", "ue.ddc.other", "unrelated" })
			{
				_objectStore!.Seed($"Objects/Ref/{keyspace}/bucket/{segment}.bulk", DataStoreSegmentTestData.CreateEmptySegmentBytes());
			}
			_objectStore!.Seed($"Objects/Cid/default/ab/{segment}.bulk", DataStoreSegmentTestData.CreateEmptySegmentBytes());
			_objectStore.Seed($"Objects/Cid/other/ab/{segment}.bulk", DataStoreSegmentTestData.CreateEmptySegmentBytes());
			using HttpResponseMessage response = await _client!.GetAsync(new Uri($"api/v1/replication-log/datastore/{type}/prefixes{query}", UriKind.Relative));
			response.EnsureSuccessStatusCode();
			DataStoreReplicationPartitions? result = JsonSerializer.Deserialize<DataStoreReplicationPartitions>(await response.Content.ReadAsStringAsync(), s_caseInsensitive);
			Assert.IsNotNull(result);
			Assert.HasCount(expected, result.Partitions);
			if (query == "?namespace=ue.ddc")
			{
				Assert.AreEqual(new KeyspaceId(type == TableType.Ref ? "ue.ddc" : "default"), result.Partitions[0].Keyspace);
			}
		}

		[TestMethod]
		[DataRow("Ref/prefixes?namespace=")]
		[DataRow("Ref/prefixes?namespace=ue.*")]
		[DataRow("Ref/prefixes?namespace=ue.ddc&namespace=other")]
		[DataRow("999/prefixes")]
		[DataRow("999/default/ab/segments")]
		[DataRow("Ref/default/a%5Cb/segments")]
		public async Task InvalidDiscoveryAndPartitionsReturnBadRequestAsync(string path)
		{
			using HttpResponseMessage response = await _client!.GetAsync(new Uri($"api/v1/replication-log/datastore/{path}", UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.BadRequest, response.StatusCode);
		}

		[TestMethod]
		[DataRow("ImportReceipt/prefixes")]
		[DataRow("ImportReceipt/default/ab/segments")]
		public async Task ReceiptsAreNotDiscoverableAsync(string path)
		{
			using HttpResponseMessage response = await _client!.GetAsync(new Uri($"api/v1/replication-log/datastore/{path}", UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.NotFound, response.StatusCode);
		}

		[TestMethod]
		public async Task UnknownNamespaceDoesNotBroadenDiscoveryAsync()
		{
			_host!.Services.GetRequiredService<IOptionsMonitor<NamespaceSettings>>().CurrentValue.Policies.Clear();
			_objectStore!.Seed($"Objects/Ref/other/ab/{DataStoreSegmentId.NewId()}.bulk", DataStoreSegmentTestData.CreateEmptySegmentBytes());
			using HttpResponseMessage response = await _client!.GetAsync(new Uri("api/v1/replication-log/datastore/Ref/prefixes?namespace=unknown", UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.NotFound, response.StatusCode);
		}

		[TestMethod]
		[DataRow("Ref/prefixes?namespace=ue.ddc")]
		[DataRow("Ref/ue.ddc/bucket/segments")]
		public async Task DiscoveryAndPartitionEnumerationRequireInternalPortAsync(string path)
		{
			_host!.Services.GetRequiredService<IOptionsMonitor<JupiterSettings>>().CurrentValue.InternalApiPorts = new List<int> { 12345 };
			using HttpResponseMessage response = await _client!.GetAsync(new Uri($"api/v1/replication-log/datastore/{path}", UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.NotFound, response.StatusCode);
		}

		[TestMethod]
		[DataRow("Ref/prefixes?namespace=ue.ddc")]
		[DataRow("Ref/ue.ddc/bucket/segments")]
		public async Task DiscoveryAndPartitionEnumerationRequireGlobalAccessAsync(string path)
		{
			AuthSettings settings = _host!.Services.GetRequiredService<IOptionsMonitor<AuthSettings>>().CurrentValue;
			settings.Enabled = true;
			settings.Acls.Clear();
			using HttpResponseMessage response = await _client!.GetAsync(new Uri($"api/v1/replication-log/datastore/{path}", UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.Forbidden, response.StatusCode);
		}

		[TestMethod]
		public async Task PartitionInventoryNeedsNoNamespaceFilterAsync()
		{
			DataStoreSegmentId segment = DataStoreSegmentId.NewId();
			_objectStore!.Seed($"Objects/Ref/unrelated/bucket/{segment}.bulk", DataStoreSegmentTestData.CreateEmptySegmentBytes());
			_objectStore.Seed($"Objects/Ref/ue.ddc/other/{segment}.bulk", DataStoreSegmentTestData.CreateEmptySegmentBytes());
			using HttpResponseMessage response = await _client!.GetAsync(new Uri("api/v1/replication-log/datastore/Ref/unrelated/bucket/segments", UriKind.Relative));
			response.EnsureSuccessStatusCode();
			DataStoreSegmentReplicationLogEvents? result = JsonSerializer.Deserialize<DataStoreSegmentReplicationLogEvents>(await response.Content.ReadAsStringAsync(), s_caseInsensitive);
			Assert.IsNotNull(result);
			Assert.HasCount(1, result.Events);
			Assert.AreEqual(new KeyspaceId("unrelated"), result.Events[0].Keyspace);
			Assert.AreEqual("bucket", result.Events[0].Prefix);
		}

		[TestMethod]
		public async Task DownloadMissingSegmentReturnsNotFoundAsync()
		{
			KeyspaceId keyspace = new KeyspaceId("default");
			TableType type = TableType.Blob;
			DataStoreSegmentId segmentId = DataStoreSegmentId.NewId();

			HttpResponseMessage response = await _client!.GetAsync(new Uri($"api/v1/replication-log/datastore/{type}/{keyspace}/missing/{segmentId}", UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.NotFound, response.StatusCode);
		}
	}
}
