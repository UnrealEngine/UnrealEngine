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
	/// <summary>
	/// Re-submitting an unchanged record must not append to the table log.
	/// Driven through the real endpoint because a ref PUT is two writes, the put plus the finalize that follows it, and
	/// that pairing is what the suppression has to survive. Filesystem backed on purpose - the Redis log keys a segment
	/// by record key and would collapse the writes these tests count.
	/// </summary>
	[TestClass]
	[DoNotParallelize]
	public class DataStoreWriteSuppressionTests : FunctionalTestBase
	{
		private const string TestNamespaceName = "test-namespace-datastore-write-suppression";
		private const string TestBucket = "bucket";
		private static readonly NamespaceId s_testNamespace = new NamespaceId(TestNamespaceName);

		private TestServer? _server;
		private HttpClient? _httpClient;
		private string _rootDir = "";

		private static KeyspaceId Keyspace => KeyspaceId.FromNamespace(s_testNamespace);

		[TestInitialize]
		public async Task SetupAsync()
		{
			_rootDir = Path.Combine(Path.GetTempPath(), "jupiter-datastore-write-suppression", CbObjectId.NewObjectId().ToString());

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

		private IEnumerable<KeyValuePair<string, string?>> GetSettings()
		{
			return new[]
			{
				new KeyValuePair<string, string?>("UnrealCloudDDC:ReferencesDbImplementation", UnrealCloudDDCSettings.ReferencesDbImplementations.DataStore.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:ContentIdStoreImplementation", UnrealCloudDDCSettings.ContentIdStoreImplementations.DataStore.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:BlobIndexImplementation", UnrealCloudDDCSettings.BlobIndexImplementations.DataStore.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:ReplicationLogWriterImplementation", UnrealCloudDDCSettings.ReplicationLogWriterImplementations.Memory.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:StorageImplementations:0", UnrealCloudDDCSettings.StorageBackendImplementations.S3.ToString()),
				// see the class comment - the Redis log would dedupe the writes these tests count
				new KeyValuePair<string, string?>("UnrealCloudDDC:DataStoreImplementation", UnrealCloudDDCSettings.DataStoreImplementations.Filesystem.ToString()),
				new KeyValuePair<string, string?>("DataStore:RootDir", _rootDir),
				new KeyValuePair<string, string?>("DataStore:Enabled", bool.TrueString),
				new KeyValuePair<string, string?>("S3:BucketName", $"tests-{TestNamespaceName}"),
				new KeyValuePair<string, string?>("S3:SiteBucketsPerStoragePool:default:test", $"tests-{TestNamespaceName}"),
				new KeyValuePair<string, string?>("CacheRef:Enabled", bool.FalseString), // we do not want memory caching with datastore backends
			};
		}

		/// <summary>The headline regression: before the fix every repeat PUT appended two more entries.</summary>
		[TestMethod]
		public async Task RepeatedIdenticalPutAppendsNothingToTheLogAsync()
		{
			RefId key = RefId.FromName("rewrittenRecord");
			const string Contents = "a payload that every one of these puts submits unchanged";

			await SubmitReferenceAsync(key, Contents);
			await FlushLogAsync();

			int afterFirstPut = await CountLogEntriesAsync();
			Assert.IsTrue(afterFirstPut > 0, "the first put of a record has to reach the log");

			for (int i = 0; i < 5; i++)
			{
				await SubmitReferenceAsync(key, Contents);
			}
			await FlushLogAsync();

			Assert.AreEqual(afterFirstPut, await CountLogEntriesAsync(),
				"re-submitting an unchanged record must not append to the log");

			// and the record is still served correctly from the value that was never rewritten
			await VerifyReferenceAsync(key, Contents);
		}

		/// <summary>
		/// A suppressed write must leave the record finalized and must not restamp the keep-alive clock. The put half
		/// legitimately un-finalizes it on the way through - ReferencesTests.PutAndFinalizeAsync covers that.
		/// </summary>
		[TestMethod]
		public async Task SuppressedPutPreservesFinalizationAndWriteTimeAsync()
		{
			RefId key = RefId.FromName("untouchedByRepeatPut");
			const string Contents = "written once, submitted twice";

			await SubmitReferenceAsync(key, Contents);

			DataStorePartitionValue first = await GetResidentValueAsync(key);
			Assert.IsTrue(first.IsFinalized, "a put whose blob is present is finalized by the finalize that follows it");

			// far below the refresh window, so nothing should force the write through
			await Task.Delay(50);
			await SubmitReferenceAsync(key, Contents);

			DataStorePartitionValue second = await GetResidentValueAsync(key);
			Assert.IsTrue(second.IsFinalized, "the finalize half of the request must leave the record finalized");
			Assert.AreEqual(first.LastLogWriteTimeUtc, second.LastLogWriteTimeUtc,
				"a suppressed write must not restamp the record, or the keep-alive can never fire for a record that is written often");
		}

		/// <summary>A put that genuinely changes the payload still has to be written.</summary>
		[TestMethod]
		public async Task ChangedPayloadStillReachesTheLogAsync()
		{
			RefId key = RefId.FromName("changedRecord");
			const string FirstContents = "the original payload";
			const string SecondContents = "a different payload, which has to be durable";

			await SubmitReferenceAsync(key, FirstContents);
			await FlushLogAsync();
			int afterFirstPut = await CountLogEntriesAsync();

			await SubmitReferenceAsync(key, SecondContents);
			await FlushLogAsync();

			Assert.IsTrue(await CountLogEntriesAsync() > afterFirstPut, "a changed payload must be appended to the log");
			await VerifyReferenceAsync(key, SecondContents);
		}

		/// <summary>
		/// Distinct records must not suppress each other - a guard keyed on the wrong thing would still pass the test
		/// above.
		/// </summary>
		[TestMethod]
		public async Task DistinctRecordsAreEachWrittenAsync()
		{
			int before = await CountLogEntriesAsync();

			await SubmitReferenceAsync(RefId.FromName("recordOne"), "contents one");
			await SubmitReferenceAsync(RefId.FromName("recordTwo"), "contents two");
			await SubmitReferenceAsync(RefId.FromName("recordThree"), "contents three");
			await FlushLogAsync();

			Assert.IsTrue(await CountLogEntriesAsync() >= before + 3, "every distinct record has to reach the log");
		}

		/// <summary>The resident value the partition holds for <paramref name="key"/>.</summary>
		private async Task<DataStorePartitionValue> GetResidentValueAsync(RefId key)
		{
			IDataStoreTableService tableService = _server!.Services.GetRequiredService<IDataStoreTableService>();
			DataStoreTable<DataStoreRefRecord> table = tableService.GetLocalTableByType<DataStoreRefRecord>();

			// consistentRead stays off deliberately: this asserts on what is resident, not on the recent-value cache
			DataStorePartitionValue? value = await table.FindAsync(Keyspace, TestBucket, DataStoreRefRecord.GetPartitionKey(key), cancellationToken: CancellationToken.None);
			Assert.IsNotNull(value, $"expected {key} to be resident");
			return value!.Value;
		}

		/// <summary>
		/// Every entry currently in the log. The enumeration skips the segment still open for writing, so callers have
		/// to flush first.
		/// </summary>
		private async Task<int> CountLogEntriesAsync()
		{
			IDataStoreTableLogService logService = _server!.Services.GetRequiredService<IDataStoreTableLogService>();
			IDataStoreTableLog log = logService.GetLogFor(Keyspace, TableType.Ref, TestBucket);

			int entries = 0;
			await foreach ((DataStoreSegmentId _, DataStorePartitionKey _, byte[] _) in log.GetEntriesAsync(cancellationToken: CancellationToken.None))
			{
				entries++;
			}

			return entries;
		}

		/// <summary>Closes the current segment so its entries become visible to the enumeration.</summary>
		private async Task FlushLogAsync()
		{
			IDataStoreTableLogService logService = _server!.Services.GetRequiredService<IDataStoreTableLogService>();
			await logService.GetLogFor(Keyspace, TableType.Ref, TestBucket).FlushAsync();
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
			HttpResponseMessage getResponse = await _httpClient!.GetAsync(new Uri($"api/v1/refs/{TestNamespaceName}/{TestBucket}/{key}.raw", UriKind.Relative));
			await getResponse.EnsureSuccessStatusCodeWithMessageAsync();
			await using MemoryStream ms = new MemoryStream();
			await getResponse.Content.CopyToAsync(ms);

			byte[] roundTrippedBuffer = ms.ToArray();
			Assert.AreEqual(objectContents, Encoding.ASCII.GetString(roundTrippedBuffer));
		}
	}
}
