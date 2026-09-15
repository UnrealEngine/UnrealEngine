// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Threading.Tasks;
using Jupiter.Controllers;
using Jupiter.DataStore;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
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
