// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Net.Mime;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Serilog;
using Logger = Serilog.Core.Logger;

namespace Jupiter.FunctionalTests.References
{
	[TestClass]
	[DoNotParallelize]
	public class DataStoreDehydrationTests : FunctionalTestBase
	{
		private const string TestNamespaceName = "test-namespace-datastore-dehydration";
		private const string TestBucket = "bucket";
		private static readonly NamespaceId s_testNamespace = new NamespaceId(TestNamespaceName);

		private TestServer? _server;
		private HttpClient? _httpClient;

		[TestInitialize]
		public async Task SetupAsync()
		{
			IConfigurationRoot configuration = new ConfigurationBuilder()
				.AddJsonFile("appsettings.Testing.json", true)
				.AddInMemoryCollection(GetSettings())
				.AddEnvironmentVariables()
				.Build();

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
						.UseStartup<JupiterStartup>();
				}).Build());

			await host.StartAsync();
			_server = host.GetTestServer();
			_httpClient = _server.CreateClient();
		}

		private static IEnumerable<KeyValuePair<string, string?>> GetSettings()
		{
			return new[]
			{
				new KeyValuePair<string, string?>("UnrealCloudDDC:ReferencesDbImplementation", UnrealCloudDDCSettings.ReferencesDbImplementations.DataStore.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:ContentIdStoreImplementation", UnrealCloudDDCSettings.ContentIdStoreImplementations.DataStore.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:BlobIndexImplementation", UnrealCloudDDCSettings.BlobIndexImplementations.DataStore.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:ReplicationLogWriterImplementation", UnrealCloudDDCSettings.ReplicationLogWriterImplementations.Memory.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:StorageImplementations:0", UnrealCloudDDCSettings.StorageBackendImplementations.S3.ToString()),
				// Filesystem-backed DataStore with the default (Disabled) event source means this test needs no Redis.
				new KeyValuePair<string, string?>("UnrealCloudDDC:DataStoreImplementation", UnrealCloudDDCSettings.DataStoreImplementations.Filesystem.ToString()),
				new KeyValuePair<string, string?>("DataStore:RootDir", $"$(ExecutableLocation)/DataStore/{CbObjectId.NewObjectId()}"),
				new KeyValuePair<string, string?>("DataStore:Enabled", bool.TrueString),
				new KeyValuePair<string, string?>("DataStore:DehydrationEnabled", bool.TrueString),
				new KeyValuePair<string, string?>("S3:BucketName", $"tests-{TestNamespaceName}"),
				new KeyValuePair<string, string?>("S3:SiteBucketsPerStoragePool:default:test", $"tests-{TestNamespaceName}"),
				new KeyValuePair<string, string?>("CacheRef:Enabled", bool.FalseString), // we do not want memory caching with datastore backends
			};
		}

		[TestMethod]
		public async Task DehydrateIdlePartitionAndRehydrateOnAccessAsync()
		{
			const string ObjectContents = $"This is treated as an opaque blob in {nameof(DehydrateIdlePartitionAndRehydrateOnAccessAsync)}";
			RefId key = RefId.FromName("dehydrationObject");

			await SubmitReferenceAsync(key, ObjectContents);

			IDataStoreTableService tableService = _server!.Services.GetRequiredService<IDataStoreTableService>();
			KeyspaceId keyspace = KeyspaceId.FromNamespace(s_testNamespace);

			// the partition should be resident in memory after the write
			Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Ref, keyspace, TestBucket), "partition should be hydrated after a write");

			// give some time to make the added ref old enough to be dehydrated
			await Task.Delay(100);
			bool dehydrated = await tableService.DehydratePrefixIfIdleAsync(TableType.Ref, keyspace, TestBucket, TimeSpan.FromMilliseconds(1.0), CancellationToken.None);

			Assert.IsTrue(dehydrated, "an idle partition should be dehydrated");
			Assert.IsFalse(tableService.IsPrefixHydrated(TableType.Ref, keyspace, TestBucket), "partition should no longer be resident after dehydration");

			// reading the ref again should transparently re-hydrate from the durable log and return the original payload
			await VerifyReferenceAsync(key, ObjectContents);
			Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Ref, keyspace, TestBucket), "partition should be re-hydrated after access");
		}

		[TestMethod]
		public async Task RecentlyUsedPartitionIsNotDehydratedAsync()
		{
			const string ObjectContents = $"This is treated as an opaque blob in {nameof(RecentlyUsedPartitionIsNotDehydratedAsync)}";
			RefId key = RefId.FromName("recentlyUsedObject");

			await SubmitReferenceAsync(key, ObjectContents);

			IDataStoreTableService tableService = _server!.Services.GetRequiredService<IDataStoreTableService>();
			KeyspaceId keyspace = KeyspaceId.FromNamespace(s_testNamespace);

			// the partition was just written so a large idle threshold must leave it resident
			bool dehydrated = await tableService.DehydratePrefixIfIdleAsync(TableType.Ref, keyspace, TestBucket, TimeSpan.FromHours(1), CancellationToken.None);
			Assert.IsFalse(dehydrated, "a recently used partition should not be dehydrated");
			Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Ref, keyspace, TestBucket), "partition should remain resident");
		}

		private async Task SubmitReferenceAsync(RefId key, string objectContents)
		{
			byte[] data = Encoding.ASCII.GetBytes(objectContents);
			BlobId objectHash = BlobId.FromBlob(data);

			using HttpContent requestContent = new ByteArrayContent(data);
			requestContent.Headers.ContentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Octet);
			requestContent.Headers.Add(CommonHeaders.HashHeaderName, objectHash.ToString());

			HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v1/refs/{TestNamespaceName}/{TestBucket}/{key}", UriKind.Relative), requestContent);
			await result.EnsureSuccessStatusCodeWithMessageAsync();
		}

		private async Task VerifyReferenceAsync(RefId key, string objectContents)
		{
			byte[] data = Encoding.ASCII.GetBytes(objectContents);
			BlobId objectHash = BlobId.FromBlob(data);

			HttpResponseMessage getResponse = await _httpClient!.GetAsync(new Uri($"api/v1/refs/{TestNamespaceName}/{TestBucket}/{key}.raw", UriKind.Relative));
			await getResponse.EnsureSuccessStatusCodeWithMessageAsync();
			await using MemoryStream ms = new MemoryStream();
			await getResponse.Content.CopyToAsync(ms);

			byte[] roundTrippedBuffer = ms.ToArray();
			Assert.AreEqual(objectContents, Encoding.ASCII.GetString(roundTrippedBuffer));
			Assert.AreEqual(objectHash, BlobId.FromBlob(roundTrippedBuffer));
		}
	}
}
